//=============================================================================//
//
// Purpose: Opens the script main menu from the client's front screen.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/client/portal2/gameui/portal2/basemodpanel.h"
#include "game/client/videooptions.h"

static int64(*CBaseModPanel__OpenFrontScreen)(BaseModUI::CBaseModPanel* thisptr, bool bUnknown);
static void(*CBaseModPanel__PostChildPaint)(BaseModUI::CBaseModPanel* thisptr);
static void(*v_OnDisconnectMsgBoxOk)();
static void(*v_UIScript_Reset)(void* pCmd);
static void** g_ppScriptMenusConVar;
static const bool* g_pbInScriptMenuTransition;
static void** g_ppClientEngineClient;
static void** g_ppClientEngineVGui;
static void** g_ppBaseModPanel;
static const bool* g_pbUIScriptInitialized;

// Offset of the integer value in the client's ConVar.
constexpr size_t CLIENT_CONVAR_INT_VALUE_OFFSET = 0x64;

// Native interface vtable slots verified in engine.dll / client.dll:
//   IVEngineClient::IsConnected (m_nSignonState >= 2) at +0x408 (1032)
//   IEngineVGui::ActivateGameUI at +0x20 (32)
constexpr size_t ENGINECLIENT_IS_CONNECTED_SLOT = 1032 / sizeof(void*);
constexpr size_t ENGINEVGUI_ACTIVATE_GAMEUI_SLOT = 32 / sizeof(void*);

// Native CBaseModPanel fields used by the disconnect fade and UI activation;
// checked in client.dll+0x3F6FE3, +0x3F8640, +0x3F8D60, +0x3FB5BE, +0x3FB734.
constexpr size_t BASEMODPANEL_BKG_MOVIE_ENABLED_OFFSET = 0x2DE;
constexpr size_t BASEMODPANEL_FADE_START_TIME_OFFSET = 0x608;
constexpr size_t BASEMODPANEL_BKG_IMAGE_ID_OFFSET = 0x614;
constexpr size_t BASEMODPANEL_CURRENT_IMAGE_ID_OFFSET = 0x61C;
constexpr size_t BASEMODPANEL_ACTIVATION_DELAY_OFFSET = 0x620;
constexpr size_t BASEMODPANEL_LEVEL_LOADING_OFFSET = 0x628;

static bool BaseModPanel_IsScriptMenusEnabled()
{
	if (!g_ppScriptMenusConVar || !*g_ppScriptMenusConVar)
		return false;

	return CMemory(*g_ppScriptMenusConVar).Offset(CLIENT_CONVAR_INT_VALUE_OFFSET).GetValue<int>() != 0;
}

static bool BaseModPanel_IsClientConnected()
{
	if (!g_ppClientEngineClient || !*g_ppClientEngineClient)
		return false;

	void* const pEngine = *g_ppClientEngineClient;
	void** const pVt = *reinterpret_cast<void***>(pEngine);
	if (!pVt || !pVt[ENGINECLIENT_IS_CONNECTED_SLOT])
		return false;

	using IsConnected_t = bool(*)(void*);
	return reinterpret_cast<IsConnected_t>(pVt[ENGINECLIENT_IS_CONNECTED_SLOT])(pEngine);
}

static void BaseModPanel_ActivateGameUI()
{
	if (!g_ppClientEngineVGui || !*g_ppClientEngineVGui)
		return;

	void* const pEngineVGui = *g_ppClientEngineVGui;
	void** const pVt = *reinterpret_cast<void***>(pEngineVGui);
	if (!pVt || !pVt[ENGINEVGUI_ACTIVATE_GAMEUI_SLOT])
		return;

	using ActivateGameUI_t = void(*)(void*);
	reinterpret_cast<ActivateGameUI_t>(pVt[ENGINEVGUI_ACTIVATE_GAMEUI_SLOT])(pEngineVGui);
}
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
	if (BaseModPanel_IsScriptMenusEnabled() && !*g_pbInScriptMenuTransition)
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

//-----------------------------------------------------------------------------
// Purpose: OnLevelLoadingFinished installs this OK callback on the
//          "Disconnected from Server" GenericConfirmation dialog. TFO inlined
//          CGameUI::OnGameUIHidden() here to hide CBaseModPanel and reveal its
//          Coherent lobby. With script menus enabled, CBaseModPanel parents
//          MainMenu, so hiding it while disconnected leaves a black screen
//          until ActivateGameUI() (e.g. toggleconsole) makes it visible again.
//-----------------------------------------------------------------------------
static void BaseModPanel_OnDisconnectMsgBoxOk()
{
	if (BaseModPanel_IsScriptMenusEnabled() && !BaseModPanel_IsClientConnected())
	{
		BaseModPanel_ActivateGameUI();
		return;
	}

	v_OnDisconnectMsgBoxOk();
}

//-----------------------------------------------------------------------------
// Purpose: uiscript_reset deletes all ScriptMenu children of CBaseModPanel,
//          recreates the UI VM (which calls HideGameUI and leaves every menu
//          hidden), and only runs UICodeCallback_LevelInit when connected.
//          When run while disconnected (e.g. unloading/toggling a mod in
//          menu_addons.nut, FastDL script reload, or UI script retry), no menu
//          opens until ActivateGameUI() (e.g. toggleconsole) fires
//          OpenFrontScreen -> UICodeCallback_ActivateMenus.
//-----------------------------------------------------------------------------
static void UIScript_Reset_Hook(void* pCmd)
{
	VideoOptions_OnBeforeUIScriptReset();
	v_UIScript_Reset(pCmd);
	VideoOptions_OnAfterUIScriptReset();
	if (!BaseModPanel_IsScriptMenusEnabled() || BaseModPanel_IsClientConnected())
		return;

	if (!g_pbUIScriptInitialized || !*g_pbUIScriptInitialized)
		return;

	if (!g_ppBaseModPanel || !*g_ppBaseModPanel)
		return;

	const byte* const pPanel = reinterpret_cast<const byte*>(*g_ppBaseModPanel);
	const int nActivationDelay = *reinterpret_cast<const int*>(pPanel + BASEMODPANEL_ACTIVATION_DELAY_OFFSET);
	const bool bLevelLoading = *reinterpret_cast<const bool*>(pPanel + BASEMODPANEL_LEVEL_LOADING_OFFSET);
	if (nActivationDelay != 0 || bLevelLoading)
		return;

	BaseModPanel_ActivateGameUI();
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
	g_ppClientEngineClient = g_ClientDll.Offset(0xC702D8).RCast<void**>();
	g_ppClientEngineVGui = g_ClientDll.Offset(0xC70390).RCast<void**>();
	g_ppBaseModPanel = g_ClientDll.Offset(0xC77BF0).RCast<void**>();
	g_pbUIScriptInitialized = g_ClientDll.Offset(0xC73D22).RCast<const bool*>();
	LogVarAdr("g_ppScriptMenusConVar", g_ppScriptMenusConVar);
	LogVarAdr("g_pbInScriptMenuTransition", g_pbInScriptMenuTransition);
	LogVarAdr("g_ppClientEngineClient", g_ppClientEngineClient);
	LogVarAdr("g_ppClientEngineVGui", g_ppClientEngineVGui);
	LogVarAdr("g_ppBaseModPanel", g_ppBaseModPanel);
	LogVarAdr("g_pbUIScriptInitialized", g_pbUIScriptInitialized);
});

DECLARE_HOOK(VBaseModPanel_CBaseModPanel__OpenFrontScreen, "client.dll + 0x3F89A0 : 48 8B C4 88 50 10 57 41 56 41 57 48 83 EC 50", &CBaseModPanel__OpenFrontScreen, &BaseModUI::CBaseModPanel::OpenFrontScreen);
DECLARE_HOOK(VBaseModPanel_CBaseModPanel__PostChildPaint, "client.dll + 0x3FB680 : 40 53 56 57 41 57 48 81 EC 98 00 00 00 80 B9 28 06 00 00 00",
	&CBaseModPanel__PostChildPaint, static_cast<decltype(CBaseModPanel__PostChildPaint)>(&BaseModUI::CBaseModPanel::PostChildPaint));
DECLARE_HOOK(VBaseModPanel_OnDisconnectMsgBoxOk, "client.dll + 0x3F9170 : 40 53 48 83 EC 20 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 90 68 02 00 00 84 C0",
	&v_OnDisconnectMsgBoxOk, &BaseModPanel_OnDisconnectMsgBoxOk);
DECLARE_HOOK(VBaseModPanel_UIScript_Reset, "client.dll + 0x362FD0 : 48 8B C4 55 48 83 EC 60 48 8B 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 89",
	&v_UIScript_Reset, &UIScript_Reset_Hook);
