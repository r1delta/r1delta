//=============================================================================//
//
// Purpose: Native server plugin loading policy and message dispatch.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "engine/sv_plugin.h"

static constexpr const char* SEC_PLUGIN_LOAD = "plugin_load";

bool CServerPlugin::LoadPlugin(const char* pszFileName)
{
	if (Sec_GuardDisabled(SEC_PLUGIN_LOAD))
		return CServerPlugin__LoadPlugin(this, pszFileName);

	Sec_Refused(SEC_PLUGIN_LOAD, "plugin '%.128s'", pszFileName ? pszFileName : "");
	return false;
}

void CServerPlugin::CreateMessage(void* const pHelpers, edict_t* const pEntity,
	const int type, KeyValues* const pData, void* const pPlugin)
{
	CServerPlugin__CreateMessage(pHelpers, pEntity, type, pData, pPlugin);
}

///////////////////////////////////////////////////////////////////////////////

DECLARE_HOOK(VSecPlugin_CServerPlugin__LoadPlugin, "engine.dll + 0x156400 : 48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F1 48 8B DA", &CServerPlugin__LoadPlugin, &CServerPlugin::LoadPlugin);
ON_DLL_LOAD("engine.dll", VServerMenus, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x156F90, "48 85 D2 0F 84 1A 01 00 00 48 8B C4 41 56 48 83 EC 70").GetPtr(CServerPlugin__CreateMessage);
	LogFunAdr("CServerPlugin::CreateMessage", CServerPlugin__CreateMessage);
});
