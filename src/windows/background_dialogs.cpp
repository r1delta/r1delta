//=============================================================================//
//
// Purpose: Dialog suppression of the background test mode.
//
// -----------------------------------------------------------------------------
// MessageBoxA, MessageBoxW, MessageBoxExA and MessageBoxExW of user32 all call
// MessageBoxTimeoutA or MessageBoxTimeoutW (verified in the Windows 11 user32
// of the development host), so hooking those two covers the four functions the
// original R1Delta hooked individually. 'windows/system.cpp' already holds
// MessageBoxA and MessageBoxW; this way the two hook sets never stack on one
// function.
//=============================================================================//
#include "core/stdafx.h"
#include "windows/background_hooks.h"
#include "windows/background_mode.h"

// The crash handler (tier0/crashhandler.cpp) opens its report with a command
// line of this form, and plays its sounds from memory.
static const char s_szCrashViewerCommand[] = "notepad.exe \"";
static const char s_szCrashReportMarker[] = "r1delta_crash_";

// SND_MEMORY of mmsystem.h: the sound is a memory image, not a file name.
constexpr DWORD BACKGROUND_SND_MEMORY = 0x0004;

typedef int(WINAPI* IMessageBoxTimeoutA)(HWND, LPCSTR, LPCSTR, UINT, WORD, DWORD);
typedef int(WINAPI* IMessageBoxTimeoutW)(HWND, LPCWSTR, LPCWSTR, UINT, WORD, DWORD);
typedef BOOL(WINAPI* IPlaySoundA)(LPCSTR, HMODULE, DWORD);
typedef BOOL(WINAPI* ICreateProcessA)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);

static IMessageBoxTimeoutA VMessageBoxTimeoutA = nullptr;
static IMessageBoxTimeoutW VMessageBoxTimeoutW = nullptr;
static IPlaySoundA         VPlaySoundA         = nullptr;
static ICreateProcessA     VCreateProcessA     = nullptr;

// Set while a suppressed message is being logged: the logger must not be able
// to recurse into a message box of its own.
static thread_local bool t_bInMessageBoxLog = false;

//-----------------------------------------------------------------------------
// Purpose: the answer that lets the program carry on, the way an unattended
//          click on the default button would
//-----------------------------------------------------------------------------
static int BackgroundDialogs_ContinueResult(const UINT nType)
{
	switch (nType & MB_TYPEMASK)
	{
	case MB_OKCANCEL: return IDOK;
	case MB_ABORTRETRYIGNORE: return IDIGNORE;
	case MB_YESNOCANCEL: return IDYES;
	case MB_YESNO: return IDYES;
	case MB_RETRYCANCEL: return IDCANCEL;
	case MB_CANCELTRYCONTINUE: return IDCONTINUE;
	default: return IDOK;
	}
}

static string BackgroundDialogs_Narrow(const LPCWSTR pwszText)
{
	if (!pwszText)
		return string();

	const int nLength = WideCharToMultiByte(CP_UTF8, 0, pwszText, -1, nullptr, 0, nullptr, nullptr);

	if (nLength <= 1)
		return string();

	string svNarrow(static_cast<size_t>(nLength), '\0');
	WideCharToMultiByte(CP_UTF8, 0, pwszText, -1, svNarrow.data(), nLength, nullptr, nullptr);
	svNarrow.resize(static_cast<size_t>(nLength) - 1);

	return svNarrow;
}

//-----------------------------------------------------------------------------
// Purpose: logs a suppressed message box to the debugger and the console
//-----------------------------------------------------------------------------
static void BackgroundDialogs_Log(const char* const pszText, const char* const pszCaption, const UINT nType, const int nResult)
{
	char szLine[LOG_MAX_LINE];
	_snprintf_s(szLine, sizeof(szLine), _TRUNCATE, "R1Delta: message box suppressed (type=0x%x result=%d) caption=\"%s\" text=\"%s\"\n",
		nType, nResult, pszCaption ? pszCaption : "", pszText ? pszText : "");

	OutputDebugStringA(szLine);

	if (t_bInMessageBoxLog)
		return;

	t_bInMessageBoxLog = true;
	Msg(eDLL_T::COMMON, "%s", szLine);
	t_bInMessageBoxLog = false;
}

DECLARE_HOOK(BackgroundDialogs_MessageBoxA, "user32.dll ! MessageBoxTimeoutA", &VMessageBoxTimeoutA,
	[](HWND, LPCSTR lpText, LPCSTR lpCaption, UINT uType, WORD, DWORD) -> int
{
	const int nResult = BackgroundDialogs_ContinueResult(uType);
	BackgroundDialogs_Log(lpText, lpCaption, uType, nResult);
	return nResult;
}, [] { return BackgroundMode_SuppressesMessageBoxes(); });
DECLARE_HOOK(BackgroundDialogs_MessageBoxW, "user32.dll ! MessageBoxTimeoutW", &VMessageBoxTimeoutW,
	[](HWND, LPCWSTR lpText, LPCWSTR lpCaption, UINT uType, WORD, DWORD) -> int
{
	const int nResult = BackgroundDialogs_ContinueResult(uType);
	const string svText = BackgroundDialogs_Narrow(lpText);
	const string svCaption = BackgroundDialogs_Narrow(lpCaption);

	BackgroundDialogs_Log(svText.c_str(), svCaption.c_str(), uType, nResult);
	return nResult;
}, [] { return BackgroundMode_SuppressesMessageBoxes(); });

// Crash-handler memory sounds are suppressed; file-backed game sounds are not.
DECLARE_HOOK(BackgroundDialogs_PlaySound, "winmm.dll ! PlaySoundA", &VPlaySoundA,
	[](LPCSTR pszSound, HMODULE hmod, DWORD fdwSound) -> BOOL
{
	if (fdwSound & BACKGROUND_SND_MEMORY)
		return TRUE;

	return VPlaySoundA(pszSound, hmod, fdwSound);
}, [] { return BackgroundMode_IsEnabled(); });

// Refuse the editor invocation that opens a crash report.
DECLARE_HOOK(BackgroundDialogs_CreateProcess, "kernel32.dll ! CreateProcessA", &VCreateProcessA,
	[](LPCSTR lpApplicationName, LPSTR lpCommandLine, LPSECURITY_ATTRIBUTES lpProcessAttributes,
		LPSECURITY_ATTRIBUTES lpThreadAttributes, BOOL bInheritHandles, DWORD dwCreationFlags, LPVOID lpEnvironment,
		LPCSTR lpCurrentDirectory, LPSTARTUPINFOA lpStartupInfo, LPPROCESS_INFORMATION lpProcessInformation) -> BOOL
{
	if (!lpApplicationName && lpCommandLine
		&& _strnicmp(lpCommandLine, s_szCrashViewerCommand, sizeof(s_szCrashViewerCommand) - 1) == 0
		&& strstr(lpCommandLine, s_szCrashReportMarker))
	{
		SetLastError(ERROR_ACCESS_DENIED);
		return FALSE;
	}

	return VCreateProcessA(lpApplicationName, lpCommandLine, lpProcessAttributes, lpThreadAttributes, bInheritHandles,
		dwCreationFlags, lpEnvironment, lpCurrentDirectory, lpStartupInfo, lpProcessInformation);
}, [] { return BackgroundMode_IsEnabled(); });
