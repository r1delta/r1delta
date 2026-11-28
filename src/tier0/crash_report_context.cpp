//===========================================================================//
//
// Purpose: Lock-free stores the crash handler reads its context from.
//
//===========================================================================//
#include "tier0/crash_report_context.h"

static const uint64 s_nProcessStartTick = GetTickCount64();
static std::atomic<bool> s_bCrashHandlerActive{ false };

//-----------------------------------------------------------------------------
// Purpose: seconds since the SDK module was loaded
//-----------------------------------------------------------------------------
static uint32 CurrentProcessSeconds()
{
	return static_cast<uint32>((GetTickCount64() - s_nProcessStartTick) / 1000ull);
}

//-----------------------------------------------------------------------------
// Purpose: tests a line for credential-shaped text, which must not travel in
//          a crash report users post publicly. Deliberately coarse: a redacted
//          line loses diagnostic value, a leaked token does not. The whole
//          stored line is scanned and quoted JSON keys are covered, because
//          opaque values do not have to look like a JWT.
//-----------------------------------------------------------------------------
static bool LooksSensitive(const char* pszText)
{
	static const char* const s_Markers[] =
	{
		"auth_token", "admin_token", "identity_pubkey", "authorization:", "bearer ",
		"password", "api_key", "apikey", "secret", "token=", "eyj", // eyJ... = base64 JSON, a JWT
		"\"token\"", "\"access_token\"", "\"refresh_token\"", "\"password\"", "\"secret\"",
		"\"private_key\"", "\"api_key\"", "private_key", "access_token", "refresh_token",
	};

	char szLowered[kConsoleTailLineChars];
	size_t nLength = 0;

	for (; pszText[nLength] != '\0' && nLength + 1 < sizeof(szLowered); ++nLength)
		szLowered[nLength] = static_cast<char>(tolower(static_cast<unsigned char>(pszText[nLength])));

	szLowered[nLength] = '\0';

	for (const char* pszMarker : s_Markers)
	{
		if (strstr(szLowered, pszMarker) != nullptr)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// One line per slot, no allocation, no lock. The tick is published last and a
// zero tick means "not ready", so a line may be dropped or torn while the
// process dies, but a reader (the crash handler, on the faulting thread) can
// never block on a writer.
//-----------------------------------------------------------------------------
template <size_t nSlots, size_t nLineChars>
class CCrashLineRing
{
public:
	void Append(const char* pszLine, const bool bSkipIfRepeated)
	{
		if (pszLine == nullptr || *pszLine == '\0')
			return;

		while (*pszLine == '\n' || *pszLine == '\r')
			++pszLine;

		if (*pszLine == '\0')
			return;

		// Claim the slot with fetch_add: console output arrives from several
		// threads at once, and loads-then-stores would let two lines share
		// one slot.
		const uint32 nIndex = m_nNextIndex.fetch_add(1, std::memory_order_relaxed);
		Slot_t& slot = m_Slots[nIndex % nSlots];

		if (bSkipIfRepeated && nIndex != 0 && TextMatches(m_Slots[(nIndex - 1) % nSlots], pszLine))
		{
			// The claimed slot stays empty; readers skip it. Worse than not
			// claiming it, but a repeated path is not worth a second write.
			return;
		}

		slot.m_nTickSeconds.store(0, std::memory_order_relaxed);

		if (LooksSensitive(pszLine))
		{
			strncpy(slot.m_szText, "<redacted: credential-shaped line>", nLineChars - 1);
			slot.m_szText[nLineChars - 1] = '\0';
		}
		else
		{
			size_t nOut = 0;

			for (; pszLine[nOut] != '\0' && nOut + 1 < nLineChars; ++nOut)
			{
				const char c = pszLine[nOut];
				slot.m_szText[nOut] = (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
			}

			slot.m_szText[nOut] = '\0';
		}

		// A zero tick marks an unused slot, so the first second counts as one.
		const uint32 nTick = CurrentProcessSeconds();
		slot.m_nTickSeconds.store(nTick ? nTick : 1, std::memory_order_release);
	}

	std::string Dump() const
	{
		const uint32 nWritten = m_nNextIndex.load(std::memory_order_acquire);
		const uint32 nCount = nWritten < nSlots ? nWritten : static_cast<uint32>(nSlots);

		if (nCount == 0)
			return {};

		std::string svResult;
		svResult.reserve(nCount * 64);
		char szPrefix[32];

		for (uint32 nOffset = 0; nOffset != nCount; ++nOffset)
		{
			const Slot_t& slot = m_Slots[(nWritten - nCount + nOffset) % nSlots];
			const uint32 nTick = slot.m_nTickSeconds.load(std::memory_order_acquire);

			if (nTick == 0)
				continue; // Slot is being written, or has never been used.

			const size_t nTextLength = strnlen_s(slot.m_szText, nLineChars);
			bool bHasContent = false;

			for (size_t nPos = 0; nPos < nTextLength; ++nPos)
			{
				if (slot.m_szText[nPos] != ' ' && slot.m_szText[nPos] != '\t')
				{
					bHasContent = true;
					break;
				}
			}

			if (!bHasContent)
				continue;

			sprintf_s(szPrefix, "[%us] ", nTick);
			svResult.append(szPrefix);
			svResult.append(slot.m_szText, nTextLength);
			svResult.push_back('\n');
		}

		return svResult;
	}

private:
	struct Slot_t
	{
		std::atomic<uint32> m_nTickSeconds{ 0 };
		char m_szText[nLineChars] = {};
	};

	static bool TextMatches(const Slot_t& slot, const char* pszLine)
	{
		const size_t nLength = strnlen_s(slot.m_szText, nLineChars);
		return nLength != 0 && strncmp(slot.m_szText, pszLine, nLength) == 0 && pszLine[nLength] == '\0';
	}

	Slot_t m_Slots[nSlots];
	std::atomic<uint32> m_nNextIndex{ 0 };
};

static CCrashLineRing<kConsoleTailSlots, kConsoleTailLineChars> s_ConsoleRing;
static CCrashLineRing<kRecentFileSlots, kRecentFileChars> s_RecentFilesRing;

//-----------------------------------------------------------------------------
// Named worker threads
//-----------------------------------------------------------------------------
constexpr size_t CRASH_THREAD_SLOTS = 64;

struct CrashThreadRecord_t
{
	const char* m_pszName = nullptr;
	std::atomic<unsigned long> m_nThreadId{ 0 };
};

static CrashThreadRecord_t s_Threads[CRASH_THREAD_SLOTS];
static std::atomic<uint32> s_nThreadNext{ 0 };

//-----------------------------------------------------------------------------
// Watched convars
//-----------------------------------------------------------------------------
enum class CrashConvarKind_t
{
	FLOAT,
	INT
};

struct CrashWatchedConvar_t
{
	const char* m_pszName;
	CrashConvarKind_t m_Kind;
};

// Feature flags that change which code paths run, plus the graphics/reflex
// knobs the driver crash family needs. Never add token-bearing entries: these
// values travel in public reports.
static const CrashWatchedConvar_t s_WatchedConvars[] =
{
	{ "r1delta_cull_optimize", CrashConvarKind_t::INT },
	{ "r1delta_cull_verify", CrashConvarKind_t::INT },
	{ "delta_pdata_store", CrashConvarKind_t::INT },
	{ "delta_online_auth_enable", CrashConvarKind_t::INT },
	{ "delta_allow_empty_server", CrashConvarKind_t::INT },
	{ "delta_return_to_lobby", CrashConvarKind_t::INT },
	{ "delta_script_error_reporting", CrashConvarKind_t::INT },
	{ "delta_script_errors_notification", CrashConvarKind_t::INT },
	{ "delta_discord_username_sync", CrashConvarKind_t::INT },
	{ "delta_improved_colorblind", CrashConvarKind_t::INT },
	{ "delta_old_reticles", CrashConvarKind_t::INT },
	{ "delta_enable_ads_sway", CrashConvarKind_t::INT },
	{ "delta_damage_numbers", CrashConvarKind_t::INT },
	{ "delta_damage_numbers_batching", CrashConvarKind_t::INT },
	{ "delta_hud_misc_changes", CrashConvarKind_t::INT },
	{ "delta_hud_show_chat", CrashConvarKind_t::INT },
	{ "delta_play_hitsounds", CrashConvarKind_t::INT },
	{ "delta_play_killsounds", CrashConvarKind_t::INT },
	{ "cl_hold_to_rodeo_enable", CrashConvarKind_t::INT },
	{ "bot_kick_on_death", CrashConvarKind_t::INT },
	{ "fps_max", CrashConvarKind_t::FLOAT },
	{ "fps_max_low_latency", CrashConvarKind_t::INT },
	{ "gfx_nvnUseLowLatency", CrashConvarKind_t::INT },
	{ "gfx_nvnUseLowLatencyBoost", CrashConvarKind_t::INT },
	{ "gfx_nvnUseMarkersToOptimize", CrashConvarKind_t::INT },
	{ "mat_vsync", CrashConvarKind_t::INT },
};

// A value pointer is published last, so a reader sees either null or a
// complete entry.
static std::atomic<const float*> s_pWatchedFloats[std::size(s_WatchedConvars)];
static std::atomic<const int*> s_pWatchedInts[std::size(s_WatchedConvars)];

//-----------------------------------------------------------------------------
// Purpose: formats one watched convar value; POD in, POD out, because no
//          object that needs unwinding may live across __try
//-----------------------------------------------------------------------------
static bool ReadWatchedConvar(const CrashConvarKind_t kind, const float* const pfValue, const int* const pnValue,
	char* const pszOut, const size_t nOutChars)
{
	__try
	{
		if (kind == CrashConvarKind_t::FLOAT)
			sprintf_s(pszOut, nOutChars, "%g", *pfValue);
		else
			sprintf_s(pszOut, nOutChars, "%d", *pnValue);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// State contributed by other subsystems
//-----------------------------------------------------------------------------
struct CrashReportSection_t
{
	const char* m_pszTitle = nullptr;
	std::atomic<CrashReportSectionFn_t> m_pfnWrite{ nullptr };
};

static std::atomic<CrashReportStateLineFn_t> s_StateLines[kCrashReportStateLineSlots];
static std::atomic<uint32> s_nStateLineNext{ 0 };

static CrashReportSection_t s_Sections[kCrashReportSectionSlots];
static std::atomic<uint32> s_nSectionNext{ 0 };

//-----------------------------------------------------------------------------
// Purpose: runs one section provider; a faulting provider costs its section
//-----------------------------------------------------------------------------
static bool CallSection(const CrashReportSectionFn_t pfnWrite, std::string* const psvOut)
{
	__try
	{
		pfnWrite(*psvOut);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: runs one state line provider; a faulting provider costs its line
//-----------------------------------------------------------------------------
static bool CallStateLine(const CrashReportStateLineFn_t pfnWrite, char* const pszOut, const size_t nOutChars)
{
	__try
	{
		pfnWrite(pszOut, nOutChars);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: marks the crash handler as running
//-----------------------------------------------------------------------------
void SetCrashHandlerActive()
{
	s_bCrashHandlerActive.store(true, std::memory_order_relaxed);
}

//-----------------------------------------------------------------------------
// Purpose: true once the crash handler started
//-----------------------------------------------------------------------------
bool IsCrashHandlerActive()
{
	return s_bCrashHandlerActive.load(std::memory_order_relaxed);
}

//-----------------------------------------------------------------------------
// Purpose: stores one console line for the 'Recent Console' section
//-----------------------------------------------------------------------------
void RecordConsoleTailLine(const char* pszLine)
{
	// The crash handler never needs new console lines, and writing them while
	// the process is tearing down only produces work in a dying process.
	if (s_bCrashHandlerActive.load(std::memory_order_relaxed))
		return;

	s_ConsoleRing.Append(pszLine, false);
}

std::string GetConsoleTailText()
{
	const std::string svText = s_ConsoleRing.Dump();
	return svText.empty() ? "No console output was recorded.\n" : svText;
}

//-----------------------------------------------------------------------------
// Purpose: stores one opened content path for the 'Recent Content Files'
//          section; a path repeated back to back is stored once
//-----------------------------------------------------------------------------
void RecordRecentFileOpen(const char* pszPath)
{
	s_RecentFilesRing.Append(pszPath, true);
}

std::string GetRecentFilesText()
{
	const std::string svText = s_RecentFilesRing.Dump();
	return svText.empty() ? "No file opens were recorded.\n" : svText;
}

unsigned long long GetProcessUptimeSeconds()
{
	return (GetTickCount64() - s_nProcessStartTick) / 1000ull;
}

//-----------------------------------------------------------------------------
// Purpose: bounded string copy out of memory that may be unmapped
// Output : true when a non-empty string was read
//-----------------------------------------------------------------------------
bool TryReadEngineString(uintp nAddress, char* pszOut, size_t nOutChars)
{
	if (nAddress == 0 || pszOut == nullptr || nOutChars < 2)
		return false;

	pszOut[0] = '\0';

	__try
	{
		const char* const pszSource = reinterpret_cast<const char*>(nAddress);
		const size_t nLength = strnlen_s(pszSource, nOutChars - 1);

		memcpy(pszOut, pszSource, nLength);
		pszOut[nLength] = '\0';
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		pszOut[0] = '\0';
		return false;
	}

	return pszOut[0] != '\0';
}

//-----------------------------------------------------------------------------
// Purpose: names the calling thread in crash reports
//-----------------------------------------------------------------------------
void RegisterR1DeltaThread(const char* pszName)
{
	if (pszName == nullptr || *pszName == '\0')
		return;

	const unsigned long nThreadId = GetCurrentThreadId();

	for (size_t i = 0; i < CRASH_THREAD_SLOTS; ++i)
	{
		if (s_Threads[i].m_nThreadId.load(std::memory_order_acquire) == nThreadId)
			return; // Already registered, e.g. a pool worker reused across jobs.
	}

	const uint32 nIndex = s_nThreadNext.fetch_add(1, std::memory_order_relaxed);

	if (nIndex >= CRASH_THREAD_SLOTS)
		return; // The census is bounded; further threads stay unnamed.

	s_Threads[nIndex].m_pszName = pszName; // String literal, valid for the process lifetime.
	s_Threads[nIndex].m_nThreadId.store(nThreadId, std::memory_order_release);
}

const char* GetR1DeltaThreadName(unsigned long nThreadId)
{
	if (nThreadId == 0)
		return nullptr;

	for (size_t i = 0; i < CRASH_THREAD_SLOTS; ++i)
	{
		if (s_Threads[i].m_nThreadId.load(std::memory_order_acquire) == nThreadId)
			return s_Threads[i].m_pszName;
	}

	return nullptr;
}

std::string GetR1DeltaThreadCensusText()
{
	std::string svResult;
	char szEntry[96];
	size_t nNamed = 0;

	for (size_t i = 0; i < CRASH_THREAD_SLOTS; ++i)
	{
		const unsigned long nThreadId = s_Threads[i].m_nThreadId.load(std::memory_order_acquire);

		if (nThreadId == 0 || s_Threads[i].m_pszName == nullptr)
			continue;

		sprintf_s(szEntry, "%s%s=%lu", nNamed == 0 ? "" : ", ", s_Threads[i].m_pszName, nThreadId);
		svResult += szEntry;
		++nNamed;
	}

	if (nNamed == 0)
		return "No R1Delta worker threads registered.\n";

	svResult += '\n';
	return svResult;
}

//-----------------------------------------------------------------------------
// Purpose: caches where the values of the watched convars live
// Output : true when at least one convar resolved
//-----------------------------------------------------------------------------
bool InitWatchedConvarsSnapshot(CrashWatchedConvarResolver_t pfnResolve)
{
	if (pfnResolve == nullptr)
		return false;

	size_t nResolved = 0;

	for (size_t i = 0; i < std::size(s_WatchedConvars); ++i)
	{
		if (s_pWatchedInts[i].load(std::memory_order_acquire) == nullptr)
		{
			CrashWatchedConvarValue_t value = {};

			if (!pfnResolve(s_WatchedConvars[i].m_pszName, &value) || !value.m_pfValue || !value.m_pnValue)
				continue;

			s_pWatchedFloats[i].store(value.m_pfValue, std::memory_order_release);
			s_pWatchedInts[i].store(value.m_pnValue, std::memory_order_release);
		}

		++nResolved;
	}

	// Nothing resolved means the interface answered too early rather than
	// "these convars do not exist"; the caller retries.
	return nResolved != 0;
}

std::string GetWatchedConvarsText()
{
	std::string svResult;
	char szEntry[320];
	char szValue[192];

	for (size_t i = 0; i < std::size(s_WatchedConvars); ++i)
	{
		const int* const pnValue = s_pWatchedInts[i].load(std::memory_order_acquire);
		const float* const pfValue = s_pWatchedFloats[i].load(std::memory_order_acquire);

		if (pnValue == nullptr || pfValue == nullptr)
			strcpy_s(szValue, "<unresolved>");
		else if (!ReadWatchedConvar(s_WatchedConvars[i].m_Kind, pfValue, pnValue, szValue, sizeof(szValue)))
			strcpy_s(szValue, "<unreadable>");

		sprintf_s(szEntry, "%s=%s", s_WatchedConvars[i].m_pszName, szValue);

		if (!svResult.empty())
			svResult += ' ';

		svResult += szEntry;
	}

	svResult += '\n';
	return svResult;
}

//-----------------------------------------------------------------------------
// Purpose: adds a provider of one 'R1Delta State' line
// Output : false when the table is full
//-----------------------------------------------------------------------------
bool RegisterCrashReportStateLine(CrashReportStateLineFn_t pfnWrite)
{
	if (pfnWrite == nullptr)
		return false;

	const uint32 nIndex = s_nStateLineNext.fetch_add(1, std::memory_order_relaxed);

	if (nIndex >= kCrashReportStateLineSlots)
		return false;

	s_StateLines[nIndex].store(pfnWrite, std::memory_order_release);
	return true;
}

std::string GetCrashReportStateLinesText()
{
	std::string svResult;
	char szLine[kCrashReportStateLineChars];

	for (size_t i = 0; i < kCrashReportStateLineSlots; ++i)
	{
		const CrashReportStateLineFn_t pfnWrite = s_StateLines[i].load(std::memory_order_acquire);

		if (pfnWrite == nullptr)
			continue;

		szLine[0] = '\0';

		if (!CallStateLine(pfnWrite, szLine, sizeof(szLine)))
			strcpy_s(szLine, "<state provider faulted>");

		szLine[sizeof(szLine) - 1] = '\0';
		svResult += szLine;
		svResult += '\n';
	}

	return svResult;
}

//-----------------------------------------------------------------------------
// Purpose: adds a provider of one titled report section
// Output : false when the table is full
//-----------------------------------------------------------------------------
bool RegisterCrashReportSection(const char* pszTitle, CrashReportSectionFn_t pfnWrite)
{
	if (pszTitle == nullptr || pfnWrite == nullptr)
		return false;

	const uint32 nIndex = s_nSectionNext.fetch_add(1, std::memory_order_relaxed);

	if (nIndex >= kCrashReportSectionSlots)
		return false;

	s_Sections[nIndex].m_pszTitle = pszTitle;
	s_Sections[nIndex].m_pfnWrite.store(pfnWrite, std::memory_order_release);
	return true;
}

void AppendCrashReportSections(std::string& svOut)
{
	for (size_t i = 0; i < kCrashReportSectionSlots; ++i)
	{
		const CrashReportSectionFn_t pfnWrite = s_Sections[i].m_pfnWrite.load(std::memory_order_acquire);

		if (pfnWrite == nullptr)
			continue;

		svOut += "=== ";
		svOut += s_Sections[i].m_pszTitle;
		svOut += " ===\n";

		if (!CallSection(pfnWrite, &svOut))
			svOut += "<section provider faulted>\n";

		if (svOut.back() != '\n')
			svOut += '\n';

		svOut += '\n';
	}
}

static constexpr size_t kCrashReportPreCaptureSlots = 16;
static std::atomic<CrashReportPreCaptureFn_t> s_PreCaptureCallbacks[kCrashReportPreCaptureSlots];
static std::atomic<uint32> s_nPreCaptureNext{ 0 };

//-----------------------------------------------------------------------------
// Purpose: adds a callback the crash handler runs before it captures memory;
//          register before any crash, a full table drops the callback
//-----------------------------------------------------------------------------
void RegisterCrashReportPreCaptureCallback(CrashReportPreCaptureFn_t pfnCallback)
{
	if (pfnCallback == nullptr)
		return;

	const uint32 nIndex = s_nPreCaptureNext.fetch_add(1, std::memory_order_relaxed);

	if (nIndex >= kCrashReportPreCaptureSlots)
		return;

	s_PreCaptureCallbacks[nIndex].store(pfnCallback, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: runs one pre-capture callback; a faulting callback is skipped
//-----------------------------------------------------------------------------
static void CallPreCapture(const CrashReportPreCaptureFn_t pfnCallback)
{
	__try
	{
		pfnCallback();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
}

void RunCrashReportPreCaptureCallbacks()
{
	for (size_t i = 0; i < kCrashReportPreCaptureSlots; ++i)
	{
		const CrashReportPreCaptureFn_t pfnCallback = s_PreCaptureCallbacks[i].load(std::memory_order_acquire);

		if (pfnCallback != nullptr)
			CallPreCapture(pfnCallback);
	}
}
