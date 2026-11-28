//=============================================================================//
//
// Purpose: Real keyboard and mouse input of the background test mode.
//
// -----------------------------------------------------------------------------
// inputsystem.dll reads the keyboard and the mouse only from the messages of
// the game window (it subclasses the window and never polls a device), and
// its controller code from XInput. Dropping the hardware input messages in the
// subclass procedure, before the engine's handler and the input system see
// them, therefore removes every real key, character, mouse move, mouse button
// and mouse wheel event; '-nojoy' (see background_engine.cpp) removes the
// controllers.
//
// Only messages that come from an input device are dropped: the system
// reports their source (GetCurrentInputMessageSource, device type keyboard,
// mouse, touch or pen). Messages another program posts to the window
// (PostMessage, as the e2e harness drives the chat box) have no device and
// pass, as they do in the original's background mode.
//=============================================================================//
#include "core/stdafx.h"
#include "windows/background_mode.h"

// Windows message ranges that carry hardware keyboard and mouse input.
constexpr UINT WM_BACKGROUND_KEY_FIRST   = WM_KEYFIRST;  // WM_KEYDOWN
constexpr UINT WM_BACKGROUND_KEY_LAST    = 0x10F;        // WM_KEYLAST (0x109) plus the IME composition messages
constexpr UINT WM_BACKGROUND_MOUSE_FIRST = WM_MOUSEFIRST; // WM_MOUSEMOVE
constexpr UINT WM_BACKGROUND_MOUSE_LAST  = 0x20E;        // WM_MOUSEHWHEEL

//-----------------------------------------------------------------------------
// Purpose: true for a message that carries a real keyboard or mouse event
//-----------------------------------------------------------------------------
static bool BackgroundInput_IsHardwareMessage(const UINT nMsg)
{
	return (nMsg >= WM_BACKGROUND_KEY_FIRST && nMsg <= WM_BACKGROUND_KEY_LAST)
		|| (nMsg >= WM_BACKGROUND_MOUSE_FIRST && nMsg <= WM_BACKGROUND_MOUSE_LAST)
		|| nMsg == WM_IME_CHAR
		|| nMsg == WM_IME_KEYDOWN
		|| nMsg == WM_IME_KEYUP;
}

//-----------------------------------------------------------------------------
// Purpose: true when the message being processed comes from an input device
//          rather than from a program that posted it
//-----------------------------------------------------------------------------
static bool BackgroundInput_IsFromDevice()
{
	INPUT_MESSAGE_SOURCE source{};

	// Without an answer the message is treated as real input.
	if (!GetCurrentInputMessageSource(&source))
		return true;

	return source.deviceType != IMDT_UNAVAILABLE;
}

//-----------------------------------------------------------------------------
// Purpose: replaces the input system's window procedure; hardware input
//          messages are dropped, everything else takes the normal path
//-----------------------------------------------------------------------------
DECLARE_HOOK(BackgroundInput_WindowProc, "inputsystem.dll + 0x2210 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30",
	[](auto& hook, HWND hWnd, UINT nMsg, WPARAM wParam, LPARAM lParam) -> LRESULT
{
	if (nMsg == WM_INPUT)
	{
		// Nothing registers for raw input in background mode; if one arrives
		// anyway, the system procedure still has to release its data.
		return DefWindowProcW(hWnd, nMsg, wParam, lParam);
	}

	if (BackgroundInput_IsHardwareMessage(nMsg) && BackgroundInput_IsFromDevice())
		return 0;

	return hook.Original(hWnd, nMsg, wParam, lParam);
}, [] { return BackgroundMode_IsEnabled(); });

