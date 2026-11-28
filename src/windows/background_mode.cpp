//=============================================================================//
//
// Purpose: Opt-in background test mode: triggers, setup and self test.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "tier1/convar.h"
#include "windows/background_mode.h"
#include "windows/background_hooks.h"
#include "windows/background_window.h"

static const char* const BACKGROUND_ENV_ENABLE = "R1DELTA_BACKGROUND";
static const char* const BACKGROUND_ENV_SOUND  = "R1DELTA_BACKGROUND_SOUND";
static const char* const BACKGROUND_ENV_FPS    = "R1DELTA_BACKGROUND_FPS";
static const char* const BACKGROUND_PARM       = "-r1delta_background";
static const char* const NO_MESSAGEBOX_PARM    = "-nomessagebox";

// Empty file that turns the mode on for every launch from the directory of
// the game executable, whatever script started it. Only that directory is
// checked: the working directory is shared and must not switch anybody's
// launch into background mode.
static const wchar_t BACKGROUND_FLAG_FILE_W[] = L"\\r1delta_background.flag";

constexpr float BACKGROUND_DEFAULT_FPS_CAP = 60.0f;

// Size of the buffer an override variable is read into; a longer value cannot
// be a number or "0".
constexpr DWORD BACKGROUND_ENV_VALUE_SIZE = 16;

// -1 unresolved, 0 off, 1 on.
static std::atomic<int> s_nEnabled{ -1 };

//-----------------------------------------------------------------------------
// Purpose: true when an environment variable is set to something other than
//          "0"; an unset or empty variable is off
//-----------------------------------------------------------------------------
static bool BackgroundMode_EnvFlagSet(const char* const pszName)
{
	char szValue[BACKGROUND_ENV_VALUE_SIZE] = {};
	const DWORD nLength = GetEnvironmentVariableA(pszName, szValue, sizeof(szValue));

	if (nLength == 0 || nLength >= sizeof(szValue))
		return nLength >= sizeof(szValue);

	return strcmp(szValue, "0") != 0;
}

//-----------------------------------------------------------------------------
// Purpose: true when the flag file lies next to the game executable
//-----------------------------------------------------------------------------
static bool BackgroundMode_FlagFileExists()
{
	wchar_t wszPath[MAX_PATH] = {};
	const DWORD nLength = GetModuleFileNameW(nullptr, wszPath, MAX_PATH);

	if (!nLength || nLength >= MAX_PATH)
		return false;

	wchar_t* const pwszSeparator = wcsrchr(wszPath, L'\\');

	if (!pwszSeparator)
		return false;

	*pwszSeparator = L'\0';

	if (wcslen(wszPath) + std::size(BACKGROUND_FLAG_FILE_W) > MAX_PATH)
		return false;

	wcscat_s(wszPath, BACKGROUND_FLAG_FILE_W);
	return GetFileAttributesW(wszPath) != INVALID_FILE_ATTRIBUTES;
}

bool BackgroundMode_IsEnabled()
{
	int nState = s_nEnabled.load(std::memory_order_relaxed);

	if (nState < 0)
	{
		const char* const pszCmdLine = GetCommandLineA();
		const bool bEnabled = BackgroundMode_EnvFlagSet(BACKGROUND_ENV_ENABLE)
			|| (pszCmdLine && strstr(pszCmdLine, BACKGROUND_PARM))
			|| BackgroundMode_FlagFileExists();

		nState = bEnabled ? 1 : 0;
		s_nEnabled.store(nState, std::memory_order_relaxed);
	}

	return nState == 1;
}

bool BackgroundMode_SoundEnabled()
{
	return BackgroundMode_EnvFlagSet(BACKGROUND_ENV_SOUND);
}

float BackgroundMode_GetFpsCap()
{
	char szValue[BACKGROUND_ENV_VALUE_SIZE] = {};
	const DWORD nLength = GetEnvironmentVariableA(BACKGROUND_ENV_FPS, szValue, sizeof(szValue));

	if (nLength == 0 || nLength >= sizeof(szValue))
		return BACKGROUND_DEFAULT_FPS_CAP;

	char* pszEnd = nullptr;
	const float flParsed = strtof(szValue, &pszEnd);

	return pszEnd != szValue && flParsed >= 0.0f ? flParsed : BACKGROUND_DEFAULT_FPS_CAP;
}

//-----------------------------------------------------------------------------
// Purpose: 'r1d_background_selftest' for verifying the mode:
//          messagebox | crash | status | hooks
//-----------------------------------------------------------------------------
static void BackgroundMode_SelfTest_f(const CCommand& args)
{
	const char* const pszMode = args.ArgC() > 1 ? args.Arg(1) : "status";

	if (!strcmp(pszMode, "messagebox"))
	{
		const ULONGLONG nStart = GetTickCount64();
		const int nResultA = MessageBoxA(nullptr, "r1d_background_selftest: modal box (A)", "R1Delta self test", MB_YESNO | MB_ICONERROR | MB_TOPMOST);
		const int nResultW = MessageBoxW(nullptr, L"r1d_background_selftest: modal box (W)", L"R1Delta self test", MB_OKCANCEL | MB_ICONWARNING);
		const int nResultExA = MessageBoxExA(nullptr, "r1d_background_selftest: modal box (ExA)", "R1Delta self test", MB_RETRYCANCEL, 0);
		const ULONGLONG nElapsed = GetTickCount64() - nStart;

		Msg(eDLL_T::COMMON, "r1d_background_selftest messagebox: MessageBoxA=%d (IDYES=%d) MessageBoxW=%d (IDOK=%d) MessageBoxExA=%d (IDCANCEL=%d) elapsed=%llu ms\n",
			nResultA, IDYES, nResultW, IDOK, nResultExA, IDCANCEL, nElapsed);
	}
	else if (!strcmp(pszMode, "crash"))
	{
		Msg(eDLL_T::COMMON, "r1d_background_selftest: writing through a null pointer now\n");
		*reinterpret_cast<volatile int*>(static_cast<uintp>(0)) = 1;
	}
	else if (!strcmp(pszMode, "hooks"))
	{
		string svUnpatched;
		const size_t nPatched = BackgroundHooks_CountPatched(svUnpatched);

		Msg(eDLL_T::COMMON, "r1d_background_selftest hooks: %zu of %zu Windows API functions patched; not patched:%s\n",
			nPatched, BackgroundHooks_Count(), svUnpatched.empty() ? " none" : svUnpatched.c_str());
	}
	else
	{
		DWORD nForegroundPid = 0;
		GetWindowThreadProcessId(GetForegroundWindow(), &nForegroundPid);

		POINT cursor = {};
		GetCursorPos(&cursor);

		Msg(eDLL_T::COMMON, "r1d_background_selftest status: active=1 window=%s foreground-pid=%lu own-pid=%lu cursor=%ld,%ld\n",
			BackgroundWindow_GetModeName(), nForegroundPid, GetCurrentProcessId(), cursor.x, cursor.y);
	}
}

bool BackgroundMode_SuppressesMessageBoxes()
{
	return BackgroundMode_IsEnabled() || CommandLine_HasRawParm(GetCommandLineA(), NO_MESSAGEBOX_PARM);
}

void BackgroundMode_Init()
{
	const bool bEnabled = BackgroundMode_IsEnabled();

	if (!BackgroundMode_SuppressesMessageBoxes())
		return;

	g_bSdkNoMessageBox = true;
	HookSys::ProcessModule("user32.dll");

	if (bEnabled)
	{
		HookSys::ProcessModule("kernel32.dll");
		HookSys::ProcessModule("winmm.dll");
	}

	if (!bEnabled)
		return;

	// Registered only in this mode. The command object is handed to the cvar
	// system, which keeps it until the process ends.
	new ConCommand("r1d_background_selftest", BackgroundMode_SelfTest_f,
		"Background mode self test: messagebox | crash | status | hooks", FCVAR_NONE);

	Msg(eDLL_T::COMMON, "Background mode on: windows %s and never take focus, input ignored, fps cap %g, sound %s\n",
		!strcmp(BackgroundWindow_GetModeName(), "minimized") ? "start minimized" : "parked off-screen",
		BackgroundMode_GetFpsCap(), BackgroundMode_SoundEnabled() ? "on" : "off");
}
