//=============================================================================//
//
// Purpose: Maps the game's launcher module and hooks its startup path.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/logger.h"
#include "tier0/cpu.h"
#include "tier0/icommandline.h"
#include "tier0/tfoenvironment.h"
#include "launcher/launcher.h"
#include "launcher/dll_load_diagnostics.h"

// Modules the game imports by name that the SDK replaces with its own
// stand-ins. They live next to the SDK module and must be mapped before the
// launcher so its imports bind to them.
static const wchar_t* const s_StubModules[] =
{
	L"BugTrap-x64.dll",
	L"CoherentUIGT.dll",
	L"nmcogame64.dll",
};

// Parameters every run gets unless already given: no Nexon object id check on
// connecting players, no startup videos.
static const char* const LAUNCHER_COMMON_PARMS = "-nocheckoid -novid";

// Disables the letterboxed render size the material system uses on displays
// narrower than 16:10.
static const char* const LAUNCHER_NO_LETTERBOX_PARM = "-r1delta_no_letterbox";

// Offset of the 'multiple instances allowed' byte inside the instruction at
// g_pSingleInstanceFlagsInit (the high byte of its 16-bit immediate is the
// 'checked' flag, the low byte this one).
constexpr ptrdiff_t SINGLE_INSTANCE_MULTIPLE_IMM_OFFSET = 7;

// Source FSReturnCode_t value returned when steam.dll is not found.
constexpr int LAUNCHER_FS_MISSING_STEAM_DLL = 5;

// A game content directory is recognised by this file.
static const wchar_t* const LAUNCHER_CONTENT_MARKER_FILE = L"\\r1\\GameInfo.txt";

// Where the GUI launcher records the game folder the user selected.
static const wchar_t* const LAUNCHER_REGISTRY_KEY = L"Software\\R1Delta";
static const wchar_t* const LAUNCHER_REGISTRY_INSTALL_PATH_VALUE = L"InstallPath";

// The environment variable that names the game's module directory.
static const wchar_t* const LAUNCHER_GAME_BIN_ENV = L"R1DELTA_TFO_BIN";

//-----------------------------------------------------------------------------
// Purpose: returns the directory part of a module's file path
// Input  : hModule - null for the running executable
//-----------------------------------------------------------------------------
static wstring Launcher_GetModuleDir(const HMODULE hModule)
{
	wchar_t wszPath[MAX_FILEPATH];
	const DWORD nLen = GetModuleFileNameW(hModule, wszPath, MAX_FILEPATH);

	if (!nLen || nLen >= MAX_FILEPATH)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to get the path of a loaded module: error code = %lu\n", GetLastError());
	}

	wstring svDir(wszPath, nLen);
	svDir.resize(svDir.find_last_of(L"\\/"));

	return svDir;
}

//-----------------------------------------------------------------------------
// Purpose: true when the environment names the game's module directory
//-----------------------------------------------------------------------------
static bool Launcher_HasGameBinOverride()
{
	return GetEnvironmentVariableW(LAUNCHER_GAME_BIN_ENV, NULL, 0) != 0;
}

//-----------------------------------------------------------------------------
// Purpose: reports why a module could not be mapped and terminates. The text
//          names the file that is missing or blocked; the SDK's console is
//          not up yet, so a dedicated server (no message box) prints it to
//          stderr.
// Input  : nErrorCode - what LoadLibrary left in GetLastError
//          &svPath - the module that failed to load
//-----------------------------------------------------------------------------
[[noreturn]] static void Launcher_FatalLoadError(const DWORD nErrorCode, const wstring& svPath)
{
	// The module's directory is where it and the game files it imports belong.
	wstring svExpectedDir(svPath);
	svExpectedDir.resize(svExpectedDir.find_last_of(L"\\/"));

	const bool bFromEnvironment = Launcher_HasGameBinOverride() &&
		_wcsicmp(svExpectedDir.c_str(), Launcher_GetGameBinDir().c_str()) == 0;

	const wstring svText = DllLoad_FormatMessage(DllLoad_Diagnose(nErrorCode, svPath, svExpectedDir, bFromEnvironment));

	Error(eDLL_T::COMMON, 0, "%ls\n", svText.c_str());

	if (g_bSdkNoMessageBox)
	{
		fwprintf(stderr, L"%ls\n", svText.c_str());
		fflush(stderr);
	}
	else
	{
		MessageBoxW(NULL, svText.c_str(), L"R1Delta Launcher Error", MB_ICONERROR | MB_OK);
	}

	TerminateProcess(GetCurrentProcess(), SDK_FATAL_EXIT_CODE);
	__assume(0);
}

//-----------------------------------------------------------------------------
// Purpose: maps a module by full path with its own directory searched first
//-----------------------------------------------------------------------------
static HMODULE Launcher_LoadModule(const wstring& svPath)
{
	const HMODULE hModule = LoadLibraryExW(svPath.c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (!hModule)
	{
		Launcher_FatalLoadError(GetLastError(), svPath);
	}

	return hModule;
}

//-----------------------------------------------------------------------------
// Purpose: converts a path for the game's command line, which is ANSI
//-----------------------------------------------------------------------------
static string Launcher_ToAnsi(const wstring& svWide)
{
	const int nLen = WideCharToMultiByte(CP_ACP, 0, svWide.c_str(), static_cast<int>(svWide.length()), NULL, 0, NULL, NULL);
	string svAnsi(nLen, '\0');

	WideCharToMultiByte(CP_ACP, 0, svWide.c_str(), static_cast<int>(svWide.length()), svAnsi.data(), nLen, NULL, NULL);
	return svAnsi;
}

//-----------------------------------------------------------------------------
// Purpose: gets the root directory of the game installation
//-----------------------------------------------------------------------------
const wstring& Launcher_GetRootDir()
{
	static const wstring s_svRootDir = Launcher_GetModuleDir(NULL);
	return s_svRootDir;
}

//-----------------------------------------------------------------------------
// Purpose: removes trailing path separators
//-----------------------------------------------------------------------------
static void Launcher_StripTrailingSeparators(wstring& svDir)
{
	while (!svDir.empty() && (svDir.back() == L'\\' || svDir.back() == L'/'))
		svDir.pop_back();
}

//-----------------------------------------------------------------------------
// Purpose: true when the directory holds the game content
//-----------------------------------------------------------------------------
static bool Launcher_IsContentDir(const wstring& svDir)
{
	if (svDir.empty())
		return false;

	const DWORD nAttributes = GetFileAttributesW((svDir + LAUNCHER_CONTENT_MARKER_FILE).c_str());
	return nAttributes != INVALID_FILE_ATTRIBUTES && !(nAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

//-----------------------------------------------------------------------------
// Purpose: gets the working directory; empty when it cannot be read
//-----------------------------------------------------------------------------
static wstring Launcher_GetWorkingDir()
{
	wchar_t wszDir[MAX_FILEPATH];
	const DWORD nLen = GetCurrentDirectoryW(MAX_FILEPATH, wszDir);

	wstring svDir((nLen && nLen < MAX_FILEPATH) ? wstring(wszDir, nLen) : wstring());
	Launcher_StripTrailingSeparators(svDir);

	return svDir;
}

//-----------------------------------------------------------------------------
// Purpose: gets the game folder the GUI launcher recorded; empty when none
//-----------------------------------------------------------------------------
static wstring Launcher_GetRegisteredInstallDir()
{
	wchar_t wszDir[MAX_FILEPATH];
	DWORD nBytes = sizeof(wszDir);

	if (RegGetValueW(HKEY_CURRENT_USER, LAUNCHER_REGISTRY_KEY, LAUNCHER_REGISTRY_INSTALL_PATH_VALUE,
		RRF_RT_REG_SZ, NULL, wszDir, &nBytes) != ERROR_SUCCESS)
	{
		return wstring();
	}

	wstring svDir(wszDir);
	Launcher_StripTrailingSeparators(svDir);

	return svDir;
}

//-----------------------------------------------------------------------------
// Purpose: gets the directory holding the game content
//-----------------------------------------------------------------------------
const wstring& Launcher_GetContentDir()
{
	static const wstring s_svContentDir = []()
	{
		// A portable installation keeps the content next to the executable
		// and must not be redirected by another installation's registry entry.
		const wstring candidates[] =
		{
			Launcher_GetWorkingDir(),
			Launcher_GetRootDir(),
			Launcher_GetRegisteredInstallDir(),
		};

		for (const wstring& svCandidate : candidates)
		{
			if (Launcher_IsContentDir(svCandidate))
				return svCandidate;
		}

		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE,
			"The game content was not found: no '%ls' in the working directory, in \"%ls\" or in the folder set up by the launcher\n",
			LAUNCHER_CONTENT_MARKER_FILE + 1, Launcher_GetRootDir().c_str());

		return wstring();
	}();

	return s_svContentDir;
}

//-----------------------------------------------------------------------------
// Purpose: gets the game (mod) directory
//-----------------------------------------------------------------------------
const wstring& Launcher_GetModDir()
{
	static const wstring s_svModDir = Launcher_GetRootDir() + L"\\" SDK_MOD_DIR_W;
	return s_svModDir;
}

//-----------------------------------------------------------------------------
// Purpose: gets the directory holding the game's modules
//-----------------------------------------------------------------------------
const wstring& Launcher_GetGameBinDir()
{
	static const wstring s_svGameBinDir = []()
	{
		wchar_t wszOverride[MAX_FILEPATH];
		const DWORD nLen = GetEnvironmentVariableW(LAUNCHER_GAME_BIN_ENV, wszOverride, MAX_FILEPATH);

		if (nLen && nLen < MAX_FILEPATH)
		{
			wstring svOverride(wszOverride, nLen);
			Launcher_StripTrailingSeparators(svOverride);

			return svOverride;
		}

		return Launcher_GetModDir() + L"\\bin_tfo";
	}();

	return s_svGameBinDir;
}

//-----------------------------------------------------------------------------
// Purpose: puts the game's module directory first on the DLL search path, as
//          the game's own executable does before it loads the launcher
//-----------------------------------------------------------------------------
static void Launcher_PrependSearchPath(const wstring& svDir)
{
	const DWORD nLen = GetEnvironmentVariableW(L"PATH", NULL, 0);
	wstring svPath(nLen, L'\0');

	if (nLen)
	{
		svPath.resize(GetEnvironmentVariableW(L"PATH", svPath.data(), nLen));
	}

	SetEnvironmentVariableW(L"PATH", (svDir + L";" + svPath).c_str());
}

//-----------------------------------------------------------------------------
// Purpose: configures the game's tier0 module for this installation. Runs
//          after tier0 is loaded and before any other game module.
//-----------------------------------------------------------------------------
static void Launcher_InitTier0()
{
	TFOEnvironmentDirs_t dirs;
	dirs.m_svBinDir = Launcher_GetGameBinDir();
	dirs.m_svDataDir = Launcher_GetModDir();
	dirs.m_svBaseDir = Launcher_GetContentDir();

	// The game opens some content by relative path.
	SetCurrentDirectoryW(Launcher_GetContentDir().c_str());

	TFOEnvironment_Init(dirs);

	CommandLine_Init(Launcher_ToAnsi(Launcher_GetModDir()).c_str(), LAUNCHER_COMMON_PARMS);
	CPU_LimitLogicalProcessors();

	if (CommandLine_HasRawParm(GetCommandLineA(), LAUNCHER_NO_LETTERBOX_PARM))
	{
		// The material system is the only reader of tool mode, and reads it
		// only to skip the letterbox calculation.
		void (*const v_Plat_SetToolMode)(bool) = g_Tier0Dll.GetExportedSymbol("Plat_SetToolMode").RCast<void (*)(bool)>();

		if (!v_Plat_SetToolMode)
		{
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%s does not export 'Plat_SetToolMode'\n", g_Tier0Dll.GetModuleName().c_str());
		}

		v_Plat_SetToolMode(true);
	}
}

//-----------------------------------------------------------------------------
// Purpose: maps the stub modules, the game's tier0 and the game's launcher
//-----------------------------------------------------------------------------
void Launcher_LoadGame()
{
	const wstring svSdkDir = Launcher_GetModuleDir(reinterpret_cast<HMODULE>(g_SDKDll.GetModuleBase()));
	const wstring& svGameBinDir = Launcher_GetGameBinDir();

	Launcher_PrependSearchPath(svGameBinDir);

	for (const wchar_t* const pwszStub : s_StubModules)
	{
		Launcher_LoadModule(svSdkDir + L"\\" + pwszStub);
	}

	// tier0 is loaded on its own first: its objects must be configured
	// before launcher code runs, and they can only be called once its own
	// initialization has finished, which is when this load returns.
	Launcher_LoadModule(svGameBinDir + L"\\tier0.dll");
	Launcher_InitTier0();
	Logger_OnTier0Ready();

	Launcher_LoadModule(svGameBinDir + L"\\" MAIN_LAUNCHER_DLL_W);
}

//-----------------------------------------------------------------------------
// Purpose: the Nexon login service does not exist; identity comes from the
//          SDK's own authentication. The game's function would fail and also
//          clear the passport.
//-----------------------------------------------------------------------------
DECLARE_HOOK(Launcher_LoginAuth, "launcher.dll + 0x70660 : 48 89 5C 24 08 57 48 81 EC 20 04 00 00 48 8B DA 48 8B F9",
	[](auto&, void* /*pFileLogger*/, void* /*pEnvironment*/) -> uint8
{
	return true;
});

//-----------------------------------------------------------------------------
// Purpose: the inventory's only consumer tags crash reports of the game's own
//          crash reporter, which is replaced; skipping it saves the WMI
//          queries during startup and the log file it writes to %TEMP%
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md).
DECLARE_HOOK(Launcher_WMIInventory, "launcher.dll + 0x70C0 : 48 8B C4 55 48 8D 68 A1 48 81 EC B0 00 00 00 48",
	[](auto&, void* /*pParam*/) -> void
{
});

//-----------------------------------------------------------------------------
// Purpose: TFO does not use Steam. Source's SetupSteamPaths walks upward from
//          the binary directory to the drive root looking for 'steam.dll' (and
//          absence of 'steamapp.cfg') and appends any matching directory to
//          PATH. Returning FS_MISSING_STEAM_DLL disables that search completely.
//-----------------------------------------------------------------------------
DECLARE_HOOK(Launcher_SetupSteamPaths,
	"launcher.dll + 0x37C0 : 48 89 5C 24 08 48 89 74 24 10 57 B8 40 21 00 00 E8 3B DB 09 00 48 2B E0",
	[](auto&, char* /*pszSteamDir*/, int /*nMaxLen*/, void* /*pEnvVars*/, uint8 /*bQuiet*/) -> int
{
	return LAUNCHER_FS_MISSING_STEAM_DLL;
});

ON_DLL_LOAD("launcher.dll", LauncherBindings, [](CModule&)
{
	g_pConnectDebuggerOnError = Module_CheckedRVA(g_LauncherDll, 0x20B50, "48 85 C9");
	g_pSingleInstanceFlagsInit = Module_CheckedRVA(g_LauncherDll, 0xCACD, "66 C7 05 AA 63 0E 00 00 01");
	g_pSteamEnvSetupAfterVProject = Module_CheckedRVA(g_LauncherDll, 0x3E1E, "48 8D 15 43 5E 0B 00");
	Module_CheckedRVA(g_LauncherDll, 0x3F30, "48 8B 9C 24 88 03 00 00 48 81 C4 60 03 00 00 5F C3");
	LogVarAdr("ConnectDebuggerOnError", g_pConnectDebuggerOnError);
	LogVarAdr("SingleInstanceFlagsInit", g_pSingleInstanceFlagsInit);
	LogVarAdr("SteamEnvSetupAfterVProject", g_pSteamEnvSetupAfterVProject);
});


ON_DLL_LOAD_RELIESON("launcher.dll", LauncherPatches, LauncherBindings, [](CModule&)
{
	// With 'developer' set, ConnectDebugger blocks the calling thread in a
	// retrying TCP connect to 'script_debugger_host' on every script
	// error. Returning from the thunk removes only the attach on error;
	// explicit attaches still reach ConnectDebugger through the VM vtable.
	g_pConnectDebuggerOnError.Patch({ 0xC3, 0x90, 0x90 }); // ret; nop; nop

	// The launcher's static initializer refuses a second instance (named
	// mutex and a process scan) unless '-multiple' is on the process
	// command line. A client and a dedicated server on one machine are a
	// normal setup, so the object is constructed with the flag set.
	g_pSingleInstanceFlagsInit.Offset(SINGLE_INSTANCE_MULTIPLE_IMM_OFFSET).Patch({ 0x01 });

	// FileSystem_SetupSteamEnvironment (launcher.dll+0x3DB0) validates
	// GameInfo.txt, sets VProject, and then saves/restores SteamAppId,
	// SteamUserPassphrase, SteamAppUser, and PATH (into a 4096-byte buffer
	// that truncates long PATH values) around its Steam DLL discovery.
	// Return FS_OK (0) straight to the epilogue at +0x3F30 once VProject is set.
	g_pSteamEnvSetupAfterVProject.Patch({ 0x33, 0xC0, 0xE9, 0x0B, 0x01, 0x00, 0x00 }); // xor eax, eax; jmp +0x3F30
});
