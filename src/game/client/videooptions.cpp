//=============================================================================//
//
// Purpose: Video options menu.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/videooptions.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "tier1/convar.h"

namespace
{
constexpr size_t kSurfaceGetScreenSizeOffset = 0x198;         // +408: ISurface::GetScreenSize(int&, int&)
constexpr size_t kSurfaceOnScreenSizeChangedOffset = 0x3E0;   // +992: ISurface::OnScreenSizeChanged(int, int)
constexpr size_t kClientOnScreenSizeChangedOffset = 0x2A8;    // +680: IBaseClientDLL::OnScreenSizeChanged(int, int)
constexpr size_t kPanelSetPosOffset = 0x10;                   // +16:  IPanel::SetPos(VPANEL, int, int)
constexpr size_t kPanelSetSizeOffset = 0x20;                  // +32:  IPanel::SetSize(VPANEL, int, int)

static ConVar r1d_reschange_suppress_loadout("r1d_reschange_suppress_loadout", "0",
	FCVAR_CLIENTDLL,
	"Internal flag suppressing in-game loadout menus during an in-game uiscript_reset.");
static bool VideoOptions_GetSurfaceScreenSize(void* pSurface, int& nWide, int& nTall)
{
	if (!pSurface)
		return false;

	using GetScreenSizeFn = void(*)(void*, int*, int*);
	const auto pfn = *reinterpret_cast<GetScreenSizeFn*>(*reinterpret_cast<uintptr_t*>(pSurface) + kSurfaceGetScreenSizeOffset);
	nWide = 0;
	nTall = 0;
	pfn(pSurface, &nWide, &nTall);
	return nWide > 0 && nTall > 0;
}

static void VideoOptions_SyncBaseModPanelSize(int nWide, int nTall)
{
	if (nWide <= 0 || nTall <= 0)
		return;
	if (!g_ppClientBaseModPanel || !*g_ppClientBaseModPanel)
		return;
	if (!g_ppClientVGuiPanel || !*g_ppClientVGuiPanel)
		return;

	void* const pBaseModPanel = *g_ppClientBaseModPanel;
	void* const pVGuiPanel = *g_ppClientVGuiPanel;

	using GetVPanelFn = uint64_t(*)(void*);
	using SetPosFn = void(*)(void*, uint64_t, int, int);
	using SetSizeFn = void(*)(void*, uint64_t, int, int);

	const auto pfnGetVPanel = *reinterpret_cast<GetVPanelFn*>(*reinterpret_cast<uintptr_t*>(pBaseModPanel));
	const uint64_t hVPanel = pfnGetVPanel(pBaseModPanel);
	if (!hVPanel)
		return;

	const uintptr_t nVGuiPanelVtable = *reinterpret_cast<uintptr_t*>(pVGuiPanel);
	const auto pfnSetPos = *reinterpret_cast<SetPosFn*>(nVGuiPanelVtable + kPanelSetPosOffset);
	const auto pfnSetSize = *reinterpret_cast<SetSizeFn*>(nVGuiPanelVtable + kPanelSetSizeOffset);

	pfnSetPos(pVGuiPanel, hVPanel, 0, 0);
	pfnSetSize(pVGuiPanel, hVPanel, nWide, nTall);
}

constexpr size_t kSchemeManagerSchemesOffset = 0x08;
constexpr size_t kSchemeManagerCountOffset = 0x20;
constexpr size_t kSchemeFontScreenWideOffset = 208;
constexpr size_t kSchemeFontScreenTallOffset = 212;
}

// Hook CSchemeManager::ReloadSchemes (vgui2.dll + 0xB5B0).
// CMatSystemSurface::OnScreenSizeChanged calls ClearAllFonts() (destroying all FontManager
// CWin32Font entries) and then ReloadSchemes(). CScheme::Shutdown does not clear each scheme's
// cached m_nFontScreenWide/Tall (+208/+212), so when a second OnScreenSizeChanged runs after
// root panels finish resizing, CScheme::ReloadFonts skips recreating every font and leaves all
// scheme text invisible. Clear +208/+212 before reload so all fonts rebuild at exact new size.
DECLARE_HOOK(VVideoOptions_CSchemeManager__ReloadSchemes_Hook,
	"vgui2.dll + 0xB5B0 : 48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20 4C 63 71 20 BD 01",
	[](auto& hook, void* pSchemeManager) -> void
{
	if (pSchemeManager)
	{
		const int nCount = *reinterpret_cast<const int*>(
			static_cast<const uint8*>(pSchemeManager) + kSchemeManagerCountOffset);
		uint8** const ppSchemes = *reinterpret_cast<uint8***>(
			static_cast<uint8*>(pSchemeManager) + kSchemeManagerSchemesOffset);
		if (ppSchemes && nCount > 1 && nCount < 256)
		{
			for (int i = 1; i < nCount; ++i)
			{
				if (uint8* const pScheme = ppSchemes[i])
				{
					*reinterpret_cast<int*>(pScheme + kSchemeFontScreenWideOffset) = 0;
					*reinterpret_cast<int*>(pScheme + kSchemeFontScreenTallOffset) = 0;
				}
			}
		}
	}

	hook.Original(pSchemeManager);
}, [] { return !IsDedicated(); });
// Hook CVideoMode::SetMode (engine.dll + 0x1CBF60).
// After UpdateConfig + SetWindowPos complete, the final backbuffer dimensions may have changed
// (especially when SetWindowPos fires a trailing WM_SIZE or after in-game resize is unlocked).
// Moreover, stock CMatSystemSurface::OnScreenSizeChanged reloads schemes BEFORE DispatchMessages
// and BEFORE CHLClient::OnScreenSizeChanged resize root/sizing panels. Re-sync CBaseModPanel,
// ClientRootPanel, and VGUI schemes/fonts at the finalized dimensions, then queue HUD/UI reload.
DECLARE_HOOK(VVideoOptions_CVideoMode__SetMode_Hook,
	"engine.dll + 0x1CBF60 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 74 24 20 55 48 8D 6C",
	[](auto& hook, void* pThis, int nWidth, int nHeight, bool bWindowed, bool bNoWindowBorder) -> bool
{
	void* const pSurface = g_ppEngineMatSystemSurface ? *g_ppEngineMatSystemSurface : nullptr;
	int nOldWide = 0;
	int nOldTall = 0;
	const bool bHadOldSize = VideoOptions_GetSurfaceScreenSize(pSurface, nOldWide, nOldTall);

	const bool bResult = hook.Original(pThis, nWidth, nHeight, bWindowed, bNoWindowBorder);

	void* const pSurfaceAfter = g_ppEngineMatSystemSurface ? *g_ppEngineMatSystemSurface : nullptr;
	void* const pClientDLL = g_ppEngineClientDLL ? *g_ppEngineClientDLL : nullptr;
	int nNewWide = 0;
	int nNewTall = 0;

	if (bHadOldSize && pClientDLL &&
		VideoOptions_GetSurfaceScreenSize(pSurfaceAfter, nNewWide, nNewTall) &&
		(nNewWide != nOldWide || nNewTall != nOldTall))
	{
		// 1. Update CBaseModPanel and ClientRootPanel to the final backbuffer dimensions BEFORE
		//    reloading VGUI schemes/fonts so any sizing-panel scheme computes fonts at the new size.
		VideoOptions_SyncBaseModPanelSize(nNewWide, nNewTall);

		using OnScreenSizeChangedFn = void(*)(void*, int, int);
		const auto pfnClientOnScreenSizeChanged = *reinterpret_cast<OnScreenSizeChangedFn*>(
			*reinterpret_cast<uintptr_t*>(pClientDLL) + kClientOnScreenSizeChangedOffset);
		pfnClientOnScreenSizeChanged(pClientDLL, nOldWide, nOldTall);

		// 2. Re-run CMatSystemSurface::OnScreenSizeChanged with (nOldWide, nOldTall) now that
		//    CBaseModPanel and ClientRootPanel have been resized to the final backbuffer size.
		//    VVideoOptions_CSchemeManager__ReloadSchemes_Hook clears each scheme's cached font
		//    screen size so every scheme rebuilds its fonts at exact final dimensions.
		//    Do NOT run hud_reloadscheme: it resets scripted HUD elements back to placeholders.
		const auto pfnSurfaceOnScreenSizeChanged = *reinterpret_cast<OnScreenSizeChangedFn*>(
			*reinterpret_cast<uintptr_t*>(pSurfaceAfter) + kSurfaceOnScreenSizeChangedOffset);
		pfnSurfaceOnScreenSizeChanged(pSurfaceAfter, nOldWide, nOldTall);
	}

	return bResult;
}, [] { return !IsDedicated(); });

// Called around VBaseModPanel_UIScript_Reset (client.dll + 0x362FD0) to guarantee CBaseModPanel
// matches the current backbuffer dimensions before ScriptMenus recreate, and to suppress
// match-start loadout menus (BurnCards/Titan/Pilot) when uiscript_reset runs while in a match.
void VideoOptions_OnBeforeUIScriptReset()
{
	void* const pSurface = g_ppClientVGuiSurface ? *g_ppClientVGuiSurface : nullptr;
	int nWide = 0;
	int nTall = 0;
	if (VideoOptions_GetSurfaceScreenSize(pSurface, nWide, nTall))
		VideoOptions_SyncBaseModPanelSize(nWide, nTall);

	r1d_reschange_suppress_loadout.SetValue(1);
}

void VideoOptions_OnAfterUIScriptReset()
{
	r1d_reschange_suppress_loadout.SetValue(0);
}

ON_DLL_LOAD_CLIENT("engine.dll", VVideoOptionsEngineBindings, [](CModule&)
{
	g_ppEngineMatSystemSurface = g_EngineDll.Offset(0x22FB6E8).RCast<void**>();
	g_ppEngineClientDLL = g_EngineDll.Offset(0x1ED9178).RCast<void**>();
	LogVarAdr("g_ppEngineMatSystemSurface", g_ppEngineMatSystemSurface);
	LogVarAdr("g_ppEngineClientDLL", g_ppEngineClientDLL);
});

ON_DLL_LOAD_CLIENT("client.dll", VVideoOptionsBindings, [](CModule&)
{
	g_pVideoOptionsApplyModelDetail = Module_CheckedRVA(g_ClientDll, 0x4BC9C9, "48 8B 87 18 04 00 00 8B 88 6C 04 00 00 85 C9 75 0A");
	LogVarAdr("CVideoOptionsMenu::Apply model detail", g_pVideoOptionsApplyModelDetail);
	g_ppClientBaseModPanel = g_ClientDll.Offset(0xC77BF0).RCast<void**>();
	g_ppClientVGuiPanel = g_ClientDll.Offset(0xC7CEF8).RCast<void**>();
	g_ppClientVGuiSurface = g_ClientDll.Offset(0xC7CF00).RCast<void**>();
	LogVarAdr("g_ppClientBaseModPanel", g_ppClientBaseModPanel);
	LogVarAdr("g_ppClientVGuiPanel", g_ppClientVGuiPanel);
	LogVarAdr("g_ppClientVGuiSurface", g_ppClientVGuiSurface);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VVideoOptionsPatches, VVideoOptionsBindings, [](CModule&)
{
	// Applying the video options set r_lod_switch_scale to the model detail
	// switch's 0.6, 0.8 or 1.0 and replaced R1Delta's 5 from
	// cfg/autoexec_delta.cfg (or a value of autoexec_user.cfg) until the
	// next start. 'mov rax, [rdi+418h]' becomes 'jmp short' to the end of
	// that block (0x4BCA36), so the configured value stays; the other video
	// options are applied as before. docs/RENDER_PARITY.md, "mp_colony bushes".
	g_pVideoOptionsApplyModelDetail.Patch({ 0xEB, 0x6B }); // mov rax, [rdi+418h] -> jmp short +0x6B
});
