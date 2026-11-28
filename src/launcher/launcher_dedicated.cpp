//=============================================================================//
//
// Purpose: The launcher's app-system group on a dedicated server: the stock
//          module list without the video, VGUI and surface modules, and the
//          material system in its "no shader API" mode.
//
// -----------------------------------------------------------------------------
// See docs/re/dedicated_host.md, item L1, and docs/re/dedicated_impl.md.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "vpc/interfaces.h"
#include "launcher/launcher_dedicated.h"
#include "launcher/launcher_dedicated_gui.h"
#include "appframework/IAppSystemGroup.h"
#include "engine/sys_dll2.h"
#include "engine/host.h"
#include "windows/console.h"
#include "materialsystem/imaterialsystem.h"
#include "filesystem.h"

#include <timeapi.h>
#pragma comment(lib, "winmm.lib")

#include <objbase.h>
#pragma comment(lib, "ole32.lib")

// VMaterialSystem083 method that selects the material system's mode, and the
// mode without a shader API (no D3D11 device; CPU objects only).
constexpr MaterialSystemRenderApi MATERIALSYSTEM_MODE_NO_SHADER_API = static_cast<MaterialSystemRenderApi>(2);

// CSourceAppSystemGroup flag set from '-edit' (loads Hammer).
constexpr ptrdiff_t SOURCEAPPSYSTEMGROUP_EDIT_MODE_OFFSET = 440;

//-----------------------------------------------------------------------------
// Modules and interfaces of the stock Create (launcher.dll+0xA590) in its
// order, without 'valve_avi.dll' (VAvi001, VBik001: needs AVIFIL32.dll and
// bink2w64.dll), 'vguimatsurface.dll' (VGUI_Surface031: its Init needs the
// client's font control file) and 'vgui2.dll' (VGUI_ivgui008: its Connect
// needs the surface). On the client the VGUI modules bring 'localize.dll' in
// as a dependency; the engine calls Localize_001 without a null check (the
// playlist loader engine.dll+0x1A1820, run from CEngine::Frame), so it is
// added on its own before the engine.
//-----------------------------------------------------------------------------
struct LauncherAppSystem_t
{
	const char* m_pszModuleName;
	const char* m_pszInterfaceName;
};

static const LauncherAppSystem_t s_DedicatedAppSystems[] =
{
	{ "engine.dll",           "VCvarQuery001" },
	{ "filesystem_stdio.dll", "QueuedLoaderVersion001" },
	{ "inputsystem.dll",      "InputSystemVersion001" },
	{ "vphysics.dll",         "VPhysics031" },
	{ "materialsystem.dll",   "VMaterialSystem083" },
	{ "datacache.dll",        "VDataCache003" },
	{ "datacache.dll",        "MDLCache004" },
	{ "datacache.dll",        "VStudioDataCache005" },
	{ "studiorender.dll",     "VStudioRender026" },
	{ "localize.dll",         "Localize_001" },
	{ "engine.dll",           VENGINE_LAUNCHER_API_VERSION },
};

//-----------------------------------------------------------------------------
// Parameters a dedicated server gets unless already given. Read later than
// the group's Create: '-noshaderapi' by the material system's shader system,
// '-nosound' by S_Init (no audio device), '-maxplayers' by SV_InitMaxClients
// (the server DLL's default of 1 makes NET_GetPacket ignore UDP and rejects
// every connect as full).
//-----------------------------------------------------------------------------
struct LauncherDedicatedParm_t
{
	const char* m_pszParm;
	const char* m_pszValue; // Null for a switch.
};

static const LauncherDedicatedParm_t s_DedicatedParms[] =
{
	{ "-noshaderapi", nullptr },
	{ "-nosound",     nullptr },
	{ "-maxplayers",  "16" },
};

//-----------------------------------------------------------------------------
// Purpose: adds the dedicated server's parameters to the game's command line
//-----------------------------------------------------------------------------
static void LauncherDedicated_AddCommandLineParms()
{
	ICommandLine* const pCommandLine = CommandLine();

	for (const LauncherDedicatedParm_t& parm : s_DedicatedParms)
	{
		if (!pCommandLine->CheckParm(parm.m_pszParm))
			pCommandLine->AppendParm(parm.m_pszParm, parm.m_pszValue);
	}
}

//-----------------------------------------------------------------------------
// Purpose: loads one module into the group and adds one of its interfaces
//-----------------------------------------------------------------------------
static void LauncherDedicated_AddSystem(CAppSystemGroup* const thisptr, const char* const pszModuleName, const char* const pszInterfaceName)
{
	const int nModuleIndex = thisptr->LoadModule(pszModuleName);

	if (!thisptr->AddSystem(nModuleIndex, pszInterfaceName))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to add the app system '%s' of '%s' to the dedicated server\n",
			pszInterfaceName, pszModuleName);
	}
}

//-----------------------------------------------------------------------------
// Purpose: finds a system the group must have
//-----------------------------------------------------------------------------
static void* LauncherDedicated_FindSystem(CAppSystemGroup* const thisptr, const char* const pszInterfaceName)
{
	void* const pSystem = thisptr->FindSystem(pszInterfaceName);

	if (!pSystem)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The dedicated server's app-system group has no '%s'\n", pszInterfaceName);
	}

	return pSystem;
}

ON_DLL_LOAD("launcher.dll", LauncherDedicatedBindings, [](CModule&)
{
	g_pLauncherFileSystemNullCallback = Module_CheckedRVA(g_LauncherDll, 0xA580, "C2 00 00");
	// Stored by the stock Create at launcher.dll+0xA80B ('48 89 05 16 9A 0E 00').
	g_ppLauncherEngineAPI = g_LauncherDll.Offset(0xF4228).RCast<IEngineAPI**>();
	LogVarAdr("g_pLauncherFileSystemNullCallback", g_pLauncherFileSystemNullCallback);
	LogVarAdr("g_ppLauncherEngineAPI", g_ppLauncherEngineAPI);
});

// Dedicated Create keeps the stock sequence, reduced module list and no-shader mode.
// The closing Nexon stage log (E_NMLOG_CREATE_SOURCE_APPSYSTEM) is omitted.
DECLARE_HOOK(CSourceAppSystemGroup__Create, "launcher.dll + 0xA590 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55",
	[](auto&, CAppSystemGroup* const thisptr) -> bool
{
	LauncherDedicated_AddCommandLineParms();

	IFileSystem* const pFileSystem = static_cast<IFileSystem*>(LauncherDedicated_FindSystem(thisptr, FILESYSTEM_INTERFACE_VERSION));
	pFileSystem->InstallDirtyDiskReportFunc(g_pLauncherFileSystemNullCallback.RCast<FSDirtyDiskReportFunc_t>());

	// Balanced by CoUninitialize in the group's Destroy (launcher.dll+0xACC0).
	const HRESULT hr = CoInitialize(NULL);

	if (FAILED(hr))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "CoInitialize failed: %08lx\n", static_cast<unsigned long>(hr));
	}

	// '-edit' (Hammer) is not supported on a dedicated server.
	*reinterpret_cast<bool*>(reinterpret_cast<uintp>(thisptr) + SOURCEAPPSYSTEMGROUP_EDIT_MODE_OFFSET) = false;

	for (const LauncherAppSystem_t& system : s_DedicatedAppSystems)
		LauncherDedicated_AddSystem(thisptr, system.m_pszModuleName, system.m_pszInterfaceName);

	// In GUI mode (no -console / background flag), load vgui2.dll so
	// AdminServer.dll can render its native Win32 GDI Manage Server window
	// via CWin32Surface without loading vguimatsurface.dll or D3D11.
	if (Dedicated_IsGuiMode())
		LauncherDedicated_AddSystem(thisptr, "vgui2.dll", "VGUI_ivgui008");

	thisptr->AddScriptManager();
	LauncherDedicated_AddSystem(thisptr, "vstdlib.dll", "VProcessUtils002");

	if (CommandLine()->FindParm("-dev"))
		LauncherDedicated_AddSystem(thisptr, "datacache.dll", "VResourceAccessControl001");

	IMaterialSystem* const pMaterialSystem = static_cast<IMaterialSystem*>(LauncherDedicated_FindSystem(thisptr, "VMaterialSystem083"));
	*g_ppLauncherEngineAPI = static_cast<IEngineAPI*>(LauncherDedicated_FindSystem(thisptr, VENGINE_LAUNCHER_API_VERSION));

	pMaterialSystem->InitRenderAPI(MATERIALSYSTEM_MODE_NO_SHADER_API);

	return true;
}, [] { return IsDedicated(); });

// Timer resolution the server loop asks Windows for while it runs.
constexpr UINT DEDICATED_TIMER_RESOLUTION_MS = 1;

// Waitable timer due times are in 100 ns units; negative means relative.
constexpr double DEDICATED_TIMER_UNITS_PER_SECOND = 10000000.0;

//-----------------------------------------------------------------------------
// Purpose: the game's real time clock, exported by its tier0 module
//-----------------------------------------------------------------------------
static double Dedicated_PlatFloatTime()
{
	static double(*const s_pfnPlatFloatTime)() = g_Tier0Dll.GetExportedSymbol("Plat_FloatTime").RCast<double(*)()>();

	if (!s_pfnPlatFloatTime)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "tier0 does not export Plat_FloatTime\n");

	return s_pfnPlatFloatTime();
}

class CDedicatedExports final : public IDedicatedExports
{
public:
	virtual bool Connect(CreateInterfaceFn /*factory*/) { return true; }
	virtual void Disconnect() { }
	virtual void* QueryInterface(const char* pInterfaceName)
	{
		return strcmp(pInterfaceName, VENGINE_DEDICATEDEXPORTS_API_VERSION) == 0 ? this : nullptr;
	}
	virtual InitReturnVal_t Init() { return INIT_OK; }
	virtual void Shutdown() { }
	virtual const AppSystemInfo_t* GetDependencies() { return nullptr; }
	virtual AppSystemTier_t GetTier() const override { return APP_SYSTEM_TIER_OTHER; }
	virtual void Reconnect(CreateInterfaceFn /*factory*/, const char* /*pInterfaceName*/) { }

	virtual void Sys_Printf(const char* pszText);
	virtual void RunServer();
	virtual bool IsGuiDedicatedServer() { return Dedicated_IsGuiMode(); }

private:
	static void WaitUntil(const HANDLE hTimer, const double flSeconds, const bool bPumpGui);
};

static CDedicatedExports s_DedicatedExports;

//-----------------------------------------------------------------------------
// Purpose: gets the SDK's dedicated server frontend
//-----------------------------------------------------------------------------
IDedicatedExports* DedicatedExports_Get()
{
	return &s_DedicatedExports;
}

//-----------------------------------------------------------------------------
// Purpose: the engine's log listener (engine.dll+0x1C1C90) calls this with
//          the text of every message of the game's logging system. In console
//          mode the SDK's own listener already writes each message to stdout
//          and gamesdk.log (core/logger.cpp); in GUI mode forward it to the
//          AdminServer Console tab.
//-----------------------------------------------------------------------------
void CDedicatedExports::Sys_Printf(const char* pszText)
{
	if (Dedicated_IsGuiMode())
		DedicatedGui_AddConsoleText(pszText);
}

//-----------------------------------------------------------------------------
// Purpose: pumps pending Win32 messages for the VGUI AdminServer windows
// Output : true if WM_QUIT was received
//-----------------------------------------------------------------------------
static bool Dedicated_PumpWin32Messages()
{
	MSG msg;
	for (int nPumped = 0; nPumped < 128 && PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE); ++nPumped)
	{
		if (msg.message == WM_QUIT)
			return true;

		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: sleeps until 'flSeconds' from now; in GUI mode wakes immediately
//          for window input so the AdminServer UI stays responsive
//-----------------------------------------------------------------------------
void CDedicatedExports::WaitUntil(const HANDLE hTimer, const double flSeconds, const bool bPumpGui)
{
	LARGE_INTEGER dueTime;
	dueTime.QuadPart = -static_cast<LONGLONG>(flSeconds * DEDICATED_TIMER_UNITS_PER_SECOND);

	if (!SetWaitableTimer(hTimer, &dueTime, 0, NULL, NULL, FALSE))
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "SetWaitableTimer failed: error code = %lu\n", GetLastError());
	}

	if (!bPumpGui)
	{
		WaitForSingleObject(hTimer, INFINITE);
		return;
	}

	const double flDeadline = Dedicated_PlatFloatTime() + flSeconds;

	for (;;)
	{
		const double flRemaining = flDeadline - Dedicated_PlatFloatTime();
		if (flRemaining <= 0.0 || WaitForSingleObject(hTimer, 0) == WAIT_OBJECT_0)
			break;

		const DWORD dwTimeoutMs = static_cast<DWORD>(flRemaining * 1000.0) + 1;
		const DWORD nWait = MsgWaitForMultipleObjectsEx(1, &hTimer, dwTimeoutMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		if (nWait == WAIT_OBJECT_0 + 1)
		{
			if (Dedicated_PumpWin32Messages())
				return;

			DedicatedGui_RunFrame();
			continue;
		}

		break;
	}
}

//-----------------------------------------------------------------------------
// Purpose: the server main loop, called by the engine's server-only
//          CModAppSystemGroup::Main once the host is up. Runs one engine frame
//          per host tick and sleeps in between; the engine's own frame rate
//          limiter (CEngine::FilterTime) is turned off, since on a dedicated
//          server it only spins. Returns when the engine's quit flag is set.
//-----------------------------------------------------------------------------
void CDedicatedExports::RunServer()
{
	IDedicatedServerAPI* const pServerAPI = DedicatedAPI_Get();
	const bool bGuiMode = Dedicated_IsGuiMode();

	if (!bGuiMode)
		DedicatedConsole_Init();

	timeBeginPeriod(DEDICATED_TIMER_RESOLUTION_MS);

	// High resolution timers exist from Windows 10 1803; earlier systems get
	// a normal one, at the resolution requested above.
	HANDLE hTimer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

	if (!hTimer)
		hTimer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);

	if (!hTimer)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "Failed to create the server loop timer: error code = %lu\n", GetLastError());
	}

	vector<string> vLines;
	bool bGuiQuitSent = false;
	double flNextFrame = Dedicated_PlatFloatTime();

	for (;;)
	{
		if (bGuiMode)
		{
			const bool bWmQuit = Dedicated_PumpWin32Messages();
			DedicatedGui_RunFrame();

			if ((bWmQuit || DedicatedGui_IsStopping()) && !bGuiQuitSent)
			{
				bGuiQuitSent = true;
				pServerAPI->AddConsoleText("quit\n");
			}
		}
		else
		{
			DedicatedConsole_TakeLines(vLines);

			for (const string& svLine : vLines)
				pServerAPI->AddConsoleText(svLine.c_str());

			vLines.clear();
		}

		if (!pServerAPI->RunFrame())
			break;

		const float flTickInterval = *g_pflHostTickInterval;

		if (!(flTickInterval > 0.0f))
		{
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "The host tick interval is %f\n", static_cast<double>(flTickInterval));
		}

		flNextFrame += flTickInterval;
		const double flNow = Dedicated_PlatFloatTime();

		if (flNextFrame > flNow)
			WaitUntil(hTimer, flNextFrame - flNow, bGuiMode);
		else
			flNextFrame = flNow; // Behind schedule: no catch-up burst.
	}

	CloseHandle(hTimer);
	timeEndPeriod(DEDICATED_TIMER_RESOLUTION_MS);
}
