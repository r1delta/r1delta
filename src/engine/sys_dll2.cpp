//=============================================================================//
//
// Purpose: Makes the launcher's engine API run the engine's dedicated server
//          API (CDedicatedServerAPI) instead of the client one (CEngineAPI).
//
// -----------------------------------------------------------------------------
// The launcher group connects, initializes and runs whatever object it finds
// as 'VENGINE_LAUNCHER_API_VERSION004'. On a dedicated server the methods of
// that object (CEngineAPI) are pointed at functions that call the matching
// CDedicatedServerAPI methods. See docs/re/dedicated_host.md, item E1.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/dedicated_nullobject.h"
#include "engine/sys_dll2.h"
#include "engine/host.h"
#include "launcher/launcher_dedicated.h"
#include "launcher/launcher_dedicated_gui.h"
#include "windows/console.h"
#include "vpc/interfaces.h"
#include "geforce/gpu_latency.h"
#include "tier0/icommandline.h"
static ILobbySystem** g_ppLobbySystem = nullptr;
static IVideoMode** g_ppVideoMode = nullptr;

// Interface factory return code for success.
constexpr int DEDICATED_IFACE_OK = 0;

// What CEngineAPI::Run (engine.dll+0x1C5D80) returns on a normal exit; the
// launcher restarts the engine on 4.
constexpr int ENGINE_RUN_QUIT = 3;

static CDedicatedLobbySystem s_NullLobbySystem;
static CDedicatedVideoMode s_NullVideoMode;

static IDedicatedServerAPI* s_pDedicatedServerAPI = nullptr;
static CreateInterfaceFn s_pfnLauncherFactory = nullptr;

static StartupInfo_t s_StartupInfo;
static bool s_bStartupInfoSet = false;

//-----------------------------------------------------------------------------
// Purpose: gets the engine's dedicated server API
//-----------------------------------------------------------------------------
IDedicatedServerAPI* DedicatedAPI_Get()
{
	return s_pDedicatedServerAPI;
}

//-----------------------------------------------------------------------------
// Purpose: the factory the dedicated server API connects with: the SDK's
//          frontend for its name, the launcher group for everything else
//-----------------------------------------------------------------------------
static void* DedicatedFactory(const char* pName, int* pReturnCode)
{
	if (strcmp(pName, VENGINE_DEDICATEDEXPORTS_API_VERSION) == 0)
	{
		if (pReturnCode)
			*pReturnCode = DEDICATED_IFACE_OK;

		return DedicatedExports_Get();
	}

	return s_pfnLauncherFactory(pName, pReturnCode);
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::Connect (slot 0) -> CDedicatedServerAPI::Connect
//-----------------------------------------------------------------------------
bool CEngineAPI::Connect(CEngineAPI*, const CreateInterfaceFn factory)
{
	s_pfnLauncherFactory = factory;
	s_pDedicatedServerAPI = static_cast<IDedicatedServerAPI*>(Sys_GetInterface(g_EngineDll, VENGINE_HLDS_API_VERSION));

	return s_pDedicatedServerAPI->Connect(&DedicatedFactory);
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::Disconnect (slot 1) -> CDedicatedServerAPI::Disconnect
//-----------------------------------------------------------------------------
void CEngineAPI::Disconnect(CEngineAPI*)
{
	s_pDedicatedServerAPI->Disconnect();
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::Init (slot 3): installs the stand-ins for the client
//          objects the server path calls unguarded, then
//          CDedicatedServerAPI::Init. The client Init (CVideoMode, window
//          and video configuration) does not run.
//-----------------------------------------------------------------------------
InitReturnVal_t CEngineAPI::Init(CEngineAPI*)
{
	*g_ppLobbySystem = &s_NullLobbySystem;
	*g_ppVideoMode = &s_NullVideoMode;

	return s_pDedicatedServerAPI->Init();
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::Shutdown (slot 4) -> CDedicatedServerAPI::Shutdown;
//          the client Shutdown would delete the stand-in video mode
//-----------------------------------------------------------------------------
void CEngineAPI::Shutdown(CEngineAPI*)
{
	s_pDedicatedServerAPI->Shutdown();
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::SetStartupInfo (slot 8): keeps the launcher's startup
//          info for ModInit, which mounts the game itself
// Output : true; the launcher's PreInit (launcher.dll+0xABFC) returns this
//          byte as its own result, as engine.dll+0x1C4DF0 ends 'mov al, 1'
//-----------------------------------------------------------------------------
bool CEngineAPI::SetStartupInfo(CEngineAPI*, const StartupInfo_t* pInfo)
{
	memcpy(&s_StartupInfo, pInfo, sizeof(s_StartupInfo));
	s_bStartupInfoSet = true;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: CEngineAPI::Run (slot 9): runs the dedicated server until it quits
//-----------------------------------------------------------------------------
int CEngineAPI::Run(CEngineAPI*)
{
	if (!s_bStartupInfoSet)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "The launcher ran the dedicated server without startup info\n");
	}

	const bool bGuiMode = Dedicated_IsGuiMode();
	if (bGuiMode)
	{
		if (!DedicatedGui_Start(s_pfnLauncherFactory, s_pDedicatedServerAPI))
			return ENGINE_RUN_QUIT;
	}

	ModInfo_t info;
	info.m_pInstance = s_StartupInfo.m_pInstance;
	info.m_pBaseDirectory = s_StartupInfo.m_szBaseDirectory;
	info.m_pInitialMod = s_StartupInfo.m_szInitialMod;
	info.m_pInitialGame = s_StartupInfo.m_szInitialGame;
	info.m_pParentAppSystemGroup = s_StartupInfo.m_pParentAppSystemGroup;
	info.m_bTextMode = !bGuiMode;

	// Returns after IDedicatedExports::RunServer returned.
	if (!s_pDedicatedServerAPI->ModInit(info))
	{
		if (bGuiMode)
			DedicatedGui_Stop();
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "The engine failed to start the dedicated server (ModInit)\n");
	}

	s_pDedicatedServerAPI->ModShutdown();

	if (bGuiMode)
		DedicatedGui_Stop();

	return ENGINE_RUN_QUIT;
}

// Original entrypoints are resolved exclusively by their direct hook bindings.
static bool(*s_pfnEngineAPIConnect)(CEngineAPI*, CreateInterfaceFn) = nullptr;
static void(*s_pfnEngineAPIDisconnect)(CEngineAPI*) = nullptr;
static InitReturnVal_t(*s_pfnEngineAPIInit)(CEngineAPI*) = nullptr;
static void(*s_pfnEngineAPIShutdown)(CEngineAPI*) = nullptr;
static bool(*s_pfnEngineAPISetStartupInfo)(CEngineAPI*, const StartupInfo_t*) = nullptr;
static int(*s_pfnEngineAPIRun)(CEngineAPI*) = nullptr;

ON_DLL_LOAD("engine.dll", VDedicatedAPIBindings, [](CModule&)
{
	g_ppLobbySystem = g_EngineDll.Offset(0x1ED9160).RCast<ILobbySystem**>();
	g_ppVideoMode = g_EngineDll.Offset(0x22FB430).RCast<IVideoMode**>();

	LogVarAdr("g_ppLobbySystem", g_ppLobbySystem);
	LogVarAdr("g_ppVideoMode", g_ppVideoMode);
});


DECLARE_HOOK(VDedicatedAPI_Connect, "engine.dll + 0x1C4C60 : 40 53 48 83 EC 20", &s_pfnEngineAPIConnect, &CEngineAPI::Connect, [] { return IsDedicated(); });

DECLARE_HOOK(VDedicatedAPI_Disconnect, "engine.dll + 0x1C4D60 : 48 83 EC 28 48 8B 0D 25 69 13 02", &s_pfnEngineAPIDisconnect, &CEngineAPI::Disconnect, [] { return IsDedicated(); });

DECLARE_HOOK(VDedicatedAPI_Init, "engine.dll + 0x1C50C0 : 40 53 48 83 EC 20", &s_pfnEngineAPIInit, &CEngineAPI::Init, [] { return IsDedicated(); });

DECLARE_HOOK(VDedicatedAPI_Shutdown, "engine.dll + 0x1C5140 : 48 83 EC 28 48 8B 0D 05 65 13 02", &s_pfnEngineAPIShutdown, &CEngineAPI::Shutdown, [] { return IsDedicated(); });

DECLARE_HOOK(VDedicatedAPI_SetStartupInfo, "engine.dll + 0x1C4DF0 : 48 89 5C 24 10", &s_pfnEngineAPISetStartupInfo, &CEngineAPI::SetStartupInfo, [] { return IsDedicated(); });

// Slot 9's +0x1C6020 tail jump reaches this unique Run implementation.
DECLARE_HOOK(VDedicatedAPI_Run, "engine.dll + 0x1C5D80 : 40 57 48 81 EC E0 00 00 00", &s_pfnEngineAPIRun, &CEngineAPI::Run, [] { return IsDedicated(); });

DECLARE_HOOK(EngineAPI_PumpMessages, "engine.dll + 0x1C5360 : 48 83 EC 68 45 33 C9 C7 44 24 20 01 00 00 00 45 33 C0 48 8D 4C 24 30",
	[](auto& hook, void* pUnused) -> int64
{
	GpuLatency_BeforeMessagePump();
	return hook.Original(pUnused);
}, [] { return !IsDedicated() && !CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM); });

DECLARE_HOOK(EngineAPI_PumpMessagesEditMode, "engine.dll + 0x1C5400 : 48 83 EC 68 80 3A 00 48 89 5C 24 70 48 8B DA",
	[](auto& hook, void* pFilter, bool* pbIdle, int* pnIdleCount) -> int64
{
	GpuLatency_BeforeMessagePump();
	return hook.Original(pFilter, pbIdle, pnIdleCount);
}, [] { return !IsDedicated() && !CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM); });
