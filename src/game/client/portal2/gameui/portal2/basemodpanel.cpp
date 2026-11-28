//=============================================================================//
//
// Purpose: Opens the script main menu from the client's front screen.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/client/portal2/gameui/portal2/basemodpanel.h"

static int64(*CBaseModPanel__OpenFrontScreen)(BaseModUI::CBaseModPanel* thisptr, bool bUnknown);
static void(*CBaseModPanel__PostChildPaint)(BaseModUI::CBaseModPanel* thisptr);
static void** g_ppScriptMenusConVar;
static const bool* g_pbInScriptMenuTransition;

// Offset of the integer value in the client's ConVar.
constexpr size_t CLIENT_CONVAR_INT_VALUE_OFFSET = 0x64;

// Native CBaseModPanel fields used by the disconnect fade; checked in
// client.dll+0x3F6FE3, +0x3FB5BE and +0x3FB734.
constexpr size_t BASEMODPANEL_BKG_MOVIE_ENABLED_OFFSET = 0x2DE;
constexpr size_t BASEMODPANEL_FADE_START_TIME_OFFSET = 0x608;
constexpr size_t BASEMODPANEL_BKG_IMAGE_ID_OFFSET = 0x614;
constexpr size_t BASEMODPANEL_CURRENT_IMAGE_ID_OFFSET = 0x61C;

//-----------------------------------------------------------------------------
// Purpose: the client shows its Coherent lobby as front screen and no longer
//          tells the UI script to activate its menus. The script callback
//          'UICodeCallback_ActivateMenus' is fired here when script menus are
//          enabled. It is skipped during a script menu transition: opening a
//          menu activates its panel, which reaches this function, and the
//          callback itself closes dialogs and returns to the main menu. A
//          script without the callback leaves the front screen to code.
//-----------------------------------------------------------------------------
int64 BaseModUI::CBaseModPanel::OpenFrontScreen(bool bUnknown)
{
	const CMemory scriptMenusConVar(*g_ppScriptMenusConVar);
	const bool bScriptMenus = scriptMenusConVar.Offset(CLIENT_CONVAR_INT_VALUE_OFFSET).GetValue<int>() != 0;

	if (bScriptMenus && !*g_pbInScriptMenuTransition)
		Script_CallRootFunction(SQCONTEXT::UI, "UICodeCallback_ActivateMenus");

	return CBaseModPanel__OpenFrontScreen(this, bUnknown);
}

//-----------------------------------------------------------------------------
// Purpose: disabled menu movies skip PaintBackground's fade timer update.
//          Clear that dormant fade instead of leaving an opaque disconnect
//          overlay over MainMenu and MatSystemTopPanel indefinitely.
//-----------------------------------------------------------------------------
void BaseModUI::CBaseModPanel::PostChildPaint(CBaseModPanel* const pPanel)
{
	byte* const pNativePanel = reinterpret_cast<byte*>(pPanel);
	const bool bMovieEnabled = *reinterpret_cast<const bool*>(pNativePanel + BASEMODPANEL_BKG_MOVIE_ENABLED_OFFSET);
	float& flFadeStart = *reinterpret_cast<float*>(pNativePanel + BASEMODPANEL_FADE_START_TIME_OFFSET);
	const int nBkgImageId = *reinterpret_cast<const int*>(pNativePanel + BASEMODPANEL_BKG_IMAGE_ID_OFFSET);
	const int nCurrentImageId = *reinterpret_cast<const int*>(pNativePanel + BASEMODPANEL_CURRENT_IMAGE_ID_OFFSET);

	if (!bMovieEnabled && flFadeStart == 0.0f && nCurrentImageId != nBkgImageId)
		flFadeStart = -1.0f;

	CBaseModPanel__PostChildPaint(pPanel);
}

ON_DLL_LOAD_CLIENT("client.dll", VBaseModPanelMoviePatches, [](CModule&)
{
	// TFO disables background movies for its 3D/Coherent lobby. Restore the
	// constructor's default and prevent ELS_LOGIN from disabling it again.
	// -nomenuvid and script toggles still work; the store did not affect EFLAGS.
	Module_CheckedRVA(g_ClientDll, 0x3F6FE3, "C6 86 DE 02 00 00 00 48 8D 86 F0 03 00 00")
		.Offset(6).Patch({ 0x01 });
	Module_CheckedRVA(g_ClientDll, 0x299134, "48 8B 05 B5 EA 9D 00 C6 80 DE 02 00 00 00 75 13")
		.Offset(7).Patch({ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
});

ON_DLL_LOAD_CLIENT("client.dll", VBaseModPanelBindings, [](CModule&)
{
	g_ppScriptMenusConVar = g_ClientDll.Offset(0xB8E300).RCast<void**>();
	g_pbInScriptMenuTransition = g_ClientDll.Offset(0xC73D23).RCast<const bool*>();
	LogVarAdr("g_ppScriptMenusConVar", g_ppScriptMenusConVar);
	LogVarAdr("g_pbInScriptMenuTransition", g_pbInScriptMenuTransition);
});

DECLARE_HOOK(VBaseModPanel_CBaseModPanel__OpenFrontScreen, "client.dll + 0x3F89A0 : 48 8B C4 88 50 10 57 41 56 41 57 48 83 EC 50", &CBaseModPanel__OpenFrontScreen, &BaseModUI::CBaseModPanel::OpenFrontScreen);
DECLARE_HOOK(VBaseModPanel_CBaseModPanel__PostChildPaint, "client.dll + 0x3FB680 : 40 53 56 57 41 57 48 81 EC 98 00 00 00 80 B9 28 06 00 00 00",
	&CBaseModPanel__PostChildPaint, static_cast<decltype(CBaseModPanel__PostChildPaint)>(&BaseModUI::CBaseModPanel::PostChildPaint));
