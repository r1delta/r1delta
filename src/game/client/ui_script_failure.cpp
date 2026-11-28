//=============================================================================//
//
// Purpose: UI script compile error dialog.
//
// When the UI scripts fail to compile, the engine's fatal error path shows
// its prompt in the menus (which do not exist without UI scripts) and
// reloads the UI scripts, which fail again: a black screen that recompiles
// forever. Instead, a blocking message box shows the compile error; Retry
// reloads the UI scripts, Cancel quits. Other fatal script errors keep the
// engine's prompt.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "vscript/vscript.h"
#include "game/client/ui_script_failure.h"

// Window class of the game's main window.
static const char GAME_WINDOW_CLASS[] = "Respawn001";

// Set on the UI VM's thread (the main thread) when a fatal UI compile error
// was reported; consumed by the engine's handler on the same thread.
static bool s_bUICompileErrorPending = false;
static std::string s_svUICompileError;

//-----------------------------------------------------------------------------
// Purpose: records fatal compile errors of the UI scripts
//-----------------------------------------------------------------------------
static void UIScriptFailure_OnScriptError(const ScriptErrorInfo_t& info)
{
	if (info.m_Context != SQCONTEXT::UI || info.m_Type != ScriptErrorType_t::COMPILE || !info.m_bFatal)
		return;

	char szLocation[512];
	snprintf(szLocation, sizeof(szLocation), "%s line %d, column %d: %s",
		info.m_pszSourceFile ? info.m_pszSourceFile : "<unknown>",
		static_cast<int>(info.m_nLine), static_cast<int>(info.m_nColumn),
		info.m_pszMessage ? info.m_pszMessage : "");

	s_svUICompileError = szLocation;
	s_bUICompileErrorPending = true;
}

//-----------------------------------------------------------------------------
// Purpose: the game's main window, when it belongs to this process
//-----------------------------------------------------------------------------
static HWND UIScriptFailure_GetGameWindow()
{
	const HWND hWindow = FindWindowA(GAME_WINDOW_CLASS, nullptr);
	DWORD nProcessId = 0;

	if (hWindow)
		GetWindowThreadProcessId(hWindow, &nProcessId);

	return nProcessId == GetCurrentProcessId() ? hWindow : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: shows the dialog instead of the engine's prompt when the pending
//          fatal error is a UI compile error
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(FatalScriptErrorHandler, "engine.dll + 0x1C8280 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48",
	[](auto& hook) -> void
{
	static double(*const s_pfnPlatFloatTime)() = g_Tier0Dll.GetExportedSymbol("Plat_FloatTime").RCast<double(*)()>();

	const double flPromptTime = *g_pflFatalScriptErrorTime;

	if (!s_bUICompileErrorPending || flPromptTime <= 0.0 || s_pfnPlatFloatTime() <= flPromptTime)
	{
		hook.Original();
		return;
	}

	*g_pflFatalScriptErrorTime = -1.0;
	s_bUICompileErrorPending = false;

	Warning(eDLL_T::UI, "UI scripts failed to load:\n%s\n", s_svUICompileError.c_str());

	char szText[4096];
	_snprintf_s(szText, sizeof(szText), _TRUNCATE,
		"The menu (UI) scripts failed to load, so the game cannot show its menus.\n\n"
		"%s\n\n"
		"Fix the script, then press Retry to reload the UI scripts.\n"
		"Press Cancel to quit to the desktop.",
		s_svUICompileError.c_str());

	const int nChoice = MessageBoxA(UIScriptFailure_GetGameWindow(), szText, "R1Delta - UI script error",
		MB_RETRYCANCEL | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);

	Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, nChoice == IDRETRY ? "uiscript_reset\n" : "quit\n");
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("engine.dll", VUIScriptFailureBindings, [](CModule&)
{
	g_pflFatalScriptErrorTime = g_EngineDll.Offset(0x22FB428).RCast<double*>();
	LogVarAdr("g_flFatalScriptErrorTime", g_pflFatalScriptErrorTime);
});

ON_DLL_LOAD_CLIENT("engine.dll", VUIScriptFailurePatches, [](CModule&)
{
	SQVM_AddErrorCallback(&UIScriptFailure_OnScriptError);
});
