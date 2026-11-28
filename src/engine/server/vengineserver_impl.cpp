//=============================================================================//
//
// Purpose: Sends runtime text given to IVEngineServer::ClientCommand as
//          literal text instead of a format.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "engine/server/vengineserver_impl.h"

static constexpr const char* SEC_CLIENTCMD_FORMAT = "clientcmd_format";

//-----------------------------------------------------------------------------
// Purpose: true when the string is a constant in a module's read-only data
//          (a format literal of the caller)
//-----------------------------------------------------------------------------
static bool SecClientCmd_IsConstantString(const char* const psz)
{
	MEMORY_BASIC_INFORMATION info{};

	if (!VirtualQuery(psz, &info, sizeof(info)))
		return false;

	return info.Type == MEM_IMAGE && (info.Protect & (PAGE_READONLY | PAGE_EXECUTE_READ)) != 0;
}

void CVEngineServer::ClientCommand(CVEngineServer* thisptr, edict_t* pEdict, const char* pszFormat, ...)
{
	if (!pszFormat)
		return;

	if (!SecClientCmd_IsConstantString(pszFormat) && !Sec_GuardDisabled(SEC_CLIENTCMD_FORMAT))
	{
		if (strchr(pszFormat, '%'))
			Sec_Refused(SEC_CLIENTCMD_FORMAT, "runtime text used as format: '%.64s'", pszFormat);

		IVEngineServer__ClientCommand(thisptr, pEdict, "%s", pszFormat);
		return;
	}

	char szText[CVEngineServer::CLIENTCOMMAND_BUFFER_SIZE];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szText, sizeof(szText), pszFormat, args);
	va_end(args);

	IVEngineServer__ClientCommand(thisptr, pEdict, "%s", szText);
}

///////////////////////////////////////////////////////////////////////////////

DECLARE_HOOK(VSecClientCmdFormat_IVEngineServer__ClientCommand, "engine.dll + 0x15D000 : 4C 89 44 24 18 4C 89 4C 24 20 53 56 57 48 81 EC 70 04 00 00", &IVEngineServer__ClientCommand, static_cast<void(*)(CVEngineServer*, edict_t*, const char*, ...)>(&CVEngineServer::ClientCommand));
ON_DLL_LOAD("engine.dll", HVEngineServerBindings, [](CModule&)
{
	g_ServerGlobalVariables = g_EngineDll.Offset(0x6D3EF0).RCast<CGlobalVars*>();

	LogVarAdr("g_ServerGlobalVariables", g_ServerGlobalVariables);
});
