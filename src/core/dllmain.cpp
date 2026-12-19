//=============================================================================//
//
// Purpose: SDK module entry points.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "core/logger.h"
#include "tier0/icommandline.h"
#include "tier0/mimalloc_redirect.h"
#include "tier0/crashhandler.h"
#include "windows/system.h"
#include "windows/background_mode.h"
#include "windows/userdir.h"
#include "launcher/launcher.h"

bool g_bSdkInitialized = false;

static bool s_bSdkInitCallInitiated = false;
static bool s_bSdkShutdownCallInitiated = false;
static bool s_bDedicated = false;

static HMODULE s_hModuleHandle = NULL;

//-----------------------------------------------------------------------------
// Purpose: true when the process runs the game as a dedicated server
//-----------------------------------------------------------------------------
bool IsDedicated()
{
	return s_bDedicated;
}

//#############################################################################
// INITIALIZATION
//#############################################################################

void SDK_Init(const bool bDedicated)
{
	if (s_bSdkInitCallInitiated)
	{
		return;
	}

	s_bSdkInitCallInitiated = true;

	g_SDKDll.InitFromBase(reinterpret_cast<QWORD>(s_hModuleHandle));

	const char* const pszCmdLine = GetCommandLineA();

	s_bDedicated = bDedicated;
	g_bSdkDeveloper = CommandLine_HasRawParm(pszCmdLine, "-dev");
	g_bSdkNoMessageBox = s_bDedicated || CommandLine_HasRawParm(pszCmdLine, "-nomessagebox");

	// The crash handler and the Windows API hooks go in before anything of
	// the game is mapped, so that they own exception handling from the start.
	CrashHandler_Init(s_bDedicated);
	WinSys_Init();

	Logger_Init(Launcher_GetRootDir());
	Msg(eDLL_T::COMMON, "R1Delta SDK starting (%s)\n", s_bDedicated ? "dedicated server" : "client");
	MimallocRedirect_Init(pszCmdLine);

	UserDir_Init(s_bDedicated);
	BackgroundMode_Init();

	Systems_Init();
	Launcher_LoadGame();

	g_bSdkInitialized = true;
}

//#############################################################################
// SHUTDOWN
//#############################################################################

void SDK_Shutdown()
{
	if (s_bSdkShutdownCallInitiated || !g_bSdkInitialized)
	{
		return;
	}

	s_bSdkShutdownCallInitiated = true;
	g_bSdkInitialized = false;

	Msg(eDLL_T::COMMON, "R1Delta SDK shutting down\n");

	Systems_Shutdown();
	Logger_Shutdown();
}

//#############################################################################
// ENTRYPOINT
//#############################################################################

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, LPVOID /*lpReserved*/)
{
	// The loader calls 'SDK_Init' and 'SDK_Shutdown' explicitly; nothing may
	// run here under the loader lock.
	if (dwReason == DLL_PROCESS_ATTACH)
	{
		s_hModuleHandle = hModule;
		DisableThreadLibraryCalls(hModule);
	}

	return TRUE;
}
