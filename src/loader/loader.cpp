//=============================================================================//
//
// Purpose: Bootstrap executable. Loads the SDK module, lets it map the game's
//          launcher module, and runs the game.
//
// -----------------------------------------------------------------------------
// The game's own executable is not used: its launcher module exports
// 'LauncherMain', so this executable loads the SDK first and then calls that
// export directly. The dedicated server is the same code built as a console
// application with LOADER_DEDICATED defined.
//=============================================================================//
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

#include "core/shared_pch.h"
#include "windows/appcontainer.h"

extern "C"
{
	// Request the discrete GPU on hybrid graphics systems.
	__declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 0x00000001;
	__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
}

typedef void (*SDKInitFn)(const bool bDedicated);
typedef void (*SDKShutdownFn)();
typedef int (*LauncherMainFn)(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow);

//-----------------------------------------------------------------------------
// Purpose: reports a fatal bootstrap error and terminates
//-----------------------------------------------------------------------------
[[noreturn]] static void Loader_FatalText(const wchar_t* const pwszText)
{
#ifdef LOADER_DEDICATED
	if (GetConsoleWindow())
		fwprintf(stderr, L"%ls\n", pwszText);
	else
		MessageBoxW(NULL, pwszText, L"R1Delta Dedicated Server Error", MB_ICONERROR | MB_OK);
#else
	MessageBoxW(NULL, pwszText, L"R1Delta Launcher Error", MB_ICONERROR | MB_OK);
#endif
	ExitProcess(1);
}

[[noreturn]] static void Loader_Fatal(const wchar_t* const pwszWhat, const std::wstring& svSubject)
{
	wchar_t wszText[1024];
	swprintf_s(wszText, L"%ls \"%ls\" (error %lu).\n\nMake sure R1Delta is installed into the game directory.",
		pwszWhat, svSubject.c_str(), GetLastError());

	Loader_FatalText(wszText);
}

static bool Loader_HasRawSwitchW(const wchar_t* const pwszCmdLine, const wchar_t* const pwszSwitch)
{
	if (!pwszCmdLine || !pwszSwitch)
		return false;

	const size_t nSwitchLen = wcslen(pwszSwitch);
	const wchar_t* p = pwszCmdLine;

	while (*p)
	{
		while (*p == L' ' || *p == L'\t')
			++p;
		if (!*p)
			break;

		const wchar_t* pStart = p;
		if (*p == L'"')
		{
			++p;
			pStart = p;
			while (*p && *p != L'"')
				++p;
		}
		else
		{
			while (*p && *p != L' ' && *p != L'\t')
				++p;
		}

		const size_t nTokenLen = static_cast<size_t>(p - pStart);
		if (nTokenLen == nSwitchLen && _wcsnicmp(pStart, pwszSwitch, nSwitchLen) == 0)
			return true;

		if (*p == L'"')
			++p;
	}

	return false;
}

#ifdef LOADER_DEDICATED
static bool Loader_ShouldDetachDedicatedConsole()
{
	const wchar_t* const pwszCmdLine = GetCommandLineW();
	if (Loader_HasRawSwitchW(pwszCmdLine, L"-console") ||
		Loader_HasRawSwitchW(pwszCmdLine, L"-r1delta_background"))
	{
		return false;
	}

	wchar_t wszBg[16] = {};
	const DWORD nLen = GetEnvironmentVariableW(L"R1DELTA_BACKGROUND", wszBg, static_cast<DWORD>(_countof(wszBg)));
	if (nLen > 0 && wcscmp(wszBg, L"0") != 0)
		return false;

	return true;
}
#endif

//-----------------------------------------------------------------------------
// Purpose: gets an export of the SDK module, fatal when it is missing
//-----------------------------------------------------------------------------
static FARPROC Loader_GetExport(const HMODULE hModule, const char* const pszName, const std::wstring& svModulePath)
{
	const FARPROC pExport = GetProcAddress(hModule, pszName);

	if (!pExport)
	{
		Loader_Fatal(L"Missing export in", svModulePath);
	}

	return pExport;
}

#ifndef LOADER_DEDICATED
// Set by the GUI launcher when it has selected a separate content directory.
static const wchar_t* const LOADER_FROM_LAUNCHER_VARIABLE = L"FROM_DELTA_LAUNCHER";
static const wchar_t* const LOADER_GUI_LAUNCHER_EXE = L"r1delta.exe";

//-----------------------------------------------------------------------------
// Purpose: starts the GUI launcher, which checks the installation and then
//          starts this executable again with the launcher variable set
//-----------------------------------------------------------------------------
static void Loader_StartGuiLauncher(const std::wstring& svRootDir)
{
	const std::wstring svLauncherPath = svRootDir + L"\\" + LOADER_GUI_LAUNCHER_EXE;

	// Forward all command-line arguments to the GUI launcher so flags like
	// -appcontainer, -r1delta_userdir, -dev, etc. reach Titanfall.exe intact.
	std::wstring svParseError;
	std::vector<std::wstring> vParsed = AppContainerDetail::ParseCommandLine(GetCommandLineW(), svParseError);
	std::vector<std::wstring> vForwardArgs;
	if (vParsed.size() > 1)
		vForwardArgs.assign(vParsed.begin() + 1, vParsed.end());

	std::wstring svCommandLine = AppContainerDetail::BuildCommandLine(svLauncherPath, vForwardArgs);
	std::vector<wchar_t> vCommandLine(svCommandLine.begin(), svCommandLine.end());
	vCommandLine.push_back(L'\0');

	STARTUPINFOW startupInfo = {};
	startupInfo.cb = sizeof(startupInfo);
	startupInfo.dwFlags = STARTF_USESHOWWINDOW;
	startupInfo.wShowWindow = SW_SHOWDEFAULT;

	PROCESS_INFORMATION processInfo = {};

	if (!CreateProcessW(svLauncherPath.c_str(), vCommandLine.data(), NULL, NULL, FALSE,
		CREATE_DEFAULT_ERROR_MODE | CREATE_NEW_PROCESS_GROUP, NULL, svRootDir.c_str(), &startupInfo, &processInfo))
	{
		MessageBoxW(NULL, L"Failed to start the launcher!", L"R1Delta Launcher Error", MB_OK);
		return;
	}

	CloseHandle(processInfo.hThread);
	CloseHandle(processInfo.hProcess);
}
#endif

//-----------------------------------------------------------------------------
// Purpose: loads the SDK, maps the game through it and runs the game
//-----------------------------------------------------------------------------
static int Loader_RunGame(const HINSTANCE hInstance, const int nCmdShow)
{
	wchar_t wszExePath[MAX_PATH];
	const DWORD nLen = GetModuleFileNameW(NULL, wszExePath, MAX_PATH);

	std::wstring svRootDir(wszExePath, nLen);
	svRootDir.resize(svRootDir.find_last_of(L"\\/"));

#ifndef LOADER_DEDICATED
	if (!GetEnvironmentVariableW(LOADER_FROM_LAUNCHER_VARIABLE, NULL, 0))
	{
		// Portable and development roots can run without the GUI launcher.
		// Use the same local-content marker as the SDK's directory discovery.
		const DWORD nContentAttributes = GetFileAttributesW((svRootDir + L"\\r1\\GameInfo.txt").c_str());
		if (nContentAttributes == INVALID_FILE_ATTRIBUTES || (nContentAttributes & FILE_ATTRIBUTE_DIRECTORY))
		{
			Loader_StartGuiLauncher(svRootDir);
			return 1;
		}
	}
#endif

	// AppContainer sandbox: opt-in with -appcontainer or R1DELTA_APPCONTAINER=1.
	// Fail closed if the child marker was spoofed outside an AppContainer token.
	if (AppContainer_HasSpoofedChildMarker())
	{
		Loader_FatalText(L"R1DELTA_APPCONTAINER_CHILD is set outside an AppContainer; refusing to launch unsandboxed.");
	}

	// The sandbox cannot be entered in-process, so start this executable again
	// with SECURITY_CAPABILITIES and wait for it.
	if (AppContainer_IsRequested(GetCommandLineW()) && !AppContainer_IsCurrentProcess())
	{
		DWORD dwExitCode = 1;
		std::wstring svError;
		if (!AppContainer_Relaunch(wszExePath, svRootDir,
#ifdef LOADER_DEDICATED
			true,
#else
			false,
#endif
			&dwExitCode, svError))
		{
			const std::wstring svText = L"Failed to start the game in the Windows AppContainer sandbox:\n" + svError;
			Loader_FatalText(svText.c_str());
		}

		return static_cast<int>(dwExitCode);
	}

#ifdef LOADER_DEDICATED
	// Detach the console only inside the actual game process (after any outer
	// AppContainer wrapper has handed off console streams / reported errors).
	if (Loader_ShouldDetachDedicatedConsole())
		FreeConsole();
#endif

	// The working directory is left as inherited: the SDK reads the game
	// content directory from it.

	const std::wstring svSdkPath = svRootDir + L"\\" SDK_BIN_DIR_W L"\\" MAIN_WORKER_DLL_W;
	const HMODULE hSdk = LoadLibraryExW(svSdkPath.c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (!hSdk)
	{
		Loader_Fatal(L"Failed to load", svSdkPath);
	}

	const SDKInitFn SDK_Init = reinterpret_cast<SDKInitFn>(Loader_GetExport(hSdk, "SDK_Init", svSdkPath));
	const SDKShutdownFn SDK_Shutdown = reinterpret_cast<SDKShutdownFn>(Loader_GetExport(hSdk, "SDK_Shutdown", svSdkPath));

	// Maps the game's launcher module with the SDK's hooks attached.
#ifdef LOADER_DEDICATED
	SDK_Init(true);
#else
	SDK_Init(false);
#endif

	const HMODULE hLauncher = GetModuleHandleW(MAIN_LAUNCHER_DLL_W);
	const LauncherMainFn LauncherMain = hLauncher
		? reinterpret_cast<LauncherMainFn>(GetProcAddress(hLauncher, "LauncherMain"))
		: nullptr;

	if (!LauncherMain)
	{
		Loader_Fatal(L"Failed to find the game entry point in", MAIN_LAUNCHER_DLL_W);
	}

	const int nResult = LauncherMain(hInstance, NULL, NULL, nCmdShow);

	// The engine finished its own shutdown; stop the SDK's services while
	// their threads still exist and no loader lock is held.
	SDK_Shutdown();

	return nResult;
}

#ifdef LOADER_DEDICATED
int main()
{
	return Loader_RunGame(GetModuleHandleW(NULL), SW_SHOWDEFAULT);
}
#else
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, LPSTR /*lpCmdLine*/, int nCmdShow)
{
	return Loader_RunGame(hInstance, nCmdShow);
}
#endif
