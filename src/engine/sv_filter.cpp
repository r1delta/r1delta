//=============================================================================//
//
// Purpose: Native user/IP filters, ban commands and persistent ban lists.
//          Ownership follows Valve's engine/sv_filter.cpp; the TFO bindings
//          and storage layouts are recovered in docs/re/network.md section 5.
//          SDK policy extends these same native lists with platform user IDs,
//          address normalization and atomic persistence.
//
//=============================================================================//
#include "core/stdafx.h"
#include "common/timeconstants.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/sv_filter.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "igameevents.h"
#include "inetchannel.h"
#include "launcher/launcher.h"
#include "networksystem/p2p.h"

static IGameEventManager2* g_pGameEventManager;

// The engine's ban commands treat shorter durations as permanent.
static constexpr double BAN_MIN_MINUTES = 0.01;


static constexpr uint64 FNV1A_OFFSET_BASIS = 14695981039346656037ULL;
static constexpr uint64 FNV1A_PRIME = 1099511628211ULL;

//-----------------------------------------------------------------------------
// Purpose: count and hash of a list's raw entries
//-----------------------------------------------------------------------------
template <typename T>
static BanListState_t BanList_GetState(const CUtlVector<T>& list)
{
	BanListState_t state = { list.Count(), FNV1A_OFFSET_BASIS };
	const uint8* const pBytes = reinterpret_cast<const uint8*>(list.Base());
	const size_t nBytes = static_cast<size_t>(list.Count()) * sizeof(T);

	for (size_t i = 0; i < nBytes; i++)
	{
		state.m_nHash ^= pBytes[i];
		state.m_nHash *= FNV1A_PRIME;
	}

	return state;
}

BanListState_t BanList_GetUserState()
{
	return BanList_GetState(*g_pUserFilters);
}

BanListState_t BanList_GetIPState()
{
	return BanList_GetState(*g_pIPFilters);
}

//-----------------------------------------------------------------------------
// Purpose: true when a timed ban has ended
//-----------------------------------------------------------------------------
static bool BanList_HasEnded(const float flBanEndTime)
{
	return flBanEndTime != 0.0f && flBanEndTime <= *g_pRealTime;
}

void BanList_PruneExpired()
{
	for (int i = g_pUserFilters->Count() - 1; i >= 0; i--)
	{
		if (BanList_HasEnded(g_pUserFilters->Base()[i].m_flBanEndTime))
			v_Filter_RemoveUserFilter(0, i);
	}

	for (int i = g_pIPFilters->Count() - 1; i >= 0; i--)
	{
		if (BanList_HasEnded(g_pIPFilters->Base()[i].m_flBanEndTime))
			v_Filter_RemoveIPFilter(0, i);
	}
}

bool BanList_FormatUserId(const UserFilter_t& filter, char* const pszOut, const size_t nOutSize)
{
	if (filter.m_nIdType == USERID_TYPE_PLATFORM)
	{
		snprintf(pszOut, nOutSize, "%llu", static_cast<unsigned long long>(filter.m_nPlatformUserId));
		return true;
	}

	snprintf(pszOut, nOutSize, "%s[idtype %d]", v_GetUserIDString(&filter), filter.m_nIdType);
	return false;
}

int BanList_FindPlatformUser(const uint64 nPlatformUserId)
{
	for (int i = 0; i < g_pUserFilters->Count(); i++)
	{
		const UserFilter_t& filter = g_pUserFilters->Base()[i];

		if (filter.m_nIdType == USERID_TYPE_PLATFORM && filter.m_nPlatformUserId == nPlatformUserId)
			return i;
	}

	return -1;
}

bool BanList_IsPlatformUserBanned(const uint64 nPlatformUserId)
{
	const int nIndex = BanList_FindPlatformUser(nPlatformUserId);
	return nIndex != -1 && !BanList_HasEnded(g_pUserFilters->Base()[nIndex].m_flBanEndTime);
}

bool BanList_AddPlatformUser(const uint64 nPlatformUserId, const float flMinutes)
{
	int nIndex = BanList_FindPlatformUser(nPlatformUserId);

	if (nIndex == -1)
	{
		const int nCount = g_pUserFilters->Count();

		if (nCount >= BANLIST_MAX_ENTRIES)
			return false;

		// CUtlVector uses the same process heap as the native module's CRT
		// (tier0/memstd.h), including blocks originally allocated by banid.
		nIndex = g_pUserFilters->AddToTail();
		UserFilter_t& filter = (*g_pUserFilters)[nIndex];
		memset(&filter, 0, sizeof(filter));
		filter.m_nIdType = USERID_TYPE_PLATFORM;
		filter.m_nPlatformUserId = nPlatformUserId;
	}

	// Same rule as the engine's banid: the end time is a float of realtime.
	UserFilter_t& filter = g_pUserFilters->Base()[nIndex];
	filter.m_flBanTime = flMinutes;
	filter.m_flBanEndTime = flMinutes == 0.0f ? 0.0f : static_cast<float>(flMinutes * 60.0 + *g_pRealTime);

	return true;
}

void BanList_RemoveUser(const int nIndex)
{
	Assert(nIndex >= 0 && nIndex < g_pUserFilters->Count());
	v_Filter_RemoveUserFilter(0, nIndex);
}

void BanList_RemoveIP(const int nIndex)
{
	Assert(nIndex >= 0 && nIndex < g_pIPFilters->Count());
	v_Filter_RemoveIPFilter(0, nIndex);
}

//-----------------------------------------------------------------------------
// Purpose: removes the last entry until the list is empty
//-----------------------------------------------------------------------------
template <typename T>
static bool BanList_RemoveAll(CUtlVector<T>& list, void(*pfnRemove)(int64, int))
{
	while (list.Count() > 0)
	{
		const int nCount = list.Count();
		pfnRemove(0, nCount - 1);

		if (list.Count() != nCount - 1)
			return false;
	}

	return true;
}

bool BanList_RemoveAllUsers()
{
	return BanList_RemoveAll(*g_pUserFilters, v_Filter_RemoveUserFilter);
}

bool BanList_RemoveAllIPs()
{
	return BanList_RemoveAll(*g_pIPFilters, v_Filter_RemoveIPFilter);
}

bool BanList_NormalizeIPArgument(const char* const pszInput, char* const pszOut, const size_t nOutSize)
{
	char szAddress[128];
	snprintf(szAddress, sizeof(szAddress), "%s", pszInput);

	char* pszFirst = szAddress;
	while (*pszFirst && isspace(static_cast<unsigned char>(*pszFirst)))
		++pszFirst;

	char* pszEnd = pszFirst + strlen(pszFirst);
	while (pszEnd > pszFirst && isspace(static_cast<unsigned char>(pszEnd[-1])))
		*--pszEnd = '\0';

	if (pszEnd - pszFirst >= 2 && pszFirst[0] == '"' && pszEnd[-1] == '"')
	{
		++pszFirst;
		*--pszEnd = '\0';
	}

	if (pszFirst[0] == '[')
	{
		char* const pszBracket = strchr(pszFirst + 1, ']');
		if (!pszBracket)
			return false;

		*pszBracket = '\0';
		++pszFirst;
	}

	IN_ADDR ipv4;
	if (InetPtonA(AF_INET, pszFirst, &ipv4) == 1)
		return InetNtopA(AF_INET, &ipv4, pszOut, nOutSize) != nullptr;

	IN6_ADDR ipv6;
	if (InetPtonA(AF_INET6, pszFirst, &ipv6) != 1)
		return false;

	if (IN6_IS_ADDR_V4MAPPED(&ipv6))
		return InetNtopA(AF_INET, &ipv6.s6_addr[12], pszOut, nOutSize) != nullptr;

	if (IN6_IS_ADDR_LOOPBACK(&ipv6))
	{
		snprintf(pszOut, nOutSize, "127.0.0.1");
		return true;
	}

	return false;
}


bool BanList_IsDigits(const char* const pszText)
{
	if (!pszText[0])
		return false;

	for (const char* p = pszText; *p; ++p)
	{
		if (!isdigit(static_cast<unsigned char>(*p)))
			return false;
	}

	return true;
}

bool BanList_ParseMinutes(const char* const pszText, float& flMinutes)
{
	char* pszEnd = nullptr;
	const double flValue = strtod(pszText, &pszEnd);

	if (pszEnd == pszText || *pszEnd || !std::isfinite(flValue) || flValue < 0.0)
		return false;

	flMinutes = flValue < BAN_MIN_MINUTES ? 0.0f : static_cast<float>(flValue);
	return true;
}

bool BanList_ParseUniqueId(const char* const pszText, uint64& nId)
{
	if (!BanList_IsDigits(pszText))
		return false;

	nId = 0;
	for (const char* p = pszText; *p; ++p)
	{
		const uint64 nDigit = static_cast<uint64>(*p - '0');

		if (nId > (UINT64_MAX - nDigit) / 10)
			return false;

		nId = nId * 10 + nDigit;
	}

	return nId != 0;
}

void BanList_JoinArgs(const CCommand& args, const int nFirst, char* const pszOut, const size_t nOutSize)
{
	string svJoined;

	for (int i = nFirst; i < args.ArgC(); i++)
		svJoined += args.Arg(i);

	snprintf(pszOut, nOutSize, "%s", svJoined.c_str());
}

void BanList_FormatDuration(const float flMinutes, char* const pszOut, const size_t nOutSize)
{
	if (flMinutes == 0.0f)
		snprintf(pszOut, nOutSize, "permanently");
	else
		snprintf(pszOut, nOutSize, "for %.2f minutes", flMinutes);
}

void BanList_FormatIPv4(const uint32 nAddress, char* const pszOut, const size_t nOutSize)
{
	const uint8* const pOctets = reinterpret_cast<const uint8*>(&nAddress);
	snprintf(pszOut, nOutSize, "%u.%u.%u.%u", pOctets[0], pOctets[1], pOctets[2], pOctets[3]);
}

float BanList_RemainingMinutes(const float flBanEndTime)
{
	const float flRemaining = (flBanEndTime - static_cast<float>(*g_pRealTime)) / static_cast<float>(SECONDS_PER_MINUTE);

	return flRemaining > 0.0f ? flRemaining : 0.0f;
}


///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSV_BanListBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_EngineDll, 0x14A070, "48 83 EC 28 8B 0D ?? ?? ?? ?? 8B C1 4C 63 CA 41 2B C1 FF C8").GetPtr(v_Filter_RemoveUserFilter);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_EngineDll, 0x14A010, "48 83 EC 28 8B 0D ?? ?? ?? ?? 8B C1 4C 63 CA 41 2B C1 FF C8").GetPtr(v_Filter_RemoveIPFilter);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	void(*v_Filter_GrowUserFilters)(int64, int64);
	Module_CheckedRVA(g_EngineDll, 0x14A1A0, "48 83 EC 28 4C 8B 0D ?? ?? ?? ?? 4D 85 C9 0F 88 AA 00 00 00").GetPtr(v_Filter_GrowUserFilters);
	Module_CheckedRVA(g_EngineDll, 0x140C20, "C6 05 ?? ?? ?? ?? 00 8B 11 83 EA 03 74 4D 83 FA 01 74 19").GetPtr(v_GetUserIDString);

	g_pUserFilters = g_EngineDll.Offset(0x264D1B0).RCast<CUtlVector<UserFilter_t>*>();
	g_pIPFilters = g_EngineDll.Offset(0x264D1D8).RCast<CUtlVector<IPFilter_t>*>();
	g_pRealTime = g_EngineDll.Offset(0x22EFB80).RCast<const double*>();

	LogFunAdr("Filter_RemoveUserFilter", v_Filter_RemoveUserFilter);
	LogFunAdr("Filter_RemoveIPFilter", v_Filter_RemoveIPFilter);
	LogFunAdr("Filter_GrowUserFilters", v_Filter_GrowUserFilters);
	LogFunAdr("GetUserIDString", v_GetUserIDString);
	LogVarAdr("g_UserFilters", g_pUserFilters);
	LogVarAdr("g_IPFilters", g_pIPFilters);
	LogVarAdr("realtime", g_pRealTime);
});


//-----------------------------------------------------------------------------
// Convars (identical to the original's registration)
//-----------------------------------------------------------------------------
static ConVar sv_banlist_autosave("sv_banlist_autosave", "1", FCVAR_ARCHIVE, "Automatically save ban lists after modification commands.");

static constexpr const wchar_t* BANLIST_CFG_DIR = L"cfg";
static constexpr const char* BANLIST_USER_FILE = "banned_user.cfg";
static constexpr const char* BANLIST_IP_FILE = "banned_ip.cfg";

// First and last line of both files: executing the file must not rewrite it.
static constexpr const char* BANLIST_FILE_HEADER = "sv_banlist_autosave 0\r\n";
static constexpr const char* BANLIST_FILE_FOOTER = "sv_banlist_autosave 1\r\n";

//-----------------------------------------------------------------------------
// Purpose: UTF-8 form of a path for console output
//-----------------------------------------------------------------------------
static string BanList_PathToUTF8(const wstring& svPath)
{
	const int nLen = WideCharToMultiByte(CP_UTF8, 0, svPath.c_str(), static_cast<int>(svPath.size()), nullptr, 0, nullptr, nullptr);
	string svOut(static_cast<size_t>(nLen), '\0');

	WideCharToMultiByte(CP_UTF8, 0, svPath.c_str(), static_cast<int>(svPath.size()), svOut.data(), nLen, nullptr, nullptr);
	return svOut;
}

//-----------------------------------------------------------------------------
// Purpose: writes '<mod>\cfg\<file>' through a temporary file and a replacing
//          move, so a reader never sees a partial file
// Output : ERROR_SUCCESS or the Win32 error
//-----------------------------------------------------------------------------
static DWORD BanList_WriteFileAtomic(const char* const pszFileName, const string& svContents, wstring& svPath)
{
	const wstring svCfgDir = Launcher_GetModDir() + L"\\" + BANLIST_CFG_DIR;

	if (!CreateDirectoryW(svCfgDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
		return GetLastError();

	const string svFileName(pszFileName);
	svPath = svCfgDir + L"\\" + wstring(svFileName.begin(), svFileName.end());

	const wstring svTempPath = svPath + L".tmp." + std::to_wstring(GetCurrentProcessId());

	const HANDLE hFile = CreateFileW(svTempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE)
		return GetLastError();

	DWORD nWritten = 0;
	const BOOL bWritten = WriteFile(hFile, svContents.data(), static_cast<DWORD>(svContents.size()), &nWritten, nullptr)
		&& nWritten == svContents.size() && FlushFileBuffers(hFile);
	const DWORD nWriteError = bWritten ? ERROR_SUCCESS : GetLastError();

	CloseHandle(hFile);

	if (!bWritten)
	{
		DeleteFileW(svTempPath.c_str());
		return nWriteError != ERROR_SUCCESS ? nWriteError : ERROR_WRITE_FAULT;
	}

	if (!MoveFileExW(svTempPath.c_str(), svPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		const DWORD nMoveError = GetLastError();
		DeleteFileW(svTempPath.c_str());
		return nMoveError;
	}

	return ERROR_SUCCESS;
}

bool BanList_WriteUserFile(const bool bAnnounce)
{
	string svContents = BANLIST_FILE_HEADER;
	int nWritten = 0;
	int nSkipped = 0;

	for (int i = 0; i < g_pUserFilters->Count(); i++)
	{
		const UserFilter_t& filter = g_pUserFilters->Base()[i];

		if (filter.m_flBanTime != 0.0f)
			continue;

		char szId[64];
		if (!BanList_FormatUserId(filter, szId, sizeof(szId)))
		{
			nSkipped++;
			continue;
		}

		svContents += "banid 0 ";
		svContents += szId;
		svContents += "\r\n";
		nWritten++;
	}

	svContents += BANLIST_FILE_FOOTER;

	wstring svPath;
	const DWORD nError = BanList_WriteFileAtomic(BANLIST_USER_FILE, svContents, svPath);

	if (nError != ERROR_SUCCESS)
	{
		Msg(eDLL_T::ENGINE, "writeid: failed to write cfg/%s (Win32 error %lu).\n", BANLIST_USER_FILE, nError);
		return false;
	}

	if (bAnnounce)
	{
		Msg(eDLL_T::ENGINE, "writeid: wrote %d permanent user ban%s to %s%s.\n",
			nWritten, nWritten == 1 ? "" : "s", BanList_PathToUTF8(svPath).c_str(), nSkipped ? " (unsupported IDs skipped)" : "");
	}

	return true;
}

bool BanList_WriteIPFile(const bool bAnnounce)
{
	string svContents = BANLIST_FILE_HEADER;
	int nWritten = 0;

	for (int i = 0; i < g_pIPFilters->Count(); i++)
	{
		const IPFilter_t& filter = g_pIPFilters->Base()[i];

		if (filter.m_flBanTime != 0.0f)
			continue;

		const uint8* const pOctets = reinterpret_cast<const uint8*>(&filter.m_nCompare);
		char szLine[64];

		snprintf(szLine, sizeof(szLine), "addip 0 %u.%u.%u.%u\r\n", pOctets[0], pOctets[1], pOctets[2], pOctets[3]);
		svContents += szLine;
		nWritten++;
	}

	svContents += BANLIST_FILE_FOOTER;

	wstring svPath;
	const DWORD nError = BanList_WriteFileAtomic(BANLIST_IP_FILE, svContents, svPath);

	if (nError != ERROR_SUCCESS)
	{
		Msg(eDLL_T::ENGINE, "writeip: failed to write cfg/%s (Win32 error %lu).\n", BANLIST_IP_FILE, nError);
		return false;
	}

	if (bAnnounce)
	{
		Msg(eDLL_T::ENGINE, "writeip: wrote %d permanent IP ban%s to %s.\n",
			nWritten, nWritten == 1 ? "" : "s", BanList_PathToUTF8(svPath).c_str());
	}

	return true;
}

void BanList_AutosaveUsers(const BanListState_t& before)
{
	if (sv_banlist_autosave.GetBool() && BanList_GetUserState() != before)
		BanList_WriteUserFile(false);
}

void BanList_AutosaveIPs(const BanListState_t& before)
{
	if (sv_banlist_autosave.GetBool() && BanList_GetIPState() != before)
		BanList_WriteIPFile(false);
}

// IGameEventManager2 and IGameEvent virtual slots.
static constexpr int GAMEEVENTMANAGER_CREATEEVENT_VFUNC = 6;   // IGameEvent* (const char* pszName, bool bForce, int* pCookie)
static constexpr int GAMEEVENTMANAGER_FIREEVENT_VFUNC = 7;     // bool (IGameEvent* pEvent, bool bDontBroadcast)
static constexpr int GAMEEVENT_SETINT_VFUNC = 11;              // void (const char* pszKey, int nValue)
static constexpr int GAMEEVENT_SETSTRING_VFUNC = 14;           // void (const char* pszKey, const char* pszValue)

// An all-digit argument of at most this many digits is a session userid
// (banid) or a list slot (removeid); a longer one is a unique id.
static constexpr size_t BAN_SHORT_NUMBER_MAX_DIGITS = 7;

static constexpr int BANID_MIN_ARGS = 3;
static constexpr int BANID_MAX_ARGS = 4;

// The engine's banid reason, and the one for a refused connection (the
// engine's connection filter text).
static constexpr const char* BAN_KICK_REASON = "Kicked and banned";
//-----------------------------------------------------------------------------
// Purpose: the connected client with this userid, or the connected human
//          client with this platform_user_id
//-----------------------------------------------------------------------------
static IClient* SV_FindClientByUserID(const int nUserID)
{
	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (pClient->IsConnected() && pClient->GetUserID() == nUserID)
			return pClient;
	}

	return nullptr;
}

static IClient* SV_FindClientByPlatformUserId(const uint64 nPlatformUserId)
{
	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (pClient->IsConnected() && !pClient->IsFakeClient()
			&& CGameClient::FromIClient(pClient)->GetPlatformUserId() == nPlatformUserId)
		{
			return pClient;
		}
	}

	return nullptr;
}


//-----------------------------------------------------------------------------
// Purpose: server_addban with the fields the engine's banid sets
//-----------------------------------------------------------------------------
static void SV_FireAddBanEvent(IClient* const pSubject, const char* const pszNetworkId, const float flMinutes, const bool bKicked)
{
	IGameEvent* const pEvent = g_pGameEventManager->CreateEvent("server_addban", false, nullptr);
	if (!pEvent)
		return;

	char szDuration[64];
	BanList_FormatDuration(flMinutes, szDuration, sizeof(szDuration));

	pEvent->SetString("name", pSubject ? pSubject->GetClientName() : "");
	pEvent->SetInt("userid", pSubject ? pSubject->GetUserID() : 0);
	pEvent->SetString("networkid", pszNetworkId);
	pEvent->SetString("ip", "");
	pEvent->SetString("duration", szDuration);
	pEvent->SetString("by", SV_GetCommandIssuerName());
	pEvent->SetInt("kicked", bKicked ? 1 : 0);
	g_pGameEventManager->FireEvent(pEvent, false);
}

//-----------------------------------------------------------------------------
// Purpose: server_removeban with the fields the engine's removeid sets
//-----------------------------------------------------------------------------
static void SV_FireRemoveBanEvent(const char* const pszNetworkId)
{
	IGameEvent* const pEvent = g_pGameEventManager->CreateEvent("server_removeban", false, nullptr);
	if (!pEvent)
		return;

	pEvent->SetString("networkid", pszNetworkId);
	pEvent->SetString("ip", "");
	pEvent->SetString("by", SV_GetCommandIssuerName());
	g_pGameEventManager->FireEvent(pEvent, false);
}

//-----------------------------------------------------------------------------
// Purpose: banid <minutes> <userid | uniqueid> [kick]
//-----------------------------------------------------------------------------
DECLARE_HOOK(banid, "engine.dll + 0x1497C0 : 48 8B C4 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 C8 FE FF FF",
	[](auto&, const CCommand& args) -> void
{
	float flMinutes = 0.0f;

	if (args.ArgC() < BANID_MIN_ARGS || args.ArgC() > BANID_MAX_ARGS || !BanList_ParseMinutes(args.Arg(1), flMinutes))
	{
		Msg(eDLL_T::NONE, "Usage: banid <minutes> <userid | uniqueid> {kick}\n");
		return;
	}

	const char* const pszTarget = args.Arg(2);
	const bool bKick = args.ArgC() == BANID_MAX_ARGS && _stricmp(args.Arg(3), "kick") == 0;

	IClient* pClient = nullptr;
	uint64 nPlatformUserId = 0;

	if (BanList_IsDigits(pszTarget) && strlen(pszTarget) <= BAN_SHORT_NUMBER_MAX_DIGITS)
	{
		const int nUserID = atoi(pszTarget);
		pClient = SV_FindClientByUserID(nUserID);

		if (!pClient || pClient->IsFakeClient())
		{
			Msg(eDLL_T::NONE, "Error: Player with UserID %d not found.\n", nUserID);
			Msg(eDLL_T::NONE, "Note: To ban an offline player, use their UniqueID.\n");
			return;
		}

		nPlatformUserId = CGameClient::FromIClient(pClient)->GetPlatformUserId();

		if (!nPlatformUserId)
		{
			Msg(eDLL_T::NONE, "Error: Could not retrieve UniqueID for player with UserID %d.\n", nUserID);
			return;
		}
	}
	else if (BanList_ParseUniqueId(pszTarget, nPlatformUserId))
	{
		pClient = SV_FindClientByPlatformUserId(nPlatformUserId);
	}
	else
	{
		Msg(eDLL_T::NONE, "Error: Invalid UserID or UniqueID format '%s'. Must be a positive integer.\n", pszTarget);
		return;
	}

	char szId[32];
	snprintf(szId, sizeof(szId), "%llu", static_cast<unsigned long long>(nPlatformUserId));

	const BanListState_t before = BanList_GetUserState();
	const bool bExisted = BanList_FindPlatformUser(nPlatformUserId) != -1;

	if (!BanList_AddPlatformUser(nPlatformUserId, flMinutes))
	{
		Msg(eDLL_T::NONE, "Error: user ID ban list is full (%d entries).\n", BANLIST_MAX_ENTRIES);
		return;
	}

	if (bExisted)
		Msg(eDLL_T::NONE, "User ID %s ban updated: duration %.2f minutes.\n", szId, flMinutes);
	else
		Msg(eDLL_T::NONE, "Added user ID %s to ban list for %.2f minutes.\n", szId, flMinutes);

	const bool bKicked = bKick && pClient;
	SV_FireAddBanEvent(pClient, pClient ? pClient->GetNetworkIDString() : szId, flMinutes, bKicked);

	if (bKicked)
	{
		Msg(eDLL_T::NONE, "Kicking player %s (ID: %s) due to ban command.\n", pClient->GetClientName(), szId);
	}
	else if (bKick)
	{
		Msg(eDLL_T::NONE, "Note: Player with user ID %s is not currently online, cannot kick.\n", szId);
	}

	if (bKicked)
	{
		char szDuration[64];
		char szMessage[128];

		BanList_FormatDuration(flMinutes, szDuration, sizeof(szDuration));
		snprintf(szMessage, sizeof(szMessage), "You have been kicked and banned %s by the server.\n", szDuration);

		pClient->ClientPrintf("%s", szMessage);
		pClient->Disconnect(SV_CLIENT_DISCONNECT_REASON_ADMIN, "%s", BAN_KICK_REASON);
	}

	BanList_AutosaveUsers(before);
});

//-----------------------------------------------------------------------------
// Purpose: removeid <slot | uniqueid>
//-----------------------------------------------------------------------------
DECLARE_HOOK(removeid, "engine.dll + 0x1492E0 : 40 55 56 57 48 81 EC 90 00 00 00 48 C7 44 24 30 FE FF FF FF",
	[](auto&, const CCommand& args) -> void
{
	if (args.ArgC() != 2)
	{
		Msg(eDLL_T::NONE, "Usage: removeid <slot | uniqueid>\n");
		return;
	}

	const char* const pszTarget = args.Arg(1);
	const int nCount = g_pUserFilters->Count();
	int nIndex = -1;
	int nSlot = 0;

	if (BanList_IsDigits(pszTarget) && strlen(pszTarget) <= BAN_SHORT_NUMBER_MAX_DIGITS)
	{
		nSlot = atoi(pszTarget);

		if (nSlot < 1 || nSlot > nCount)
		{
			Msg(eDLL_T::NONE, "Error: Invalid slot number %d. Use 'listid' to see valid slots.\n", nSlot);
			return;
		}

		nIndex = nSlot - 1;
	}
	else
	{
		for (int i = 0; i < nCount; i++)
		{
			char szId[64];

			if (BanList_FormatUserId(g_pUserFilters->Base()[i], szId, sizeof(szId)) && _stricmp(szId, pszTarget) == 0)
			{
				nIndex = i;
				break;
			}
		}

		if (nIndex == -1)
		{
			Msg(eDLL_T::NONE, "Error: user ID %s not found in the ban list.\n", pszTarget);
			return;
		}
	}

	const BanListState_t before = BanList_GetUserState();

	char szId[64];
	BanList_FormatUserId(g_pUserFilters->Base()[nIndex], szId, sizeof(szId));
	BanList_RemoveUser(nIndex);

	if (nSlot)
		Msg(eDLL_T::NONE, "Removed user ID ban entry in slot %d (ID: %s).\n", nSlot, szId);
	else
		Msg(eDLL_T::NONE, "Removed user ID ban for %s.\n", szId);
	SV_FireRemoveBanEvent(szId);

	BanList_AutosaveUsers(before);
});

//-----------------------------------------------------------------------------
// Purpose: listid
//-----------------------------------------------------------------------------
DECLARE_HOOK(listid, "engine.dll + 0x1497B0 : C2 00 00 CC CC CC CC CC CC CC CC CC CC CC CC CC",
	[](auto&, const CCommand& args) -> void
{
	NOTE_UNUSED(args);
	BanList_PruneExpired();

	const int nCount = g_pUserFilters->Count();

	if (!nCount)
	{
		Msg(eDLL_T::NONE, "User ID ban list is empty.\n");
		return;
	}

	Msg(eDLL_T::NONE, "User ID Ban List: %d entr%s\n", nCount, nCount == 1 ? "y" : "ies");
	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);

	for (int i = 0; i < nCount; i++)
	{
		const UserFilter_t& filter = g_pUserFilters->Base()[i];
		char szId[64];

		BanList_FormatUserId(filter, szId, sizeof(szId));

		if (filter.m_flBanTime == 0.0f)
			Msg(eDLL_T::NONE, "%d %s : permanent\n", i + 1, szId);
		else
			Msg(eDLL_T::NONE, "%d %s : %.3f min remaining (%.3f total)\n", i + 1, szId,
				BanList_RemainingMinutes(filter.m_flBanEndTime), filter.m_flBanTime);
	}

	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);
});

//-----------------------------------------------------------------------------
// Purpose: writeid
//-----------------------------------------------------------------------------
DECLARE_HOOK(writeid, "engine.dll + 0x1491D0 : 48 89 5C 24 10 56 48 81 EC 50 01 00 00 41 B8 04 01 00 00",
	[](auto&, const CCommand& args) -> void
{
	NOTE_UNUSED(args);
	BanList_WriteUserFile(true);
});

//-----------------------------------------------------------------------------
// Purpose: removeallids
//-----------------------------------------------------------------------------
static void Filter_RemoveAllIDs_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	const BanListState_t before = BanList_GetUserState();

	if (BanList_RemoveAllUsers())
		Msg(eDLL_T::NONE, "Removed all %d user ID ban entries.\n", before.m_nCount);
	else
		Msg(eDLL_T::NONE, "Error: user ID ban list could not be cleared.\n");

	BanList_AutosaveUsers(before);
}

// Not an engine command; name, help and flags as the original's registration.
static ConCommand removeallids("removeallids", Filter_RemoveAllIDs_f, "Remove all user IDs from the ban list.", FCVAR_NONE);
static constexpr size_t IPBAN_ARG_MAX = 128;
static constexpr size_t IPBAN_COMMAND_MAX = 256;

// The original's reason for players dropped by an IP ban.
static constexpr const char* IPBAN_KICK_REASON = "Banned by IP address";

//-----------------------------------------------------------------------------
// Purpose: runs one of the engine's IP commands on "<command> <arguments>"
//-----------------------------------------------------------------------------
template <typename Hook>
static void SV_RunEngineIPCommand(Hook& hook, const char* const pszLine)
{
	CCommand command;

	if (!command.Tokenize(pszLine))
	{
		Error(eDLL_T::ENGINE, 0, "%s: cannot tokenize \"%s\"\n", __FUNCTION__, pszLine);
		return;
	}

	hook.Original(command);
}

//-----------------------------------------------------------------------------
// Purpose: drops every connected player the IP ban list refuses
// Input  : *pszAddress - the address just banned, for the message
//
// The engine's addip kicks only the first matching player.
//-----------------------------------------------------------------------------
static void SV_KickBannedAddresses(const char* const pszAddress)
{
	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (!pClient->IsConnected() || pClient->IsFakeClient())
			continue;

		INetChannel* const pChannel = pClient->GetNetChannel();
		const netadr_t* const pAddress = pChannel ? &pChannel->GetRemoteAddress() : nullptr;

		if (pAddress && BanList_IsAddressBanned(pAddress))
		{
			Msg(eDLL_T::NONE, "Kicking player %s (IP: %s) due to active ban.\n", pClient->GetClientName(), pszAddress);
			pClient->Disconnect(SV_CLIENT_DISCONNECT_REASON_ADMIN, "%s", IPBAN_KICK_REASON);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: addip <minutes> <ip-address>, also banip
//-----------------------------------------------------------------------------
DECLARE_HOOK(Filter_Add_f, "engine.dll + 0x1483F0 : 48 8B C4 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 60 01 00 00",
	[](auto& hook, const CCommand& args) -> void
{
	const char* const pszCommand = args.Arg(0);
	float flMinutes = 0.0f;

	if (args.ArgC() < 3 || !BanList_ParseMinutes(args.Arg(1), flMinutes))
	{
		Msg(eDLL_T::NONE, "Usage: %s <minutes> <ipaddress>\n", pszCommand);
		return;
	}

	char szArgument[IPBAN_ARG_MAX];
	char szAddress[INET_ADDRSTRLEN];
	BanList_JoinArgs(args, 2, szArgument, sizeof(szArgument));

	if (!BanList_NormalizeIPArgument(szArgument, szAddress, sizeof(szAddress)))
	{
		Msg(eDLL_T::NONE, "Error: Invalid IP address format '%s'. Use IPv4 (e.g., 1.2.3.4); IPv4-mapped IPv6 and ::1 are accepted.\n", szArgument);
		return;
	}

	char szLine[IPBAN_COMMAND_MAX];
	snprintf(szLine, sizeof(szLine), "%s %s %s", pszCommand, args.Arg(1), szAddress);

	const BanListState_t before = BanList_GetIPState();
	SV_RunEngineIPCommand(hook, szLine);
	const BanListState_t after = BanList_GetIPState();

	if (after.m_nCount > before.m_nCount)
	{
		Msg(eDLL_T::NONE, "Added IP address %s to ban list for %.2f minutes.\n", szAddress, flMinutes);
		SV_KickBannedAddresses(szAddress);
	}
	else if (after != before)
	{
		Msg(eDLL_T::NONE, "IP address %s ban updated: duration %.2f minutes.\n", szAddress, flMinutes);
		SV_KickBannedAddresses(szAddress);
	}
	else
	{
		// The engine refused the entry: the list is full.
		Msg(eDLL_T::NONE, "Error: IP address %s was not added to the ban list.\n", szAddress);
	}

	BanList_AutosaveIPs(before);
});

//-----------------------------------------------------------------------------
// Purpose: removeip <ip-address | entry-number>
//-----------------------------------------------------------------------------
DECLARE_HOOK(removeip, "engine.dll + 0x148B20 : 48 8B C4 56 57 41 56 48 83 EC 70 48 C7 40 B8 FE FF FF FF",
	[](auto& hook, const CCommand& args) -> void
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::NONE, "Usage: removeip <slot | ipaddress>\n");
		return;
	}

	char szArgument[IPBAN_ARG_MAX];
	char szTarget[INET_ADDRSTRLEN];
	BanList_JoinArgs(args, 1, szArgument, sizeof(szArgument));

	const bool bEntryNumber = BanList_IsDigits(szArgument);
	int nEntry = 0;

	if (bEntryNumber)
	{
		BanList_PruneExpired();

		// The engine removes by entry number when the argument has no dot.
		nEntry = atoi(szArgument);

		if (nEntry < 1 || nEntry > g_pIPFilters->Count())
		{
			Msg(eDLL_T::NONE, "Error: Invalid slot number %d. Use 'listip' to see valid slots.\n", nEntry);
			return;
		}

		BanList_FormatIPv4(g_pIPFilters->Base()[nEntry - 1].m_nCompare, szTarget, sizeof(szTarget));
	}
	else if (!BanList_NormalizeIPArgument(szArgument, szTarget, sizeof(szTarget)))
	{
		Msg(eDLL_T::NONE, "Error: Invalid IP address format '%s'.\n", szArgument);
		return;
	}

	char szLine[IPBAN_COMMAND_MAX];
	snprintf(szLine, sizeof(szLine), "%s %s", args.Arg(0), bEntryNumber ? szArgument : szTarget);

	const BanListState_t before = BanList_GetIPState();
	SV_RunEngineIPCommand(hook, szLine);
	const bool bRemoved = g_pIPFilters->Count() < before.m_nCount;

	if (bRemoved && bEntryNumber)
		Msg(eDLL_T::NONE, "Removed IP ban entry in slot %d (%s).\n", nEntry, szTarget);
	else if (bRemoved)
		Msg(eDLL_T::NONE, "Removed IP ban for %s.\n", szTarget);
	else
		Msg(eDLL_T::NONE, "Error: IP address %s not found in the ban list.\n", szTarget);

	BanList_AutosaveIPs(before);
});

//-----------------------------------------------------------------------------
// Purpose: listip
//-----------------------------------------------------------------------------
DECLARE_HOOK(listip, "engine.dll + 0x148EC0 : C2 00 00 CC CC CC CC CC CC CC CC CC CC CC CC CC",
	[](auto&, const CCommand& args) -> void
{
	NOTE_UNUSED(args);
	BanList_PruneExpired();

	const int nCount = g_pIPFilters->Count();

	if (!nCount)
	{
		Msg(eDLL_T::NONE, "IP ban list is empty.\n");
		return;
	}

	Msg(eDLL_T::NONE, "IP Ban List: %d entr%s\n", nCount, nCount == 1 ? "y" : "ies");
	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);

	for (int i = 0; i < nCount; i++)
	{
		const IPFilter_t& filter = g_pIPFilters->Base()[i];
		char szAddress[INET_ADDRSTRLEN];

		BanList_FormatIPv4(filter.m_nCompare, szAddress, sizeof(szAddress));

		if (filter.m_flBanTime == 0.0f)
			Msg(eDLL_T::NONE, "%d %s : permanent\n", i + 1, szAddress);
		else
			Msg(eDLL_T::NONE, "%d %s : %.3f min remaining (%.3f total)\n", i + 1, szAddress,
				BanList_RemainingMinutes(filter.m_flBanEndTime), filter.m_flBanTime);
	}

	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);
});

//-----------------------------------------------------------------------------
// Purpose: writeip
//-----------------------------------------------------------------------------
DECLARE_HOOK(writeip, "engine.dll + 0x148ED0 : 48 89 6C 24 18 56 48 81 EC 60 01 00 00 41 B8 04 01 00 00",
	[](auto&, const CCommand& args) -> void
{
	NOTE_UNUSED(args);
	BanList_WriteIPFile(true);
});

//-----------------------------------------------------------------------------
// Purpose: removeallips
//-----------------------------------------------------------------------------
static void Filter_RemoveAllIPs_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	const BanListState_t before = BanList_GetIPState();

	if (BanList_RemoveAllIPs())
		Msg(eDLL_T::NONE, "Removed all %d IP ban entries.\n", before.m_nCount);
	else
		Msg(eDLL_T::NONE, "Error: IP ban list could not be cleared.\n");

	BanList_AutosaveIPs(before);
}

// Not an engine command; name, help and flags as the original's registration.
static ConCommand removeallips("removeallips", Filter_RemoveAllIPs_f, "Remove all IPs from the ban list.", FCVAR_NONE);

ON_DLL_LOAD("engine.dll", VSV_BanCommandsBindings, [](CModule&)
{
	g_pGameEventManager = g_EngineDll.Offset(0x29A8410).RCast<IGameEventManager2*>();
	LogVarAdr("g_GameEventManager", g_pGameEventManager);
});

static constexpr uint32 BAN_KEEP_COMPARE_NONE = 0xFFFFFFFF;
// What the engine's filter can compare an address with.
enum class BanAddressKind_t
{
	IPV4,      // IPv4-mapped IPv6 or ::1: normalized to IPv4.
	IPV6,      // Any other IPv6 address: no IPv4 entry applies.
	NATIVE,    // Not an IP address (null, loopback client): left to the engine.
};

//-----------------------------------------------------------------------------
// Purpose: the IPv4 form of an IPv4-mapped or loopback IPv6 address, with
//          the octets where the engine's filter reads them
//-----------------------------------------------------------------------------
static BanAddressKind_t BanList_NormalizeAddress(const netadr_t* const pAddress, netadr_t& normalized)
{
	normalized = *pAddress;

	if (normalized.GetType() != NA_IP)
		return BanAddressKind_t::NATIVE;

	const IN6_ADDR* const pIPv6 = reinterpret_cast<const IN6_ADDR*>(normalized.ip);
	uint8 ipv4[4];

	if (IN6_IS_ADDR_V4MAPPED(pIPv6))
	{
		memcpy(ipv4, &normalized.ip[12], sizeof(ipv4));
	}
	else if (IN6_IS_ADDR_LOOPBACK(pIPv6))
	{
		ipv4[0] = 127;
		ipv4[1] = 0;
		ipv4[2] = 0;
		ipv4[3] = 1;
	}
	else
	{
		return BanAddressKind_t::IPV6;
	}

	memset(normalized.ip, 0, sizeof(normalized.ip));
	memcpy(normalized.ip, ipv4, sizeof(ipv4));
	return BanAddressKind_t::IPV4;
}

//-----------------------------------------------------------------------------
// Purpose: the engine filter's result for an address no entry matches:
//          sv_filterban 1 lets it in, 0 disables the filter, any other
//          value refuses it
//-----------------------------------------------------------------------------
static bool Filter_NoMatchResult()
{
	static ConVar* const s_pFilterBan = g_pCVar->FindVar("sv_filterban");

	if (!s_pFilterBan)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "%s: the engine has no sv_filterban\n", __FUNCTION__);

	const int nMode = s_pFilterBan->GetInt();
	return nMode != 0 && nMode != 1;
}

//-----------------------------------------------------------------------------
// Purpose: the filter's verdict on the public IPv4 the master server attested
//          for a P2P peer (EOS / overlay fake address, or a LAN / Tailscale
//          address); false without an attestation, so nothing changes then
// Output : true when the attestation decides; 'bDiscard' is the verdict
//-----------------------------------------------------------------------------
static bool Filter_CheckAttested(const netadr_t& raw, const uint32 nKeepCompare, bool& bDiscard)
{
	uint32 nAttested = 0;
	if (raw.GetType() != NA_IP || !P2P_GetAttestedIPv4(raw.ip, nAttested))
		return false;

	netadr_t attested = {};
	attested.SetType(NA_IP);
	attested.SetIP(nAttested);
	attested.SetPort(raw.GetPort());

	// A fake transport address is no ban key: the attested address is the
	// peer's address.
	if (!IN6_IS_ADDR_V4MAPPED(reinterpret_cast<const IN6_ADDR*>(raw.ip)))
	{
		bDiscard = v_Filter_ShouldDiscard(&attested, nKeepCompare);
		return true;
	}

	// A LAN / Tailscale address keeps its own check; with sv_filterban 1 a
	// ban on the attested address refuses it as well.
	static ConVar* const s_pFilterBan = g_pCVar->FindVar("sv_filterban");
	if (s_pFilterBan && s_pFilterBan->GetInt() == 1 && v_Filter_ShouldDiscard(&attested, nKeepCompare))
	{
		bDiscard = true;
		return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: the connection filter, with addresses in the form it compares
//
// The engine stores remote addresses as IPv6 (IPv4 as IPv4-mapped) but its
// filter compares the first four address bytes with the IPv4 entries, so no
// IPv4 ban ever matched, and an IPv6 address could match an unrelated one.
// Both callers (incoming packets and the kick check of addip) pass a
// netadr_t.
//-----------------------------------------------------------------------------
// Shared with BanList_IsAddressBanned, which must run this normalization rather
// than call the native trampoline directly.
static bool Filter_ShouldDiscard(const netadr_t* const pAddress, const uint32 nKeepCompare)
{
	netadr_t normalized;
	bool bAttestedDiscard = false;
	if (Filter_CheckAttested(*pAddress, nKeepCompare, bAttestedDiscard))
		return bAttestedDiscard;

	switch (BanList_NormalizeAddress(pAddress, normalized))
	{
	case BanAddressKind_t::IPV4:
		return v_Filter_ShouldDiscard(&normalized, nKeepCompare);
	case BanAddressKind_t::IPV6:
		return Filter_NoMatchResult();
	case BanAddressKind_t::NATIVE:
		break;
	}

	return v_Filter_ShouldDiscard(pAddress, nKeepCompare);
}

bool BanList_IsAddressBanned(const netadr_t* const pAddress)
{
	return Filter_ShouldDiscard(pAddress, BAN_KEEP_COMPARE_NONE);
}


DECLARE_HOOK(VSV_BanList_v_Filter_ShouldDiscard, "engine.dll + 0x148260 : 40 55 56 48 83 EC 38 48 8B 05 ?? ?? ?? ?? 8B EA 8B 70 64 85 F6", &v_Filter_ShouldDiscard, static_cast<bool(*)(const netadr_t*, uint32)>(&Filter_ShouldDiscard));

