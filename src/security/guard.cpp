//=============================================================================//
//
// Purpose: SDK guard diagnostics, testing switches and refusal reporting.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include <mutex>
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "security/command_policy.h"

// Guards that can report: every guard name is a string literal, so the table
// never needs more rows than there are guards.
constexpr int SEC_MAX_GUARDS = 96;

// At most one log line per guard per interval.
constexpr double SEC_LOG_INTERVAL_SECONDS = 1.0;

// Longest '-sec_disable' value kept.
constexpr size_t SEC_DISABLE_LIST_LENGTH = 1024;

struct SecGuardStats_t
{
	const char* m_pszName;
	std::atomic<uint64> m_nRefusals;
	std::atomic<uint64> m_nLastLogTick;
	uint64 m_nSuppressed;
};

static SecGuardStats_t s_Guards[SEC_MAX_GUARDS];
static std::atomic<int> s_nGuards{ 0 };
static std::mutex s_GuardsMutex;

static char s_szDisabled[SEC_DISABLE_LIST_LENGTH];
static std::once_flag s_DisabledOnce;

//-----------------------------------------------------------------------------
// Purpose: copies the '-sec_disable' value, lower case, comma separated
//-----------------------------------------------------------------------------
static void Sec_ReadDisabledList(void)
{
	const char* const pszValue = CommandLine()->ParmValue("-sec_disable", static_cast<const char*>(nullptr));
	if (!pszValue)
		return;

	strncpy_s(s_szDisabled, pszValue, _TRUNCATE);
	_strlwr_s(s_szDisabled);
	Warning(eDLL_T::ENGINE, "sec: guards disabled for testing: %s\n", s_szDisabled);
}

//-----------------------------------------------------------------------------
// Purpose: true when '-sec_disable' names the guard or 'all'
//-----------------------------------------------------------------------------
bool Sec_GuardDisabled(const char* const pszGuard)
{
	std::call_once(s_DisabledOnce, &Sec_ReadDisabledList);

	if (!s_szDisabled[0])
		return false;

	const size_t nGuardLength = strlen(pszGuard);
	const char* pszItem = s_szDisabled;

	while (*pszItem)
	{
		const char* const pszComma = strchr(pszItem, ',');
		const size_t nItemLength = pszComma ? static_cast<size_t>(pszComma - pszItem) : strlen(pszItem);

		if ((nItemLength == 3 && strncmp(pszItem, "all", 3) == 0) ||
			(nItemLength == nGuardLength && _strnicmp(pszItem, pszGuard, nItemLength) == 0))
			return true;

		if (!pszComma)
			break;

		pszItem = pszComma + 1;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: the stats row of a guard, created on first use; nullptr when the
//          table is full
//-----------------------------------------------------------------------------
static SecGuardStats_t* Sec_FindGuard(const char* const pszGuard, const bool bCreate)
{
	const int nGuards = s_nGuards.load(std::memory_order_acquire);

	for (int i = 0; i < nGuards; i++)
	{
		if (strcmp(s_Guards[i].m_pszName, pszGuard) == 0)
			return &s_Guards[i];
	}

	if (!bCreate)
		return nullptr;

	std::lock_guard<std::mutex> lock(s_GuardsMutex);

	const int nNow = s_nGuards.load(std::memory_order_relaxed);
	for (int i = nGuards; i < nNow; i++)
	{
		if (strcmp(s_Guards[i].m_pszName, pszGuard) == 0)
			return &s_Guards[i];
	}

	if (nNow >= SEC_MAX_GUARDS)
		return nullptr;

	s_Guards[nNow].m_pszName = pszGuard;
	s_nGuards.store(nNow + 1, std::memory_order_release);
	return &s_Guards[nNow];
}

//-----------------------------------------------------------------------------
// Purpose: counts a refusal and logs it, rate-limited per guard
//-----------------------------------------------------------------------------
void Sec_Refused(const char* const pszGuard, const char* const pszFormat, ...)
{
	SecGuardStats_t* const pStats = Sec_FindGuard(pszGuard, true);
	if (!pStats)
	{
		Error(eDLL_T::ENGINE, 0, "sec: guard table full, '%s' not counted\n", pszGuard);
		return;
	}

	pStats->m_nRefusals.fetch_add(1, std::memory_order_relaxed);

	const uint64 nNow = GetTickCount64();
	uint64 nLast = pStats->m_nLastLogTick.load(std::memory_order_relaxed);
	const uint64 nInterval = static_cast<uint64>(SEC_LOG_INTERVAL_SECONDS * 1000.0);

	if (nLast != 0 && nNow - nLast < nInterval)
		return;

	if (!pStats->m_nLastLogTick.compare_exchange_strong(nLast, nNow, std::memory_order_relaxed))
		return;

	char szReason[512];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szReason, sizeof(szReason), pszFormat, args);
	va_end(args);

	Warning(eDLL_T::ENGINE, "sec: %s refused: %s (%llu so far)\n", pszGuard, szReason,
		static_cast<unsigned long long>(pStats->m_nRefusals.load(std::memory_order_relaxed)));
}

//-----------------------------------------------------------------------------
// Purpose: counts an exemption, no log line
//-----------------------------------------------------------------------------
void Sec_Count(const char* const pszCounter)
{
	SecGuardStats_t* const pStats = Sec_FindGuard(pszCounter, true);
	if (pStats)
		pStats->m_nRefusals.fetch_add(1, std::memory_order_relaxed);
}

//-----------------------------------------------------------------------------
// Purpose: refusals of a guard so far
//-----------------------------------------------------------------------------
uint64 Sec_RefusalCount(const char* const pszGuard)
{
	const SecGuardStats_t* const pStats = Sec_FindGuard(pszGuard, false);
	return pStats ? pStats->m_nRefusals.load(std::memory_order_relaxed) : 0;
}

//-----------------------------------------------------------------------------
// Purpose: prints the refusal count of every guard that refused something
//-----------------------------------------------------------------------------
static void Sec_Stats_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	const int nGuards = s_nGuards.load(std::memory_order_acquire);
	Msg(eDLL_T::ENGINE, "sec_stats: %d guard(s) refused input%s\n", nGuards, s_szDisabled[0] ? " (some disabled by -sec_disable)" : "");

	for (int i = 0; i < nGuards; i++)
	{
		Msg(eDLL_T::ENGINE, "sec_stats %s %llu\n", s_Guards[i].m_pszName,
			static_cast<unsigned long long>(s_Guards[i].m_nRefusals.load(std::memory_order_relaxed)));
	}
}

static ConCommand sec_stats("sec_stats", Sec_Stats_f, "Print how often each input hardening guard refused input (docs/HARDENING.md).", FCVAR_NONE);

static constexpr const char* SEC_SERVERCMD_FILTER = "server_cmd_filter";

bool SecServerCmd_IsAllowed(const char* const pszText)
{
	if (Sec_GuardDisabled(SEC_SERVERCMD_FILTER))
		return true;

	if (SecServerCmd_IsTextAllowed(pszText))
		return true;

	Sec_Refused(SEC_SERVERCMD_FILTER, "server command '%.64s'", pszText);
	return false;
}


