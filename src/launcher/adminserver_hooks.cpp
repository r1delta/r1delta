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
#include "tier0/icommandline.h"
#include "tier1/cvar.h"

namespace
{

using KV_GetNameFn = const char* (__fastcall*)(void* pKv);
using KV_FindKeyFn = void* (__fastcall*)(void* pKv, const char* pszKeyName, bool bCreate);
using KV_SetStringValueFn = void* (__fastcall*)(void* pKv, const char* pszValue);

KV_GetNameFn s_pfnAdminKVGetName = nullptr;
KV_FindKeyFn s_pfnAdminKVFindKey = nullptr;
KV_SetStringValueFn s_pfnAdminKVSetStringValue = nullptr;

// CServerInfoPanel inherits IServerDataResponseTarget at +704 and holds
// m_pVarList (vgui::ListPanel*) at +720 (verified in AdminServer.dll 0x119B0
// and 0x7E80).
constexpr ptrdiff_t ADMINSERVER_INFOPANEL_RESPONSE_OFFSET = 704;
constexpr ptrdiff_t ADMINSERVER_INFOPANEL_LISTPANEL_OFFSET = 720;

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

	// KeyValues helpers for ADMIN-07 dropdown updates.
	Module_CheckedRVA(module, 0x139D0, "40 53 48 83 EC 20 48 8B D9 48 85 C9 74 22 FF 15")
		.GetPtr(s_pfnAdminKVGetName);
	Module_CheckedRVA(module, 0x14CC0, "44 88 44 24 18 55 56 57 48 81 EC 30 01 00 00 48")
		.GetPtr(s_pfnAdminKVFindKey);
	Module_CheckedRVA(module, 0x15560, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48")
		.GetPtr(s_pfnAdminKVSetStringValue);

	// ADMIN-02: shorten CBanPanel ban-list refresh interval from 300.0f to 10.0f
	// (single xref at AdminServer.dll+0xAAF4: addss xmm1, cs:dword_18012C2AC).
	Module_CheckedRVA(module, 0x12C2AC, "00 00 96 43")
		.Patch({ 0x00, 0x00, 0x20, 0x41 });

	// ADMIN-02: hide the broken Configure (ServerConfigPanel) tab in
	// CManageServer ctor by NOPing its PropertySheet::AddPage call at 0x36BE.
	Module_CheckedRVA(module, 0x36BE, "FF 90 E0 07 00 00")
		.Patch({ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
});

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
