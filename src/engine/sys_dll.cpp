//=============================================================================//
//
// Purpose: Game DLL selection.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/crashhandler.h"
#include "engine/crash_notify.h"

static CMemory g_pServerDllSelectByGameMode;

ON_DLL_LOAD("engine.dll", VSys_DllBindings, [](CModule&)
{
	g_pServerDllSelectByGameMode = Module_CheckedRVA(g_EngineDll, 0x1C2CAE, "75 6F 48 8B 05 ?? ?? ?? ?? 48 89 05");

	LogVarAdr("g_pServerDllSelectByGameMode", g_pServerDllSelectByGameMode);
});

ON_DLL_LOAD_RELIESON("engine.dll", VSys_DllPatches, VSys_DllBindings, [](CModule&)
{
	{
		// Before a new game the engine picks the server game DLL by game
		// mode: modes whose name contains "tutorial", "battle_practice" or
		// "devtest" run on server_local.dll, every other mode on the
		// multiplayer server.dll, which is not among the game's modules. With
		// that pointer null the new game is dropped and the client is left
		// disconnected. The 'jnz' of the last name test becomes a 'jmp', so
		// every game mode runs on server_local.dll.
		g_pServerDllSelectByGameMode.Patch({ 0xEB }); // jnz short -> jmp short
	}
});
//-----------------------------------------------------------------------------
// One server game DLL interface set (LocalServer or active).
//-----------------------------------------------------------------------------
struct ServerGameDLLSet_t
{
	void** m_ppGameDLL;
	void** m_ppGameEnts;
	void** m_ppGameClients;
	void** m_ppGameTags;
	bool* m_pbFlag;
	int* m_pnGameClientsVersion;
	void** m_ppFactory;
};

static ServerGameDLLSet_t g_LocalServerGameDLLSet;
static ServerGameDLLSet_t g_ActiveServerGameDLLSet;

// Descriptor of the active server DLL, and the LocalServer one.
static void** g_ppActiveServerDLLDescriptor = nullptr;
static void* g_pLocalServerDLLDescriptor = nullptr;

ON_DLL_LOAD("engine.dll", VSysDedicatedBindings, [](CModule&)
{
	g_LocalServerGameDLLSet.m_ppGameDLL = g_EngineDll.Offset(0x22FB340).RCast<void**>();
	g_LocalServerGameDLLSet.m_ppGameEnts = g_EngineDll.Offset(0x22FB0E8).RCast<void**>();
	g_LocalServerGameDLLSet.m_ppGameClients = g_EngineDll.Offset(0x22FB218).RCast<void**>();
	g_LocalServerGameDLLSet.m_ppGameTags = g_EngineDll.Offset(0x22FB0F8).RCast<void**>();
	g_LocalServerGameDLLSet.m_pbFlag = g_EngineDll.Offset(0x22FAE89).RCast<bool*>();
	g_LocalServerGameDLLSet.m_pnGameClientsVersion = g_EngineDll.Offset(0x22FAE8C).RCast<int*>();
	g_LocalServerGameDLLSet.m_ppFactory = g_EngineDll.Offset(0x22FB200).RCast<void**>();

	g_ActiveServerGameDLLSet.m_ppGameDLL = g_EngineDll.Offset(0x22FB0F0).RCast<void**>();
	g_ActiveServerGameDLLSet.m_ppGameEnts = g_EngineDll.Offset(0x22FB350).RCast<void**>();
	g_ActiveServerGameDLLSet.m_ppGameClients = g_EngineDll.Offset(0x22FB238).RCast<void**>();
	g_ActiveServerGameDLLSet.m_ppGameTags = g_EngineDll.Offset(0x22FB368).RCast<void**>();
	g_ActiveServerGameDLLSet.m_pbFlag = g_EngineDll.Offset(0x22FB0DD).RCast<bool*>();
	g_ActiveServerGameDLLSet.m_pnGameClientsVersion = g_EngineDll.Offset(0x22FAEA0).RCast<int*>();
	g_ActiveServerGameDLLSet.m_ppFactory = g_EngineDll.Offset(0x22FB358).RCast<void**>();

	g_ppActiveServerDLLDescriptor = g_EngineDll.Offset(0x22EF500).RCast<void**>();
	g_pLocalServerDLLDescriptor = g_EngineDll.Offset(0x6BF0E8).RCast<void*>();
});

// Makes the LocalServer interface set active before Host_Init uses the server DLL.
DECLARE_HOOK(LoadThisDll_LocalServer, "engine.dll + 0x1C23D0 : 48 89 4C 24 08 48 83 EC 38 48 C7 44 24 20 00 00",
	[](auto& hook, const char* pszDllName) -> bool
	{
		if (!hook.Original(pszDllName))
			return false;

		*g_ActiveServerGameDLLSet.m_ppGameDLL = *g_LocalServerGameDLLSet.m_ppGameDLL;
		*g_ActiveServerGameDLLSet.m_ppGameEnts = *g_LocalServerGameDLLSet.m_ppGameEnts;
		*g_ActiveServerGameDLLSet.m_ppGameClients = *g_LocalServerGameDLLSet.m_ppGameClients;
		*g_ActiveServerGameDLLSet.m_ppGameTags = *g_LocalServerGameDLLSet.m_ppGameTags;
		*g_ActiveServerGameDLLSet.m_pbFlag = *g_LocalServerGameDLLSet.m_pbFlag;
		*g_ActiveServerGameDLLSet.m_pnGameClientsVersion = *g_LocalServerGameDLLSet.m_pnGameClientsVersion;
		*g_ActiveServerGameDLLSet.m_ppFactory = *g_LocalServerGameDLLSet.m_ppFactory;
		*g_ppActiveServerDLLDescriptor = g_pLocalServerDLLDescriptor;

		return true;
	}, [] { return IsDedicated(); });

// Capture the fatal text before the native engine opens its message box.
DECLARE_HOOK(Sys_ErrorV, "engine.dll + 0x1C17E0 : 48 89 5C 24 08 57 48 81 EC 30 04 00 00 49 8B D8 48 8B FA",
	[](auto& hook, void* pUnused, const char* pszFormat, va_list args) -> int
{
	char szMessage[ENGINE_ERROR_MESSAGE_CHARS];
	va_list argsCopy;
	va_copy(argsCopy, args);
	vsnprintf(szMessage, sizeof(szMessage), pszFormat, argsCopy);
	va_end(argsCopy);

	// Engine thread is still healthy here: send the close/crash notice before
	// the native error box and termination path run.
	CrashNotify_OnEngineError(szMessage, IsDedicated());

	CrashHandler_ReportEngineError(szMessage);
	return hook.Original(pUnused, pszFormat, args);
});
