//=============================================================================//
//
// Purpose: Windows system hooks that keep crash reporting owned by the SDK.
//
// -----------------------------------------------------------------------------
// The game modules and the third-party libraries they load each carry a
// statically linked C runtime whose fault paths (invalid parameter, abort,
// stack cookie failure) call 'SetUnhandledExceptionFilter(NULL)' before
// 'UnhandledExceptionFilter'. Left alone, the first such fault removes the
// SDK's crash handler and ends in the system's fault dialog without a report.
//=============================================================================//

#include "core/stdafx.h"
#include "tier0/crashhandler.h"
#include "windows/system.h"

///////////////////////////////////////////////////////////////////////////////
typedef LPTOP_LEVEL_EXCEPTION_FILTER(WINAPI* ISetUnhandledExceptionFilter)(
	_In_opt_ LPTOP_LEVEL_EXCEPTION_FILTER lpTopLevelExceptionFilter);
typedef HMODULE(WINAPI* ILoadLibraryA)(
	_In_ LPCSTR lpLibFileName);
typedef HMODULE(WINAPI* ILoadLibraryW)(
	_In_ LPCWSTR lpLibFileName);
typedef HMODULE(WINAPI* ILoadLibraryExA)(
	_In_ LPCSTR lpLibFileName,
	_Reserved_ HANDLE hFile,
	_In_ DWORD dwFlags);
typedef HMODULE(WINAPI* ILoadLibraryExW)(
	_In_ LPCWSTR lpLibFileName,
	_Reserved_ HANDLE hFile,
	_In_ DWORD dwFlags);
typedef int(WINAPI* IMessageBoxA)(
	_In_opt_ HWND hWnd,
	_In_opt_ LPCSTR lpText,
	_In_opt_ LPCSTR lpCaption,
	_In_ UINT uType);
typedef int(WINAPI* IMessageBoxW)(
	_In_opt_ HWND hWnd,
	_In_opt_ LPCWSTR lpText,
	_In_opt_ LPCWSTR lpCaption,
	_In_ UINT uType);

static ISetUnhandledExceptionFilter VSetUnhandledExceptionFilter = nullptr;
static ILoadLibraryA                VLoadLibraryA                = nullptr;
static ILoadLibraryW                VLoadLibraryW                = nullptr;
static ILoadLibraryExA              VLoadLibraryExA              = nullptr;
static ILoadLibraryExW              VLoadLibraryExW              = nullptr;
static IMessageBoxA                 VMessageBoxA                 = nullptr;
static IMessageBoxW                 VMessageBoxW                 = nullptr;

// File name prefix of every build of the crash reporter module.
static const wchar_t s_wszBugTrapPrefix[] = L"BugTrap";

// Caption of the message box the game's launcher shows when it finds its
// instance mutex taken ("TFOCheckOtherInstance").
static const char s_szOtherInstanceCaptionA[] = "TitanFall-Online";
static const wchar_t s_wszOtherInstanceCaptionW[] = L"TitanFall-Online";

// Full path of the SDK's stand-in for the crash reporter module.
static wchar_t s_wszBugTrapStubPath[MAX_PATH];

static bool s_bWinSysInitialized = false;

//-----------------------------------------------------------------------------
// Purpose: tests whether a load request names the crash reporter module
//          rather than the SDK's stand-in for it
//-----------------------------------------------------------------------------
static bool WinSys_IsForeignBugTrapW(const wchar_t* const pwszLibFileName)
{
	if (!pwszLibFileName)
		return false;

	const wchar_t* pwszFileName = pwszLibFileName;

	for (const wchar_t* pwszChar = pwszLibFileName; *pwszChar; ++pwszChar)
	{
		if (*pwszChar == L'\\' || *pwszChar == L'/')
			pwszFileName = pwszChar + 1;
	}

	if (_wcsnicmp(pwszFileName, s_wszBugTrapPrefix, std::size(s_wszBugTrapPrefix) - 1) != 0)
		return false;

	return _wcsicmp(pwszLibFileName, s_wszBugTrapStubPath) != 0;
}

static bool WinSys_IsForeignBugTrapA(const char* const pszLibFileName)
{
	if (!pszLibFileName)
		return false;

	wchar_t wszLibFileName[MAX_PATH];

	if (!MultiByteToWideChar(CP_ACP, 0, pszLibFileName, -1, wszLibFileName, MAX_PATH))
		return false; // Too long to be the crash reporter's path.

	return WinSys_IsForeignBugTrapW(wszLibFileName);
}

//-----------------------------------------------------------------------------
// Purpose: answers a request for the crash reporter module with the SDK's
//          stand-in, so the caller gets working no-op exports instead of the
//          Nexon reporter
//-----------------------------------------------------------------------------
static HMODULE WinSys_LoadBugTrapStub(const char* const pszApiName)
{
	Warning(eDLL_T::COMMON, "Redirected %s of the BugTrap crash reporter to the SDK stand-in\n", pszApiName);
	return VLoadLibraryExW(s_wszBugTrapStubPath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

//#############################################################################
// MANAGEMENT
//#############################################################################


DECLARE_HOOK(WinSys_ExceptionFilter, "kernel32.dll ! SetUnhandledExceptionFilter", &VSetUnhandledExceptionFilter,
	[](LPTOP_LEVEL_EXCEPTION_FILTER) -> LPTOP_LEVEL_EXCEPTION_FILTER
{
	// A caller that chains or restores the filter keeps the SDK's filter.
	return &CrashHandler_ExceptionFilter;
});
DECLARE_HOOK(WinSys_LoadLibraryA, "kernel32.dll ! LoadLibraryA", &VLoadLibraryA, [](LPCSTR lpLibFileName) -> HMODULE
{
	if (WinSys_IsForeignBugTrapA(lpLibFileName))
		return WinSys_LoadBugTrapStub("LoadLibraryA");

	return VLoadLibraryA(lpLibFileName);
});
DECLARE_HOOK(WinSys_LoadLibraryW, "kernel32.dll ! LoadLibraryW", &VLoadLibraryW, [](LPCWSTR lpLibFileName) -> HMODULE
{
	if (WinSys_IsForeignBugTrapW(lpLibFileName))
		return WinSys_LoadBugTrapStub("LoadLibraryW");

	return VLoadLibraryW(lpLibFileName);
});
DECLARE_HOOK(WinSys_LoadLibraryExA, "kernel32.dll ! LoadLibraryExA", &VLoadLibraryExA,
	[](LPCSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) -> HMODULE
{
	if (WinSys_IsForeignBugTrapA(lpLibFileName))
		return WinSys_LoadBugTrapStub("LoadLibraryExA");

	return VLoadLibraryExA(lpLibFileName, hFile, dwFlags);
});
DECLARE_HOOK(WinSys_LoadLibraryExW, "kernel32.dll ! LoadLibraryExW", &VLoadLibraryExW,
	[](LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) -> HMODULE
{
	if (WinSys_IsForeignBugTrapW(lpLibFileName))
		return WinSys_LoadBugTrapStub("LoadLibraryExW");

	return VLoadLibraryExW(lpLibFileName, hFile, dwFlags);
});
DECLARE_HOOK(WinSys_MessageBoxA, "user32.dll ! MessageBoxA", &VMessageBoxA,
	[](HWND hWnd, LPCSTR lpText, LPCSTR lpCaption, UINT uType) -> int
{
	if (lpCaption && _stricmp(lpCaption, s_szOtherInstanceCaptionA) == 0)
	{
		Warning(eDLL_T::COMMON, "Suppressed the launcher's other-instance message box\n");
		return IDOK;
	}

	return VMessageBoxA(hWnd, lpText, lpCaption, uType);
});
DECLARE_HOOK(WinSys_MessageBoxW, "user32.dll ! MessageBoxW", &VMessageBoxW,
	[](HWND hWnd, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType) -> int
{
	if (lpCaption && _wcsicmp(lpCaption, s_wszOtherInstanceCaptionW) == 0)
	{
		Warning(eDLL_T::COMMON, "Suppressed the launcher's other-instance message box\n");
		return IDOK;
	}

	return VMessageBoxW(hWnd, lpText, lpCaption, uType);
});

void WinSys_Init()
{
	if (s_bWinSysInitialized)
		return;

	// The stand-in lives next to the SDK module, which contains this function.
	HMODULE hSdkModule = NULL;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&WinSys_Init), &hSdkModule);

	wchar_t wszSdkPath[MAX_PATH];
	const DWORD nLen = GetModuleFileNameW(hSdkModule, wszSdkPath, MAX_PATH);
	wchar_t* const pwszSeparator = (nLen && nLen < MAX_PATH) ? wcsrchr(wszSdkPath, L'\\') : nullptr;

	if (!pwszSeparator)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to get the path of the SDK module: error code = %lu\n", GetLastError());
	}

	pwszSeparator[1] = L'\0';

	if (swprintf_s(s_wszBugTrapStubPath, L"%ls%ls", wszSdkPath, BUGTRAP_MODULE_NAME_W) < 0)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The path of the SDK module is too long: \"%ls\"\n", wszSdkPath);
	}

	HookSys::ProcessModule("kernel32.dll");
	HookSys::ProcessModule("user32.dll");

	// Whatever got installed before the hook existed is replaced; from here
	// on nothing can change the top-level filter.
	VSetUnhandledExceptionFilter(&CrashHandler_ExceptionFilter);

	s_bWinSysInitialized = true;
}

ON_DLL_UNLOAD("kernel32.dll", WinSysCleanup, [](CModule&)
{
	s_bWinSysInitialized = false;
});
