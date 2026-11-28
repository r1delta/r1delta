//=============================================================================//
//
// Purpose: Hooks on the game's console variable system (CCvar in vstdlib.dll)
//          that register the SDK's commands and variables with it.
//
//=============================================================================//
#include "tier1/convar.h"
#include "tier1/cvar.h"

// Printed by 'sdk_version'.
static const char s_szSdkBuildString[] = "R1Delta SDK, built " __DATE__ " " __TIME__;

//-----------------------------------------------------------------------------
// Purpose: change callback of 'sdk_developer'
//-----------------------------------------------------------------------------
static void SdkDeveloper_Changed(IConVar* pIConVar, const char* /*pOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	g_bSdkDeveloper = static_cast<ConVar*>(pIConVar)->GetBool();
}

/*
=====================
SDK_Version_f

  Prints the build string
  of the SDK.
=====================
*/
static void SDK_Version_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::COMMON, "%s\n", s_szSdkBuildString);
}

static ConVar sdk_developer("sdk_developer", "0", FCVAR_NONE, "Print the SDK's developer messages (also enabled by the '-dev' launch parameter).", &SdkDeveloper_Changed);
static ConCommand sdk_version("sdk_version", SDK_Version_f, "Print the build string of the SDK.", FCVAR_NONE);

//-----------------------------------------------------------------------------
// Purpose: the launcher connects the cvar system before the engine and the
//          game modules register anything with it; the SDK's commands and
//          variables go in right behind vstdlib's own
//-----------------------------------------------------------------------------
DECLARE_HOOK(CVar_Connect, "vstdlib.dll + 0x3340 : 48 89 54 24 10 53 48 83 EC 20 48 8D 4C 24 38 48 8B DA",
	[](auto& hook, ICvar* thisptr, CreateInterfaceFn factory) -> bool
{
	const bool bResult = hook.Original(thisptr, factory);

	g_pCVar = thisptr;
	ConVar_Register();

	// The launch parameter was read before the variable existed.
	sdk_developer.SetValue(g_bSdkDeveloper ? 1 : 0);

	return bResult;
});

//-----------------------------------------------------------------------------
// Purpose: removes the SDK's commands before the cvar system shuts down
//-----------------------------------------------------------------------------
DECLARE_HOOK(CVar_Disconnect, "vstdlib.dll + 0x3390 : 48 83 EC 28 48 8B 0D ED CD 04 00 48 85 C9 74 26",
	[](auto& hook, ICvar* thisptr) -> void
{
	ConVar_Unregister();
	hook.Original(thisptr);
});

//-----------------------------------------------------------------------------
// Purpose: keep server_local.dll convars in the global scope
//
// TFO's engine scopes server DLL convars by module handle to disambiguate
// server_local.dll from the multiplayer server.dll (which never loads here).
// Leaving CCvar::m_hServerDLLScope null keeps server_local.dll convars visible
// during startup_dedi_retail.cfg / autoexec_delta.cfg (before map load) and
// lets client.dll link its shared FCVAR_REPLICATED convars to server_local.dll
// on listen servers.
//-----------------------------------------------------------------------------
DECLARE_HOOK(CVar_SetServerDLLScope, "vstdlib.dll + 0x2E80 : 48 89 91 58 01 00 00 C3",
	[](auto& /*hook*/, ICvar* /*thisptr*/, void* /*hServerDLL*/) -> void
{
});

//-----------------------------------------------------------------------------
// Purpose: every command of every module passes through here once
//-----------------------------------------------------------------------------
DECLARE_HOOK(CVar_RegisterConCommand, "vstdlib.dll + 0x3490 : 40 56 57 48 83 EC 28 48 8B 02 48 8B F1 48 8B CA",
	[](auto& hook, ICvar* thisptr, ConCommandBase* pCommandBase) -> void
{
	ConVar_AdjustShipped(pCommandBase);
	hook.Original(thisptr, pCommandBase);

	// Link duplicate non-replicated ConVars shared across server_local.dll and
	// client.dll (e.g. projectile_predictionErrorCorrectTime) when the engine's
	// AreConVarsLinkable declined to link them, matching original R1Delta.
	if (pCommandBase && !pCommandBase->IsCommand() && pCommandBase->GetName())
	{
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
		if (pConVar->m_pParent == pConVar)
		{
			ConVar* const pExisting = thisptr->FindVar(pConVar->GetName());
			if (pExisting && pExisting != pConVar)
				pConVar->m_pParent = pExisting->m_pParent ? pExisting->m_pParent : pExisting;
		}
	}

	ConVar_AdjustShippedRegistered(pCommandBase);
});

