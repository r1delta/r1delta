//=============================================================================//
//
// Purpose: Window, focus, cursor and input API hooks of the background test
//          mode.
//
// -----------------------------------------------------------------------------
// The game windows of automated runs must not disturb the person using the
// machine. The window is created and kept at (-32000,-32000), the position
// Windows gives a minimized window, shown without activation, never topmost,
// and nothing the game does can move focus, capture or the cursor.
//=============================================================================//
#include "core/stdafx.h"
#include "windows/background_hooks.h"
#include "windows/background_window.h"
#include "windows/background_mode.h"

// Parking spot of the window. No monitor ever shows it; it keeps its full size
// so it renders and can be captured.
constexpr int BACKGROUND_OFFSCREEN_COORDINATE = -32000;

enum class BackgroundWindowMode_t
{
	// Windows stay full size at the off-screen position (default).
	OFFSCREEN,

	// Every shown window is minimized and inactive. It works after start-up;
	// creating the window already minimized crashes graphics initialization,
	// so only the show command is mapped, never the creation style. A
	// minimized window has a 0x0 client area.
	MINIMIZED,
};

static BackgroundWindowMode_t s_WindowMode = BackgroundWindowMode_t::OFFSCREEN;

typedef BOOL(WINAPI* IShowWindow)(HWND, int);
typedef BOOL(WINAPI* ISetWindowPos)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL(WINAPI* IMoveWindow)(HWND, int, int, int, int, BOOL);
typedef BOOL(WINAPI* ISetWindowPlacement)(HWND, const WINDOWPLACEMENT*);
typedef BOOL(WINAPI* ISetForegroundWindow)(HWND);
typedef BOOL(WINAPI* IBringWindowToTop)(HWND);
typedef HWND(WINAPI* ISetActiveWindow)(HWND);
typedef HWND(WINAPI* ISetFocus)(HWND);
typedef void(WINAPI* ISwitchToThisWindow)(HWND, BOOL);
typedef BOOL(WINAPI* IFlashWindow)(HWND, BOOL);
typedef BOOL(WINAPI* IFlashWindowEx)(PFLASHWINFO);
typedef BOOL(WINAPI* IClipCursor)(const RECT*);
typedef BOOL(WINAPI* ISetCursorPos)(int, int);
typedef HWND(WINAPI* ISetCapture)(HWND);
typedef void(WINAPI* IMouseEvent)(DWORD, DWORD, DWORD, DWORD, ULONG_PTR);
typedef UINT(WINAPI* ISendInput)(UINT, LPINPUT, int);
typedef BOOL(WINAPI* IRegisterRawInputDevices)(PCRAWINPUTDEVICE, UINT, UINT);
typedef HWND(WINAPI* ICreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef HWND(WINAPI* ICreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef LONG_PTR(WINAPI* ISetWindowLongPtr)(HWND, int, LONG_PTR);
typedef LONG(WINAPI* ISetWindowLong)(HWND, int, LONG);

static IShowWindow              VShowWindow              = nullptr;
static IShowWindow              VShowWindowAsync         = nullptr;
static ISetWindowPos            VSetWindowPos            = nullptr;
static IMoveWindow              VMoveWindow              = nullptr;
static ISetWindowPlacement      VSetWindowPlacement      = nullptr;
static ISetForegroundWindow     VSetForegroundWindow     = nullptr;
static IBringWindowToTop        VBringWindowToTop        = nullptr;
static ISetActiveWindow         VSetActiveWindow         = nullptr;
static ISetFocus                VSetFocus                = nullptr;
static ISwitchToThisWindow      VSwitchToThisWindow      = nullptr;
static IFlashWindow             VFlashWindow             = nullptr;
static IFlashWindowEx           VFlashWindowEx           = nullptr;
static IClipCursor              VClipCursor              = nullptr;
static ISetCursorPos            VSetCursorPos            = nullptr;
static ISetCapture              VSetCapture              = nullptr;
static IMouseEvent              VMouseEvent              = nullptr;
static ISendInput               VSendInput               = nullptr;
static IRegisterRawInputDevices VRegisterRawInputDevices = nullptr;
static ICreateWindowExA         VCreateWindowExA         = nullptr;
static ICreateWindowExW         VCreateWindowExW         = nullptr;
static ISetWindowLongPtr        VSetWindowLongPtrA       = nullptr;
static ISetWindowLongPtr        VSetWindowLongPtrW       = nullptr;
static ISetWindowLong           VSetWindowLongA          = nullptr;
static ISetWindowLong           VSetWindowLongW          = nullptr;

//-----------------------------------------------------------------------------
// Purpose: true for a window that is not a child window
//-----------------------------------------------------------------------------
static bool BackgroundWindow_IsTopLevel(const HWND hWnd)
{
	if (!hWnd || !IsWindow(hWnd))
		return false;

	return (GetWindowLongPtrW(hWnd, GWL_STYLE) & WS_CHILD) == 0;
}

//-----------------------------------------------------------------------------
// Purpose: maps a show command to one that does not activate the window;
//          SW_HIDE passes through
//-----------------------------------------------------------------------------
static int BackgroundWindow_MapShowCommand(const int nCommand)
{
	if (nCommand == SW_HIDE)
		return nCommand;

	return s_WindowMode == BackgroundWindowMode_t::MINIMIZED ? SW_SHOWMINNOACTIVE : SW_SHOWNOACTIVATE;
}

static DWORD BackgroundWindow_NoActivateExStyle(const DWORD nExStyle)
{
	return (nExStyle | WS_EX_NOACTIVATE) & ~static_cast<DWORD>(WS_EX_TOPMOST);
}

//-----------------------------------------------------------------------------
// Purpose: the creation parameters of a top level window: no topmost, no
//          activation, off-screen position
//-----------------------------------------------------------------------------
static void BackgroundWindow_AdjustCreation(DWORD& nExStyle, int& x, int& y, const DWORD nStyle, const HWND hParent)
{
	if (hParent || (nStyle & WS_CHILD))
		return;

	nExStyle = BackgroundWindow_NoActivateExStyle(nExStyle);

	if (s_WindowMode == BackgroundWindowMode_t::OFFSCREEN)
	{
		x = BACKGROUND_OFFSCREEN_COORDINATE;
		y = BACKGROUND_OFFSCREEN_COORDINATE;
	}
}

const char* BackgroundWindow_GetModeName()
{
	return s_WindowMode == BackgroundWindowMode_t::MINIMIZED ? "minimized" : "offscreen";
}

ON_DLL_LOAD("user32.dll", BackgroundWindowBindings, [](CModule&)
{
	if (!BackgroundMode_IsEnabled())
		return;

	char szMode[16] = {};

	if (GetEnvironmentVariableA("R1DELTA_BACKGROUND_WINDOW", szMode, sizeof(szMode)) && _stricmp(szMode, "minimized") == 0)
		s_WindowMode = BackgroundWindowMode_t::MINIMIZED;
});

DECLARE_HOOK(BackgroundWindow_ShowWindow, "user32.dll ! ShowWindow", &VShowWindow, [](HWND hWnd, int nCmdShow) -> BOOL
{
	return VShowWindow(hWnd, BackgroundWindow_IsTopLevel(hWnd) ? BackgroundWindow_MapShowCommand(nCmdShow) : nCmdShow);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_ShowWindowAsync, "user32.dll ! ShowWindowAsync", &VShowWindowAsync, [](HWND hWnd, int nCmdShow) -> BOOL
{
	return VShowWindowAsync(hWnd, BackgroundWindow_IsTopLevel(hWnd) ? BackgroundWindow_MapShowCommand(nCmdShow) : nCmdShow);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowPos, "user32.dll ! SetWindowPos", &VSetWindowPos,
	[](HWND hWnd, HWND hWndInsertAfter, int x, int y, int cx, int cy, UINT uFlags) -> BOOL
{
	if (hWndInsertAfter == HWND_TOPMOST)
		hWndInsertAfter = HWND_NOTOPMOST;

	uFlags |= SWP_NOACTIVATE;

	if (s_WindowMode == BackgroundWindowMode_t::OFFSCREEN && !(uFlags & SWP_NOMOVE) && BackgroundWindow_IsTopLevel(hWnd))
	{
		x = BACKGROUND_OFFSCREEN_COORDINATE;
		y = BACKGROUND_OFFSCREEN_COORDINATE;
	}

	return VSetWindowPos(hWnd, hWndInsertAfter, x, y, cx, cy, uFlags);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_MoveWindow, "user32.dll ! MoveWindow", &VMoveWindow,
	[](HWND hWnd, int x, int y, int nWidth, int nHeight, BOOL bRepaint) -> BOOL
{
	if (s_WindowMode == BackgroundWindowMode_t::OFFSCREEN && BackgroundWindow_IsTopLevel(hWnd))
	{
		x = BACKGROUND_OFFSCREEN_COORDINATE;
		y = BACKGROUND_OFFSCREEN_COORDINATE;
	}

	return VMoveWindow(hWnd, x, y, nWidth, nHeight, bRepaint);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowPlacement, "user32.dll ! SetWindowPlacement", &VSetWindowPlacement,
	[](HWND hWnd, const WINDOWPLACEMENT* lpwndpl) -> BOOL
{
	if (!lpwndpl || lpwndpl->length != sizeof(WINDOWPLACEMENT) || !BackgroundWindow_IsTopLevel(hWnd))
		return VSetWindowPlacement(hWnd, lpwndpl);

	WINDOWPLACEMENT placement = *lpwndpl;
	placement.showCmd = static_cast<UINT>(BackgroundWindow_MapShowCommand(static_cast<int>(placement.showCmd)));

	if (s_WindowMode == BackgroundWindowMode_t::OFFSCREEN)
	{
		const LONG nWidth = placement.rcNormalPosition.right - placement.rcNormalPosition.left;
		const LONG nHeight = placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;

		placement.rcNormalPosition = { BACKGROUND_OFFSCREEN_COORDINATE, BACKGROUND_OFFSCREEN_COORDINATE,
			BACKGROUND_OFFSCREEN_COORDINATE + nWidth, BACKGROUND_OFFSCREEN_COORDINATE + nHeight };
	}

	return VSetWindowPlacement(hWnd, &placement);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetForegroundWindow, "user32.dll ! SetForegroundWindow", &VSetForegroundWindow,
	[](HWND) -> BOOL { return TRUE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_BringWindowToTop, "user32.dll ! BringWindowToTop", &VBringWindowToTop,
	[](HWND) -> BOOL { return TRUE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetActiveWindow, "user32.dll ! SetActiveWindow", &VSetActiveWindow,
	[](HWND) -> HWND { return GetActiveWindow(); }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetFocus, "user32.dll ! SetFocus", &VSetFocus,
	[](HWND) -> HWND { return GetFocus(); }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SwitchToThisWindow, "user32.dll ! SwitchToThisWindow", &VSwitchToThisWindow,
	[](HWND, BOOL) -> void {}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_FlashWindow, "user32.dll ! FlashWindow", &VFlashWindow,
	[](HWND, BOOL) -> BOOL { return FALSE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_FlashWindowEx, "user32.dll ! FlashWindowEx", &VFlashWindowEx,
	[](PFLASHWINFO) -> BOOL { return FALSE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_ClipCursor, "user32.dll ! ClipCursor", &VClipCursor,
	[](const RECT*) -> BOOL { return TRUE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetCursorPos, "user32.dll ! SetCursorPos", &VSetCursorPos,
	[](int, int) -> BOOL { return TRUE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetCapture, "user32.dll ! SetCapture", &VSetCapture,
	[](HWND) -> HWND { return GetCapture(); }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_mouse_event, "user32.dll ! mouse_event", &VMouseEvent,
	[](DWORD, DWORD, DWORD, DWORD, ULONG_PTR) -> void {}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SendInput, "user32.dll ! SendInput", &VSendInput, [](UINT, LPINPUT, int) -> UINT
{
	SetLastError(ERROR_ACCESS_DENIED);
	return 0;
}, [] { return BackgroundMode_IsEnabled(); });
// Report success without registering raw input, so WM_INPUT cannot bypass focus.
DECLARE_HOOK(BackgroundWindow_RegisterRawInputDevices, "user32.dll ! RegisterRawInputDevices", &VRegisterRawInputDevices,
	[](PCRAWINPUTDEVICE, UINT, UINT) -> BOOL { return TRUE; }, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_CreateWindowExA, "user32.dll ! CreateWindowExA", &VCreateWindowExA,
	[](DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
		int x, int y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam) -> HWND
{
	BackgroundWindow_AdjustCreation(dwExStyle, x, y, dwStyle, hWndParent);
	return VCreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, x, y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_CreateWindowExW, "user32.dll ! CreateWindowExW", &VCreateWindowExW,
	[](DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
		int x, int y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam) -> HWND
{
	BackgroundWindow_AdjustCreation(dwExStyle, x, y, dwStyle, hWndParent);
	return VCreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle, x, y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowLongPtrA, "user32.dll ! SetWindowLongPtrA", &VSetWindowLongPtrA,
	[](HWND hWnd, int nIndex, LONG_PTR dwNewLong) -> LONG_PTR
{
	if (nIndex == GWL_EXSTYLE)
		dwNewLong = static_cast<LONG_PTR>(BackgroundWindow_NoActivateExStyle(static_cast<DWORD>(dwNewLong)));

	return VSetWindowLongPtrA(hWnd, nIndex, dwNewLong);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowLongPtrW, "user32.dll ! SetWindowLongPtrW", &VSetWindowLongPtrW,
	[](HWND hWnd, int nIndex, LONG_PTR dwNewLong) -> LONG_PTR
{
	if (nIndex == GWL_EXSTYLE)
		dwNewLong = static_cast<LONG_PTR>(BackgroundWindow_NoActivateExStyle(static_cast<DWORD>(dwNewLong)));

	return VSetWindowLongPtrW(hWnd, nIndex, dwNewLong);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowLongA, "user32.dll ! SetWindowLongA", &VSetWindowLongA,
	[](HWND hWnd, int nIndex, LONG dwNewLong) -> LONG
{
	if (nIndex == GWL_EXSTYLE)
		dwNewLong = static_cast<LONG>(BackgroundWindow_NoActivateExStyle(static_cast<DWORD>(dwNewLong)));

	return VSetWindowLongA(hWnd, nIndex, dwNewLong);
}, [] { return BackgroundMode_IsEnabled(); });
DECLARE_HOOK(BackgroundWindow_SetWindowLongW, "user32.dll ! SetWindowLongW", &VSetWindowLongW,
	[](HWND hWnd, int nIndex, LONG dwNewLong) -> LONG
{
	if (nIndex == GWL_EXSTYLE)
		dwNewLong = static_cast<LONG>(BackgroundWindow_NoActivateExStyle(static_cast<DWORD>(dwNewLong)));

	return VSetWindowLongW(hWnd, nIndex, dwNewLong);
}, [] { return BackgroundMode_IsEnabled(); });
