//=============================================================================//
//
// Purpose: Whether the running game is modded. See scripterror_modstate.h.
//
// The content tree ('scripts\vscripts', 'resource\*.res|*.menu') and the
// loaded modules are compared with '<mod dir>\content_manifest.txt', the file
// list the release shipped (ci\new_content_manifest.ps1 writes it). Without
// the manifest only the enabled addons can be judged, and the report says so.
//
//=============================================================================//
#include "core/stdafx.h"
#include "launcher/launcher.h"
#include "filesystem/addons.h"
#include "tier0/crash_report_context.h"
#include "networksystem/scripterror_modstate.h"

#include <bcrypt.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

using namespace ScriptModding;

constexpr size_t SCRIPT_MOD_MAX_MANIFEST_BYTES = 4 * 1024 * 1024;
constexpr size_t SCRIPT_MOD_HASH_CHUNK_BYTES = 256 * 1024;

// Entries named in the crash report and the scan line.
constexpr size_t SCRIPT_MOD_MAX_LISTED_FILES = 6;
constexpr size_t SCRIPT_MOD_MAX_LISTED_MODULES = 8;

// The addon index is built in the background; a classification waits for it
// this long at most (20 x 25 ms) before using the last list it saw.
constexpr int SCRIPT_MOD_ADDON_ATTEMPTS = 20;
constexpr DWORD SCRIPT_MOD_ADDON_RETRY_MS = 25;

// Directories of the mod directory the manifest covers.
static const char* const SCRIPT_MOD_CONTENT_DIRS[] = { "scripts/vscripts", "resource" };

static const char SCRIPT_MOD_ARCHIVE_EXTENSION[] = ".vpk";

struct ModuleVerdict_t
{
	ModuleInfo_t m_Module;
	ModuleKind_t m_Kind = ModuleKind_t::SYSTEM;
};

struct ProcessFacts_t
{
	bool m_bManifestAvailable = false;
	string m_svManifestError;
	Manifest_t m_Manifest;
	ReasonMask_t m_nReasons = 0; // 'core' when the content tree differs.
	size_t m_nContentChanged = 0;
	size_t m_nContentAdded = 0;
	size_t m_nContentMissing = 0;
	vector<string> m_ContentExamples;
	string m_svSystemRoot;
	string m_svGameRoot;
	string m_svModRoot;
	std::filesystem::path m_ModDir;
};

static std::once_flag s_ScanOnce;
static std::once_flag s_InitOnce;

// Published once and never freed: the crash handler reads it without a lock.
static ProcessFacts_t* s_pFacts = nullptr;
static std::atomic<const ProcessFacts_t*> s_pPublishedFacts{ nullptr };

// Verdict of each loaded module by normalized path. The upload worker adds
// modules that loaded after the scan; the crash handler only try-locks it.
static std::mutex s_ModuleMutex;
static std::unordered_map<string, ModuleVerdict_t> s_Modules;

//-----------------------------------------------------------------------------
// Purpose: SHA-256 of whole files
//-----------------------------------------------------------------------------
class CFileHasher
{
public:
	CFileHasher()
	{
		if (BCryptOpenAlgorithmProvider(&m_hAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
			m_hAlgorithm = nullptr;

		m_Buffer.resize(SCRIPT_MOD_HASH_CHUNK_BYTES);
	}

	~CFileHasher()
	{
		if (m_hAlgorithm)
			BCryptCloseAlgorithmProvider(m_hAlgorithm, 0);
	}

	CFileHasher(const CFileHasher&) = delete;
	CFileHasher& operator=(const CFileHasher&) = delete;

	// Lower case hex SHA-256 of the file; false when it cannot be read.
	bool HashFile(const std::filesystem::path& path, string& svHex)
	{
		if (!m_hAlgorithm)
			return false;

		const HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);

		if (hFile == INVALID_HANDLE_VALUE)
			return false;

		BCRYPT_HASH_HANDLE hHash = nullptr;
		bool bOk = BCryptCreateHash(m_hAlgorithm, &hHash, nullptr, 0, nullptr, 0, 0) >= 0;

		while (bOk)
		{
			DWORD nRead = 0;

			if (!ReadFile(hFile, m_Buffer.data(), static_cast<DWORD>(m_Buffer.size()), &nRead, nullptr))
			{
				bOk = false;
				break;
			}

			if (nRead == 0)
				break;

			bOk = BCryptHashData(hHash, m_Buffer.data(), nRead, 0) >= 0;
		}

		std::array<unsigned char, 32> digest{};

		if (bOk)
			bOk = BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;

		if (hHash)
			BCryptDestroyHash(hHash);

		CloseHandle(hFile);

		if (!bOk)
			return false;

		constexpr char HEX_DIGITS[] = "0123456789abcdef";
		svHex.clear();
		svHex.reserve(digest.size() * 2);

		for (const unsigned char nByte : digest)
		{
			svHex.push_back(HEX_DIGITS[nByte >> 4]);
			svHex.push_back(HEX_DIGITS[nByte & 15]);
		}

		return true;
	}

private:
	BCRYPT_ALG_HANDLE m_hAlgorithm = nullptr;
	vector<unsigned char> m_Buffer;
};

//-----------------------------------------------------------------------------
static string ScriptMod_WideToUtf8(const wstring& svWide)
{
	if (svWide.empty())
		return {};

	const int nLen = WideCharToMultiByte(CP_UTF8, 0, svWide.data(), static_cast<int>(svWide.size()), nullptr, 0, nullptr, nullptr);

	if (nLen <= 0)
		return {};

	string svUtf8(static_cast<size_t>(nLen), '\0');
	WideCharToMultiByte(CP_UTF8, 0, svWide.data(), static_cast<int>(svWide.size()), svUtf8.data(), nLen, nullptr, nullptr);

	return svUtf8;
}

static wstring ScriptMod_Utf8ToWide(const string& svUtf8)
{
	if (svUtf8.empty())
		return {};

	const int nLen = MultiByteToWideChar(CP_UTF8, 0, svUtf8.data(), static_cast<int>(svUtf8.size()), nullptr, 0);

	if (nLen <= 0)
		return {};

	wstring svWide(static_cast<size_t>(nLen), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, svUtf8.data(), static_cast<int>(svUtf8.size()), svWide.data(), nLen);

	return svWide;
}

static string ScriptMod_PathToString(const std::filesystem::path& path)
{
	return ScriptMod_WideToUtf8(path.wstring());
}

//-----------------------------------------------------------------------------
// Purpose: reads and parses the content manifest of the mod directory
//-----------------------------------------------------------------------------
static bool ScriptMod_ReadManifest(const std::filesystem::path& path, Manifest_t& manifest, string& svError)
{
	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(path, error);

	if (error)
	{
		svError = "not found";
		return false;
	}

	if (nSize > SCRIPT_MOD_MAX_MANIFEST_BYTES)
	{
		svError = "file too large";
		return false;
	}

	std::ifstream stream(path, std::ios::binary);
	string svText(static_cast<size_t>(nSize), '\0');

	if (!stream.read(svText.data(), static_cast<std::streamsize>(svText.size())))
	{
		svError = "unreadable";
		return false;
	}

	return ParseManifest(svText, manifest, &svError);
}

static string ScriptMod_FormatExamples(const vector<string>& examples, const size_t nTotal)
{
	string svText;

	for (const string& svExample : examples)
	{
		if (!svText.empty())
			svText += ", ";

		svText += svExample;
	}

	if (nTotal > examples.size())
		svText += ", ... " + std::to_string(nTotal - examples.size()) + " more";

	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: walks the content directories the manifest covers and counts the
//          differences in both directions
//-----------------------------------------------------------------------------
static void ScriptMod_ScanContent(CFileHasher& hasher, ProcessFacts_t& facts)
{
	std::unordered_set<string> seen;
	size_t nDiffering = 0;

	const auto Note = [&](const string& svRelative) {
		++nDiffering;

		if (facts.m_ContentExamples.size() < SCRIPT_MOD_MAX_LISTED_FILES)
			facts.m_ContentExamples.push_back(svRelative);
	};

	for (const char* const pszDirectory : SCRIPT_MOD_CONTENT_DIRS)
	{
		std::error_code error;
		std::filesystem::recursive_directory_iterator iterator(facts.m_ModDir / pszDirectory,
			std::filesystem::directory_options::skip_permission_denied, error);

		for (; !error && iterator != std::filesystem::recursive_directory_iterator(); iterator.increment(error))
		{
			if (!iterator->is_regular_file(error) || error)
			{
				error.clear();
				continue;
			}

			const string svRelative = NormalizePath(ScriptMod_PathToString(iterator->path().lexically_relative(facts.m_ModDir)));

			if (!IsTrackedContentPath(svRelative))
				continue;

			seen.insert(svRelative);

			string svHash;

			if (!hasher.HashFile(iterator->path(), svHash))
				continue;

			switch (CompareContentFile(facts.m_Manifest, svRelative, svHash))
			{
			case FileState_t::MODIFIED:
				++facts.m_nContentChanged;
				Note(svRelative);
				break;
			case FileState_t::ADDED:
				++facts.m_nContentAdded;
				Note(svRelative);
				break;
			default:
				break;
			}
		}
	}

	for (const auto& entry : facts.m_Manifest.m_Content)
	{
		if (seen.contains(entry.first))
			continue;

		++facts.m_nContentMissing;
		Note(entry.first);
	}

	if (nDiffering != 0)
		facts.m_nReasons |= REASON_CORE;
}

//-----------------------------------------------------------------------------
// Purpose: every module of the process except executables
//-----------------------------------------------------------------------------
static vector<ModuleInfo_t> ScriptMod_EnumerateModules()
{
	vector<ModuleInfo_t> modules;
	const HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());

	if (hSnapshot == INVALID_HANDLE_VALUE)
		return modules;

	MODULEENTRY32W entry{};
	entry.dwSize = sizeof(entry);

	for (BOOL bMore = Module32FirstW(hSnapshot, &entry); bMore; bMore = Module32NextW(hSnapshot, &entry))
	{
		const string svName = ScriptMod_WideToUtf8(entry.szModule);

		if (svName.size() > 4 && _stricmp(svName.c_str() + svName.size() - 4, ".exe") == 0)
			continue;

		modules.push_back({ svName, ScriptMod_WideToUtf8(entry.szExePath) });
	}

	CloseHandle(hSnapshot);
	return modules;
}

static string ScriptMod_GetWindowsDirectory()
{
	std::array<wchar_t, MAX_PATH> buffer{};
	const UINT nLen = GetWindowsDirectoryW(buffer.data(), static_cast<UINT>(buffer.size()));

	return nLen ? NormalizePath(ScriptMod_WideToUtf8(wstring(buffer.data(), nLen))) : string();
}

static ModuleContext_t ScriptMod_MakeModuleContext(const ProcessFacts_t& facts, CFileHasher* const pHasher)
{
	ModuleContext_t context;
	context.m_svSystemRoot = facts.m_svSystemRoot;
	context.m_svGameRoot = facts.m_svGameRoot;
	context.m_svModRoot = facts.m_svModRoot;
	context.m_pManifest = facts.m_bManifestAvailable ? &facts.m_Manifest : nullptr;

	if (pHasher)
	{
		context.m_pfnHashFile = [pHasher](const string& svPath, string& svHex) {
			return pHasher->HashFile(ScriptMod_Utf8ToWide(svPath), svHex);
		};
	}

	return context;
}

static const char* ScriptMod_KindLabel(const ModuleKind_t kind)
{
	switch (kind)
	{
	case ModuleKind_t::MODIFIED:      return "R1Delta module changed since release";
	case ModuleKind_t::FOREIGN_GAME:  return "in the game folder";
	case ModuleKind_t::FOREIGN_OTHER: return "outside the game folder";
	case ModuleKind_t::UNVERIFIABLE:  return "unverified";
	default:                          return "";
	}
}

//-----------------------------------------------------------------------------
// Purpose: judges the modules that are not in the cache yet
// Output : the modules that make the game's native code modded, in the
//          process now (new ones first reported by the caller)
//-----------------------------------------------------------------------------
static ReasonMask_t ScriptMod_UpdateModules(CFileHasher& hasher, const ProcessFacts_t& facts, vector<ModuleVerdict_t>* const pNewNative)
{
	const ModuleContext_t context = ScriptMod_MakeModuleContext(facts, &hasher);
	ReasonMask_t nReasons = 0;

	for (const ModuleInfo_t& module : ScriptMod_EnumerateModules())
	{
		const string svKey = NormalizePath(module.m_svPath);

		{
			std::lock_guard<std::mutex> lock(s_ModuleMutex);
			const auto known = s_Modules.find(svKey);

			if (known != s_Modules.end())
			{
				if (IsNativeModdingKind(known->second.m_Kind))
					nReasons |= REASON_NATIVE;

				continue;
			}
		}

		// Hashing runs without the lock: the crash handler only try-locks it.
		const ModuleVerdict_t verdict = { module, ClassifyModule(module, context) };

		{
			std::lock_guard<std::mutex> lock(s_ModuleMutex);
			s_Modules.emplace(svKey, verdict);
		}

		if (IsNativeModdingKind(verdict.m_Kind))
		{
			nReasons |= REASON_NATIVE;

			if (pNewNative)
				pNewNative->push_back(verdict);
		}
	}

	return nReasons;
}

static string ScriptMod_FormatModules(const vector<ModuleVerdict_t>& modules)
{
	string svText;

	for (const ModuleVerdict_t& verdict : modules)
	{
		if (!svText.empty())
			svText += ", ";

		svText += verdict.m_Module.m_svName + " (" + ScriptMod_KindLabel(verdict.m_Kind) + ")";
	}

	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: the one-per-process scan: manifest, content tree and the modules
//          loaded so far
//-----------------------------------------------------------------------------
static void ScriptMod_ComputeProcessFacts()
{
	ProcessFacts_t* const pFacts = new ProcessFacts_t();
	vector<ModuleVerdict_t> nativeModules;
	size_t nModules = 0;

	try
	{
		pFacts->m_ModDir = std::filesystem::path(Launcher_GetModDir());
		pFacts->m_svModRoot = NormalizePath(ScriptMod_PathToString(pFacts->m_ModDir));
		pFacts->m_svSystemRoot = ScriptMod_GetWindowsDirectory();
		pFacts->m_svGameRoot = NormalizePath(ScriptMod_WideToUtf8(Launcher_GetRootDir()));
		pFacts->m_bManifestAvailable = ScriptMod_ReadManifest(pFacts->m_ModDir / string(MANIFEST_FILE_NAME),
			pFacts->m_Manifest, pFacts->m_svManifestError);

		CFileHasher hasher;

		if (pFacts->m_bManifestAvailable)
			ScriptMod_ScanContent(hasher, *pFacts);

		ScriptMod_UpdateModules(hasher, *pFacts, &nativeModules);

		std::lock_guard<std::mutex> lock(s_ModuleMutex);
		nModules = s_Modules.size();
	}
	catch (...)
	{
		pFacts->m_bManifestAvailable = false;
		pFacts->m_svManifestError = "scan failed";
	}

	s_pFacts = pFacts;
	s_pPublishedFacts.store(pFacts, std::memory_order_release);

	Msg(eDLL_T::ENGINE, "Script modding scan: manifest %s%s; r1delta tree %u changed, %u added, %u missing; "
		"%u modules, native modules changed or foreign: %s.\n",
		pFacts->m_bManifestAvailable ? "ok" : "unavailable",
		pFacts->m_bManifestAvailable ? "" : (" (" + pFacts->m_svManifestError + ")").c_str(),
		static_cast<unsigned>(pFacts->m_nContentChanged), static_cast<unsigned>(pFacts->m_nContentAdded),
		static_cast<unsigned>(pFacts->m_nContentMissing), static_cast<unsigned>(nModules),
		nativeModules.empty() ? "none" : ScriptMod_FormatModules(nativeModules).c_str());
}

static const ProcessFacts_t& ScriptMod_EnsureProcessFacts()
{
	std::call_once(s_ScanOnce, ScriptMod_ComputeProcessFacts);
	return *s_pFacts;
}

//-----------------------------------------------------------------------------
// Purpose: the enabled addon directories and archives; waits for the index
//          the first time, then falls back to the last list seen
//-----------------------------------------------------------------------------
static vector<string> ScriptMod_SnapshotEnabledAddons()
{
	static std::mutex s_Mutex;
	static vector<string> s_LastKnown;

	vector<string> addons;

	for (int nAttempt = 0; nAttempt < SCRIPT_MOD_ADDON_ATTEMPTS; ++nAttempt)
	{
		if (Addons_TryGetEnabledPaths(addons))
		{
			std::lock_guard<std::mutex> lock(s_Mutex);
			s_LastKnown = addons;
			return addons;
		}

		Sleep(SCRIPT_MOD_ADDON_RETRY_MS);
	}

	std::lock_guard<std::mutex> lock(s_Mutex);
	return s_LastKnown;
}

static bool ScriptMod_IsArchivePath(const string& svPath)
{
	constexpr size_t nExtLen = sizeof(SCRIPT_MOD_ARCHIVE_EXTENSION) - 1;

	return svPath.size() > nExtLen && _stricmp(svPath.c_str() + svPath.size() - nExtLen, SCRIPT_MOD_ARCHIVE_EXTENSION) == 0;
}

//-----------------------------------------------------------------------------
// Purpose: whether an enabled addon, a directory or an archive, has the file
//-----------------------------------------------------------------------------
static bool ScriptMod_AddonProvides(const vector<string>& addons, const string& svRelative)
{
	for (const string& svAddon : addons)
	{
		if (ScriptMod_IsArchivePath(svAddon))
		{
			// An archive is addressed by its file name.
			const string svName = ScriptMod_PathToString(std::filesystem::path(ScriptMod_Utf8ToWide(svAddon)).filename());
			uint64 nSize = 0;
			int64 nStamp = 0;

			if (Addons_StatFile(svName.c_str(), svRelative.c_str(), nSize, nStamp))
				return true;
		}
		else
		{
			std::error_code error;

			if (std::filesystem::is_regular_file(std::filesystem::path(ScriptMod_Utf8ToWide(svAddon)) / svRelative, error))
				return true;
		}
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: SHA-256 of '<mod dir>\<relative>', reusing the previous digest
//          while the file's time and size are unchanged
//-----------------------------------------------------------------------------
struct CachedHash_t
{
	std::filesystem::file_time_type m_WriteTime;
	uint64 m_nSize = 0;
	string m_svHex;
};

static std::mutex s_HashCacheMutex;
static std::unordered_map<string, CachedHash_t> s_HashCache;

static bool ScriptMod_HashCoreFile(CFileHasher& hasher, const std::filesystem::path& modDir, const string& svRelative, string& svHex)
{
	const std::filesystem::path path = modDir / svRelative;
	std::error_code error;

	const auto writeTime = std::filesystem::last_write_time(path, error);
	if (error)
		return false;

	const uint64 nSize = std::filesystem::file_size(path, error);
	if (error)
		return false;

	{
		std::lock_guard<std::mutex> lock(s_HashCacheMutex);
		const auto cached = s_HashCache.find(svRelative);

		if (cached != s_HashCache.end() && cached->second.m_WriteTime == writeTime && cached->second.m_nSize == nSize)
		{
			svHex = cached->second.m_svHex;
			return true;
		}
	}

	if (!hasher.HashFile(path, svHex))
		return false;

	std::lock_guard<std::mutex> lock(s_HashCacheMutex);
	s_HashCache[svRelative] = { writeTime, nSize, svHex };

	return true;
}

//-----------------------------------------------------------------------------
ScriptModClassification_t ScriptModState_Classify(vector<ScriptErrorFrame_t>& frames)
{
	ScriptModClassification_t result;

	try
	{
		const ProcessFacts_t& facts = ScriptMod_EnsureProcessFacts();
		result.m_bManifestAvailable = facts.m_bManifestAvailable;
		result.m_nReasons = facts.m_nReasons;

		CFileHasher hasher;

		// Modules that loaded after the scan.
		vector<ModuleVerdict_t> newNative;
		result.m_nReasons |= ScriptMod_UpdateModules(hasher, facts, &newNative);

		if (!newNative.empty())
		{
			Msg(eDLL_T::ENGINE, "Script modding scan: native modules loaded since: %s.\n",
				ScriptMod_FormatModules(newNative).c_str());
		}

		const vector<string> addons = ScriptMod_SnapshotEnabledAddons();

		if (!addons.empty())
			result.m_nReasons |= REASON_ADDONS;

		FrameFacts_t frameFacts;
		frameFacts.m_pfnAddonProvides = [&addons](const string& svRelative) {
			return ScriptMod_AddonProvides(addons, svRelative);
		};

		if (facts.m_bManifestAvailable)
		{
			frameFacts.m_pfnHashCoreFile = [&](const string& svRelative, string& svHex) {
				return ScriptMod_HashCoreFile(hasher, facts.m_ModDir, svRelative, svHex);
			};
		}

		for (ScriptErrorFrame_t& frame : frames)
		{
			const FrameVerdict_t verdict = ClassifyFrame(facts.m_Manifest, frame.m_svSource, frameFacts);
			frame.m_bModded = verdict.m_bModded;
			result.m_nReasons |= verdict.m_nReasons;
		}
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::ENGINE, "Script modding classification failed: %s\n", e.what());
	}
	catch (...)
	{
		Warning(eDLL_T::ENGINE, "Script modding classification failed\n");
	}

	return result;
}

//-----------------------------------------------------------------------------
void ScriptError_Classify(ScriptErrorReport_t& report)
{
	const ScriptModClassification_t classification = ScriptModState_Classify(report.m_Frames);
	report.m_nModdedReasons = classification.m_nReasons;

	const size_t nModdedFrames = static_cast<size_t>(std::count_if(report.m_Frames.begin(), report.m_Frames.end(),
		[](const ScriptErrorFrame_t& frame) { return frame.m_bModded; }));

	Msg(eDLL_T::ENGINE, "Script error classified (%s VM): modded: %s; %u of %u frames modded%s\n",
		report.m_pszVmContext ? report.m_pszVmContext : "?", ReasonText(report.m_nModdedReasons).c_str(),
		static_cast<unsigned>(nModdedFrames), static_cast<unsigned>(report.m_Frames.size()),
		classification.m_bManifestAvailable ? "" : "; content manifest unavailable, core not checked");
}

//-----------------------------------------------------------------------------
// Purpose: the body of the crash report's "Modded" section. Never blocks on
//          a lock another thread may hold.
//-----------------------------------------------------------------------------
static void ScriptMod_WriteCrashSection(string& svOut)
{
	const ProcessFacts_t* const pFacts = s_pPublishedFacts.load(std::memory_order_acquire);

	if (!pFacts)
	{
		svOut += "Modded: unknown (startup scan has not finished)\n";
		return;
	}

	ReasonMask_t nReasons = pFacts->m_nReasons;

	vector<string> addons;
	const bool bAddonsKnown = Addons_TryGetEnabledPaths(addons);

	if (bAddonsKnown && !addons.empty())
		nReasons |= REASON_ADDONS;

	// Modules the scan knows keep their verdict; the others (late loads,
	// injected hooks) are judged by name and location only, because the crash
	// handler does not hash DLLs.
	std::unordered_map<string, ModuleKind_t> known;
	std::unique_lock<std::mutex> lock(s_ModuleMutex, std::try_to_lock);

	if (lock.owns_lock())
	{
		for (const auto& entry : s_Modules)
			known.emplace(entry.first, entry.second.m_Kind);

		lock.unlock();
	}

	const ModuleContext_t context = ScriptMod_MakeModuleContext(*pFacts, nullptr);
	vector<ModuleVerdict_t> foreign;

	for (const ModuleInfo_t& module : ScriptMod_EnumerateModules())
	{
		const auto scanned = known.find(NormalizePath(module.m_svPath));
		const ModuleKind_t kind = scanned != known.end() ? scanned->second : ClassifyModule(module, context);

		if (kind == ModuleKind_t::MODIFIED || kind == ModuleKind_t::FOREIGN_GAME || kind == ModuleKind_t::FOREIGN_OTHER)
			foreign.push_back({ module, kind });

		if (IsNativeModdingKind(kind))
			nReasons |= REASON_NATIVE;
	}

	if (!pFacts->m_bManifestAvailable)
		svOut += "Modded: unknown for content (manifest unavailable: " + pFacts->m_svManifestError + ")";
	else
		svOut += nReasons ? "Modded: yes" : "Modded: no";

	if (nReasons)
		svOut += " (" + ReasonText(nReasons) + ")";

	svOut += "\n";

	if (pFacts->m_bManifestAvailable)
	{
		svOut += "R1Delta content: " + std::to_string(pFacts->m_nContentChanged) + " changed, "
			+ std::to_string(pFacts->m_nContentAdded) + " added, "
			+ std::to_string(pFacts->m_nContentMissing) + " missing vs the release manifest";

		const size_t nDiffering = pFacts->m_nContentChanged + pFacts->m_nContentAdded + pFacts->m_nContentMissing;

		if (nDiffering != 0)
			svOut += " [" + ScriptMod_FormatExamples(pFacts->m_ContentExamples, nDiffering) + "]";

		svOut += "\n";
	}

	svOut += "Enabled addons: ";

	if (!bAddonsKnown)
		svOut += "unknown (addon index not built yet)\n";
	else if (addons.empty())
		svOut += "none\n";
	else
	{
		for (size_t i = 0; i < addons.size(); ++i)
		{
			if (i != 0)
				svOut += "; ";

			svOut += addons[i];
		}

		svOut += "\n";
	}

	svOut += "Foreign native modules: ";

	if (foreign.empty())
	{
		svOut += "none\n";
		return;
	}

	const size_t nListed = std::min(foreign.size(), SCRIPT_MOD_MAX_LISTED_MODULES);

	for (size_t i = 0; i < nListed; ++i)
	{
		if (i != 0)
			svOut += "; ";

		svOut += foreign[i].m_Module.m_svPath + " (" + ScriptMod_KindLabel(foreign[i].m_Kind) + ")";
	}

	if (foreign.size() > nListed)
		svOut += "; ... " + std::to_string(foreign.size() - nListed) + " more";

	svOut += "\n";
}

//-----------------------------------------------------------------------------
void ScriptModState_Init(void)
{
	std::call_once(s_InitOnce, [] {
		RegisterCrashReportSection("Modded", &ScriptMod_WriteCrashSection);

		// The thread is detached: it ends after the scan and never touches
		// state that is destroyed at exit.
		std::thread([] {
			RegisterR1DeltaThread("ScriptModScan");
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

			try
			{
				ScriptMod_EnsureProcessFacts();
			}
			catch (...)
			{
			}
		}).detach();
	});
}
