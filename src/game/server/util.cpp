//=============================================================================//
// Purpose: Server utility integration and entity spawning.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/server/util_server.h"
#include "game/server/player.h"
#include "game/server/server_commands.h"

static void(*v_UTIL_LogPrintf)(const char* pszFormat, ...);
static void(*v_UTIL_ClientPrintAll)(int nDest, const char* pszMessage);
static IEntityFactoryDictionary*(*v_EntityFactoryDictionary)(void);
static CBaseEntity*(*v_UTIL_GetListenServerHost)(void);
static void*(*v_UTIL_GetCommandClient)(void);
static void(*v_UTIL_TraceLine)(const Vector&, const Vector&, uint, const CBaseEntity*, int, int, trace_t*);

void UTIL_TraceLine(const Vector& start, const Vector& end, uint mask,
	const CBaseEntity* ignore, int collisionGroup, int traceKind, trace_t* result)
{
	v_UTIL_TraceLine(start, end, mask, ignore, collisionGroup, traceKind, result);
}

IEntityFactoryDictionary* EntityFactoryDictionary()
{
	return v_EntityFactoryDictionary();
}

CBasePlayer* UTIL_GetListenServerHost()
{
	return static_cast<CBasePlayer*>(v_UTIL_GetListenServerHost());
}

CBasePlayer* UTIL_GetCommandClient()
{
	return static_cast<CBasePlayer*>(v_UTIL_GetCommandClient());
}

constexpr size_t LOG_LINE_MAX = 1024;

//-----------------------------------------------------------------------------
// Purpose: server log lines also go to the dedicated server console and to
//          every client's console
//-----------------------------------------------------------------------------
static void UTIL_LogPrintf_Hook(const char* pszFormat, ...)
{
	char szLine[LOG_LINE_MAX];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szLine, sizeof(szLine), pszFormat, args);
	va_end(args);

	v_UTIL_LogPrintf("%s", szLine);

	if (IsDedicated())
		Msg(eDLL_T::SERVER, "%s", szLine);

	v_UTIL_ClientPrintAll(HUD_PRINTCONSOLE, szLine);
}

DECLARE_HOOK(DispatchSpawn, "server_local.dll + 0x25E340 : 48 89 5C 24 10 48 89 6C 24 18 57 48 83 EC 20 0F B6 EA",
	[](auto& hook, CBaseEntity* pEntity, bool bRunVScripts) -> void
{
	EntCreate_ApplyKeyValues(pEntity, hook.ReturnAddress());
	hook.Original(pEntity, bRunVScripts);
});

ON_DLL_LOAD("server_local.dll", VServerUtilityBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x25D5B0, "48 8B C4 57 48 81 EC 80 00 00 00 48 C7 40 B8 FE FF FF FF").GetPtr(v_UTIL_ClientPrintAll);
	Module_CheckedRVA(g_ServerDll, 0x2639B0, "48 8B C4 48 89 58 08 57 48 81 EC A0 00 00 00 F3 0F 10 42 08 48 8B FA F3").GetPtr(v_UTIL_TraceLine);
	LogFunAdr("UTIL_ClientPrintAll", v_UTIL_ClientPrintAll);
});

DECLARE_HOOK(VServerLogPrintf, "server_local.dll + 0x25E290 : 48 8B C4 48 89 48 08 48 89 50 10 4C 89 40 18 4C 89 48 20 53", &v_UTIL_LogPrintf, UTIL_LogPrintf_Hook);
ON_DLL_LOAD("server_local.dll", VUtil_Server, [](CModule&)
{
	g_ppServerEngine = g_ServerDll.Offset(0xC31018).RCast<IVEngineServer**>();
	LogVarAdr("g_ppServerEngine", g_ppServerEngine);
});
///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VParty, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x25BD30, "48 83 EC 28 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 20 84 C0 74 07 33 C0 48").GetPtr(v_UTIL_GetListenServerHost);
	LogFunAdr("UTIL_GetListenServerHost", v_UTIL_GetListenServerHost);
});

ON_DLL_LOAD("server_local.dll", VServerCommandUtilityBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x25A6C0, "48 83 EC 28 65 48 8B 04 25 58 00 00 00 8B 0D").GetPtr(v_EntityFactoryDictionary);
	Module_CheckedRVA(g_ServerDll, 0x1438F0, "48 83 EC 28 8B 05 ?? ?? ?? ?? FF C0 85 C0 7E 38 48 8B 0D").GetPtr(v_UTIL_GetCommandClient);
	LogFunAdr("EntityFactoryDictionary", v_EntityFactoryDictionary);
	LogFunAdr("UTIL_GetCommandClient", v_UTIL_GetCommandClient);
});
// CBaseEntity fields NetworkStateChanged() uses (CPlayer::Script_XPChanged,
// server_local.dll 0x50E740, inlines it).
constexpr ptrdiff_t ENTITY_EDICT_OFFSET = 0x40;           // edict_t*
constexpr ptrdiff_t ENTITY_NOT_NETWORKED_OFFSET = 0x70;   // bool, the entity has no edict of its own
constexpr ptrdiff_t ENTITY_PENDING_CHANGES_OFFSET = 0x78; // byte, bit 0: state changed while not networked

// Per worker thread change flags follow the edict's state flags.
constexpr ptrdiff_t EDICT_THREAD_CHANGE_FLAGS_OFFSET = 0x4;

//-----------------------------------------------------------------------------
// Purpose: returns the zero based player slot of a player entity
//-----------------------------------------------------------------------------
int UTIL_GetPlayerSlot(const CBaseEntity* const pPlayer)
{
	if (!pPlayer || !g_ServerGlobalVariables)
		return -1;

	const int nMaxClients = g_ServerGlobalVariables->maxClients;

	for (int i = 1; i <= nMaxClients; i++)
	{
		if (UTIL_GetEntityByIndex(i) == pPlayer)
			return i - 1;
	}

	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: marks a networked entity's state changed
//-----------------------------------------------------------------------------
void UTIL_NetworkStateChanged(CBaseEntity* const pEntity)
{
	static int(*const s_pfnGetThreadType)(void) =
		g_VstdlibDll.GetExportedSymbol("WT_GetThreadType").RCast<int(*)(void)>();

	if (!s_pfnGetThreadType)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "vstdlib.dll does not export WT_GetThreadType\n");

	uint8* const pBytes = reinterpret_cast<uint8*>(pEntity);

	if (pBytes[ENTITY_NOT_NETWORKED_OFFSET])
	{
		pBytes[ENTITY_PENDING_CHANGES_OFFSET] |= 1;
		return;
	}

	uint8* const pEdict = *reinterpret_cast<uint8**>(pBytes + ENTITY_EDICT_OFFSET);

	if (!pEdict)
		return;

	int* const pThreadFlags = reinterpret_cast<int*>(pEdict + EDICT_THREAD_CHANGE_FLAGS_OFFSET);
	const int nThreadType = s_pfnGetThreadType();
	pThreadFlags[nThreadType] |= FL_EDICT_CHANGED;
}
