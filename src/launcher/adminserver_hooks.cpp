//=============================================================================//
//
// Purpose: Dedicated AdminServer.dll patches and hooks (ADMIN-02, ADMIN-07).
//
// All RVAs are verified against April 2017 TFO AdminServer.dll (1,560,392
// bytes, SHA-256 86C298BDE88A83DC0E0FD94761678A804376149E5E0299587906836A9479D56C).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/baseserver.h"
#include "engine/playlists.h"
#include "engine/sys_dll2.h"
#include "engine/net_ws.h"
#include "networksystem/p2p/p2p_invite.h"
#include "networksystem/p2p/p2p_server.h"
#include "tier0/icommandline.h"
#include "tier1/cvar.h"

namespace
{

using KV_GetNameFn = const char* (__fastcall*)(void* pKv);
using KV_GetStringFn = const char* (__fastcall*)(void* pKv, const char* pszKey, const char* pszDefault);
using KV_FindKeyFn = void* (__fastcall*)(void* pKv, const char* pszKeyName, bool bCreate);
using KV_SetStringValueFn = void* (__fastcall*)(void* pKv, const char* pszValue);
using ServerInfoResponseFn = void(__fastcall*)(void* pPanel, const char* pszValue, const char* pszResponse);

KV_GetNameFn s_pfnAdminKVGetName = nullptr;
KV_GetStringFn s_pfnAdminKVGetString = nullptr;
KV_FindKeyFn s_pfnAdminKVFindKey = nullptr;
KV_SetStringValueFn s_pfnAdminKVSetStringValue = nullptr;
ServerInfoResponseFn s_pfnServerInfoOnServerDataResponse = nullptr;

// CPlayerPanel (verified in AdminServer.dll 0xFF20): m_pPlayerListPanel at +728.
constexpr ptrdiff_t ADMINSERVER_PLAYERPANEL_LISTPANEL_OFFSET = 728;

// vgui::ListPanel selected-item vtable offsets in AdminServer.dll.
constexpr ptrdiff_t ADMINSERVER_LISTPANEL_GETSELECTEDITEMSCOUNT_OFF = 0x868;
constexpr ptrdiff_t ADMINSERVER_LISTPANEL_GETSELECTEDITEM_OFF = 0x870;

// CServerInfoPanel inherits IServerDataResponseTarget at +704 and holds
// m_pVarList (vgui::ListPanel*) at +720 (verified in AdminServer.dll 0x119B0
// and 0x7E80).
constexpr ptrdiff_t ADMINSERVER_INFOPANEL_RESPONSE_OFFSET = 704;
constexpr ptrdiff_t ADMINSERVER_INFOPANEL_LISTPANEL_OFFSET = 720;
constexpr ptrdiff_t ADMINSERVER_EDITABLEPANEL_SETCONTROLSTRING_OFF = 0x750;

bool AdminServer_IsPublicIPv4Address(const std::string& svAddress)
{
	const size_t nColon = svAddress.find(':');
	const std::string svIp = nColon == std::string::npos ? svAddress : svAddress.substr(0, nColon);
	const auto endpoint = p2p::Ipv4Endpoint::Parse(svIp + ":1");
	return endpoint && p2p::IsPublicIpv4(endpoint->ip);
}

// vgui::ListPanel vtable offsets in AdminServer.dll (vftable 0x111C10).
constexpr ptrdiff_t ADMINSERVER_LISTPANEL_GETITEMCOUNT_OFF = 1960;
constexpr ptrdiff_t ADMINSERVER_LISTPANEL_GETITEM_OFF = 1968;

void* AdminServer_FindConfigRow(const uintptr_t pPanel, const char* const pszVarName)
{
	if (!pPanel || !pszVarName || !*pszVarName || !s_pfnAdminKVGetName)
		return nullptr;

	void* const pListPanel = *reinterpret_cast<void**>(pPanel + ADMINSERVER_INFOPANEL_LISTPANEL_OFFSET);
	if (!pListPanel)
		return nullptr;

	const uintptr_t pVtable = *reinterpret_cast<const uintptr_t*>(pListPanel);
	if (!pVtable)
		return nullptr;

	using GetItemCountFn = int(__fastcall*)(void*);
	using GetItemFn = void* (__fastcall*)(void*, int);

	const auto pfnGetItemCount = *reinterpret_cast<const GetItemCountFn*>(pVtable + ADMINSERVER_LISTPANEL_GETITEMCOUNT_OFF);
	const auto pfnGetItem = *reinterpret_cast<const GetItemFn*>(pVtable + ADMINSERVER_LISTPANEL_GETITEM_OFF);
	if (!pfnGetItemCount || !pfnGetItem)
		return nullptr;

	const int nItemCount = pfnGetItemCount(pListPanel);
	if (nItemCount < 0 || nItemCount > 1024)
		return nullptr;

	for (int i = 0; i < nItemCount; ++i)
	{
		void* const pRow = pfnGetItem(pListPanel, i);
		if (!pRow)
			continue;

		const char* const pszRowName = s_pfnAdminKVGetName(pRow);
		if (pszRowName && _stricmp(pszRowName, pszVarName) == 0)
			return pRow;
	}

	return nullptr;
}

bool AdminServer_SetConfigRowString(const uintptr_t pPanel, const char* const pszVarName,
	const char* const pszPropName, const char* const pszValue)
{
	if (!s_pfnAdminKVFindKey || !s_pfnAdminKVSetStringValue)
		return false;

	void* const pRow = AdminServer_FindConfigRow(pPanel, pszVarName);
	if (!pRow)
		return false;

	void* const pProp = s_pfnAdminKVFindKey(pRow, pszPropName, true);
	if (!pProp)
		return false;

	s_pfnAdminKVSetStringValue(pProp, pszValue ? pszValue : "");
	return true;
}

void* AdminServer_GetSelectedPlayerRow(void* const pPlayerPanel)
{
	if (!pPlayerPanel)
		return nullptr;

	void* const pListPanel = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(pPlayerPanel) + ADMINSERVER_PLAYERPANEL_LISTPANEL_OFFSET);
	if (!pListPanel)
		return nullptr;

	const uintptr_t pVtable = *reinterpret_cast<const uintptr_t*>(pListPanel);
	if (!pVtable)
		return nullptr;

	using GetSelectedItemsCountFn = int(__fastcall*)(void*);
	using GetSelectedItemFn = int(__fastcall*)(void*, int);
	using GetItemFn = void* (__fastcall*)(void*, int);

	const auto pfnGetSelectedItemsCount = *reinterpret_cast<const GetSelectedItemsCountFn*>(pVtable + ADMINSERVER_LISTPANEL_GETSELECTEDITEMSCOUNT_OFF);
	const auto pfnGetSelectedItem = *reinterpret_cast<const GetSelectedItemFn*>(pVtable + ADMINSERVER_LISTPANEL_GETSELECTEDITEM_OFF);
	const auto pfnGetItem = *reinterpret_cast<const GetItemFn*>(pVtable + ADMINSERVER_LISTPANEL_GETITEM_OFF);
	if (!pfnGetSelectedItemsCount || !pfnGetSelectedItem || !pfnGetItem)
		return nullptr;

	if (pfnGetSelectedItemsCount(pListPanel) != 1)
		return nullptr;

	const int nRow = pfnGetSelectedItem(pListPanel, 0);
	if (nRow < 0)
		return nullptr;

	return pfnGetItem(pListPanel, nRow);
}

bool AdminServer_ExtractIPv4(const char* const pszAddress, char* const pszOut, const size_t nOutSize)
{
	if (!pszAddress || !*pszAddress || !pszOut || !nOutSize)
		return false;

	char szWork[128];
	snprintf(szWork, sizeof(szWork), "%s", pszAddress);
	char* pszIp = szWork;

	if (pszIp[0] == '[')
	{
		char* const pszClose = strchr(pszIp + 1, ']');
		if (!pszClose)
			return false;
		*pszClose = '\0';
		++pszIp;

		char* const pszLastColon = strrchr(pszIp, ':');
		if (pszLastColon)
			pszIp = pszLastColon + 1;
	}
	else
	{
		char* const pszColon = strchr(pszIp, ':');
		if (pszColon)
			*pszColon = '\0';
	}

	unsigned int nA = 0, nB = 0, nC = 0, nD = 0;
	char chExtra = '\0';
	if (sscanf(pszIp, "%u.%u.%u.%u%c", &nA, &nB, &nC, &nD, &chExtra) != 4)
		return false;

	if (nA > 255 || nB > 255 || nC > 255 || nD > 255)
		return false;

	snprintf(pszOut, nOutSize, "%u.%u.%u.%u", nA, nB, nC, nD);
	return true;
}

const char* AdminServer_GetCurrentMap()
{
	if (g_pServer && g_pServer->m_szMapname[0])
		return g_pServer->m_szMapname;
	return nullptr;
}

const char* AdminServer_GetCurrentPlaylist()
{
	if (g_pszCurrentPlaylist && *g_pszCurrentPlaylist)
		return g_pszCurrentPlaylist;

	for (const char* const pszName : { "playlist", "launchplaylist" })
	{
		if (g_pCVar)
		{
			const ConVar* const pVar = g_pCVar->FindVar(pszName);
			if (pVar && *pVar->GetString())
				return pVar->GetString();
		}
	}

	const char* const pszParm = CommandLine()->ParmValue("+launchplaylist", static_cast<const char*>(nullptr));
	return (pszParm && *pszParm) ? pszParm : nullptr;
}

} // namespace

ON_DLL_LOAD("AdminServer.dll", VAdminServerPatches, [](CModule& module)
{
	if (!IsDedicated())
		return;

	// KeyValues helpers for ADMIN-07 dropdown updates and ban target lookup.
	Module_CheckedRVA(module, 0x139D0, "40 53 48 83 EC 20 48 8B D9 48 85 C9 74 22 FF 15")
		.GetPtr(s_pfnAdminKVGetName);
	Module_CheckedRVA(module, 0x15120, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 81 EC 60 02 00 00 49")
		.GetPtr(s_pfnAdminKVGetString);
	Module_CheckedRVA(module, 0x14CC0, "44 88 44 24 18 55 56 57 48 81 EC 30 01 00 00 48")
		.GetPtr(s_pfnAdminKVFindKey);
	Module_CheckedRVA(module, 0x15560, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48")
		.GetPtr(s_pfnAdminKVSetStringValue);
	Module_CheckedRVA(module, 0x119B0, "48 8B C4 57 48 81 EC B0 00 00 00 48 C7 44 24 20 FE FF FF FF 48 89 58 10")
		.GetPtr(s_pfnServerInfoOnServerDataResponse);

	// CPlayerPanel::AddBanByID swapped the save command: IP bans ran writeid
	// and user-id bans ran writeip. Swap them back so an IP ban is persisted
	// with writeip.
	Module_CheckedRVA(module, 0x10464, "48 8D 2D 3D D3 0E 00")
		.Patch({ 0x48, 0x8D, 0x2D, 0x45, 0xD3, 0x0E, 0x00 });
	Module_CheckedRVA(module, 0x1047C, "48 8D 2D 2D D3 0E 00")
		.Patch({ 0x48, 0x8D, 0x2D, 0x25, 0xD3, 0x0E, 0x00 });

	// ADMIN-02: shorten CBanPanel ban-list refresh interval from 300.0f to 10.0f
	// (single xref at AdminServer.dll+0xAAF4: addss xmm1, cs:dword_18012C2AC).
	Module_CheckedRVA(module, 0x12C2AC, "00 00 96 43")
		.Patch({ 0x00, 0x00, 0x20, 0x41 });

	// ADMIN-02: hide the broken Configure (ServerConfigPanel) tab in
	// CManageServer ctor by NOPing its PropertySheet::AddPage call at 0x36BE.
	Module_CheckedRVA(module, 0x36BE, "FF 90 E0 07 00 00")
		.Patch({ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
});

// ADMIN-08: the player list's authid is the per-process platform_user_id,
// which is useless for bans. The ban dialog gets the player's IPv4 instead;
// the server reports the master-attested IPv4 for P2P peers in netAdr.
DECLARE_HOOK(AdminServer_CPlayerPanel_OnBanButtonPressed,
	"AdminServer.dll + 0xFF20 : 40 53 55 56 57 41 56 48 81 EC 90 00 00 00 48 C7 44 24 40 FE FF FF FF 48 8B E9 48 8B 89 D8 02 00",
	[](auto& hook, void* const pPlayerPanel) -> int64
{
	void* pRow = nullptr;
	void* pAuthIdProp = nullptr;
	std::string svOldAuthId;
	bool bChanged = false;

	if (s_pfnAdminKVGetString && s_pfnAdminKVFindKey && s_pfnAdminKVSetStringValue)
	{
		pRow = AdminServer_GetSelectedPlayerRow(pPlayerPanel);
		if (pRow)
		{
			const char* const pszNetAdr = s_pfnAdminKVGetString(pRow, "netAdr", "");
			char szIPv4[32];
			if (pszNetAdr && AdminServer_ExtractIPv4(pszNetAdr, szIPv4, sizeof(szIPv4)))
			{
				const char* const pszAuthId = s_pfnAdminKVGetString(pRow, "authid", "");
				if (!pszAuthId || _stricmp(pszAuthId, szIPv4) != 0)
				{
					svOldAuthId = pszAuthId ? pszAuthId : "";
					pAuthIdProp = s_pfnAdminKVFindKey(pRow, "authid", false);
					if (pAuthIdProp)
					{
						s_pfnAdminKVSetStringValue(pAuthIdProp, szIPv4);
						bChanged = true;
					}
				}
			}
		}
	}

	const int64 nResult = hook.Original(pPlayerPanel);

	if (bChanged && pAuthIdProp)
		s_pfnAdminKVSetStringValue(pAuthIdProp, svOldAuthId.c_str());

	return nResult;
}, [] { return IsDedicated(); });

// ADMIN-07: keep Main tab's 'map' and 'launchplaylist' dropdown stringlists
// and active values synchronized with engine maplist and playlist registry.
DECLARE_HOOK(AdminServer_CServerInfoPanel_OnServerDataResponse,
	"AdminServer.dll + 0x119B0 : 48 8B C4 57 48 81 EC B0 00 00 00 48 C7 44 24 20 FE FF FF FF 48 89 58 10",
	[](auto& hook, const uintptr_t thisTarget, const char* const pszName, const char* const pszValue) -> int64
{
	const int64 nResult = hook.Original(thisTarget, pszName, pszValue);

	if (!thisTarget || !pszName || !pszValue)
		return nResult;

	const uintptr_t pPanel = thisTarget - ADMINSERVER_INFOPANEL_RESPONSE_OFFSET;

	if (strcmp(pszName, "maplist") == 0 && *pszValue)
	{
		AdminServer_SetConfigRowString(pPanel, "map", "stringlist", pszValue);

		const char* const pszMap = AdminServer_GetCurrentMap();
		if (pszMap && *pszMap)
			AdminServer_SetConfigRowString(pPanel, "map", "value", pszMap);
	}

	if (strcmp(pszName, "map") == 0 && strlen(pszValue) > 3)
	{
		IDedicatedServerAPI* const pApi = DedicatedAPI_Get();
		if (pApi)
		{
			pApi->InitializePlaylists();
			int nCount = pApi->GetPlaylistVersion();
			for (int nAttempt = 0; nCount <= 0 && nAttempt < 64; ++nAttempt)
			{
				pApi->UpdatePlaylists();
				nCount = pApi->GetPlaylistVersion();
			}

			if (nCount > 0 && nCount <= 512)
			{
				std::string svCombined;
				for (int i = 0; i < nCount; ++i)
				{
					const char* const pszPlaylist = pApi->GetPlaylistByIndex(i);
					if (!pszPlaylist || !*pszPlaylist)
						continue;
					svCombined += pszPlaylist;
					svCombined += '\n';
				}

				if (!svCombined.empty())
					AdminServer_SetConfigRowString(pPanel, "launchplaylist", "stringlist", svCombined.c_str());
			}
		}

		const char* const pszPlaylist = AdminServer_GetCurrentPlaylist();
		if (pszPlaylist && *pszPlaylist)
			AdminServer_SetConfigRowString(pPanel, "launchplaylist", "value", pszPlaylist);
	}

	return nResult;
}, [] { return IsDedicated(); });

// ADMIN-09: push IP address changes into the Main tab without triggering the
// 60-second OnResetData refresh, which steals focus from the console.
DECLARE_HOOK(AdminServer_CServerInfoPanel_OnThink,
	"AdminServer.dll + 0x11230 : 48 8B C4 57 48 81 EC 90 00 00 00 80 B9 E0 02 00 00 00 48 8B F9 0F 29 70 E8",
	[](auto& hook, void* const pPanel) -> void
{
	hook.Original(pPanel);

	if (!pPanel || !s_pfnServerInfoOnServerDataResponse)
		return;

	std::string svAddress = p2p::ServerPublicAddress();
	if (svAddress.empty())
	{
		const std::string svLocal = NET_GetLocalIPv4String();
		const int nPort = NET_GetBoundServerPort();
		if (!svLocal.empty() && nPort > 0)
			svAddress = svLocal + ":" + std::to_string(nPort);
	}
	if (svAddress.empty())
		return;

	static std::string s_svLastAddress;
	if (svAddress == s_svLastAddress)
		return;
	s_svLastAddress = svAddress;

	const uintptr_t pResponseTarget = reinterpret_cast<uintptr_t>(pPanel) + ADMINSERVER_INFOPANEL_RESPONSE_OFFSET;
	s_pfnServerInfoOnServerDataResponse(reinterpret_cast<void*>(pResponseTarget), "ipaddress", svAddress.c_str());

	const uintptr_t pVtable = *reinterpret_cast<const uintptr_t*>(pPanel);
	if (!pVtable)
		return;
	using SetControlStringFn = void(__fastcall*)(void*, const char*, const char*);
	const auto pfnSetControlString = *reinterpret_cast<const SetControlStringFn*>(
		pVtable + ADMINSERVER_EDITABLEPANEL_SETCONTROLSTRING_OFF);
	if (pfnSetControlString)
		pfnSetControlString(pPanel, "ServerIPWarning", AdminServer_IsPublicIPv4Address(svAddress) ? "" : "(!)");
}, [] { return IsDedicated(); });
