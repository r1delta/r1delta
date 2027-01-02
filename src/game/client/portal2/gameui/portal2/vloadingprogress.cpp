//=============================================================================//
// Purpose: Native loading panel status label painting and control setup.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/portal2/gameui/portal2/vloadingprogress.h"
#include "game/client/loadingprogress.h"
#include "localize/localize.h"
#include "vgui_controls/Label.h"

static constexpr ptrdiff_t LOADINGPROGRESS_STORED_LEVEL_OFFSET = 0x6F3;
static char s_szLastLoadingGameMode[256] = "";
static char s_szLastProgressLabelText[256] = "";
static void* s_pLastProgressLabel = nullptr;

// Native VGUI offsets verified in client.dll:
//   g_pVGuiPanel (IPanel*) at client.dll + 0xC7CEF8
//     slot +0x10 SetPos(VPANEL, int, int)
//     slot +0x18 GetPos(VPANEL, int*, int*)
//     slot +0x20 SetSize(VPANEL, int, int)
//     slot +0x28 GetSize(VPANEL, int*, int*)
//   Panel::GetVPanel() at vtable +0x00
//   Panel::InvalidateLayout(bool layoutNow, bool reloadScheme) at vtable +0x228
//   Label::m_iTextAlignment at +0x260 (2 = north-east / right-aligned)
//   Label::m_pTextImage at +0x268 (TextImage::m_iDrawWidth at +0x34, flags at +0x50)
//   Label::m_bWrap at +0x2D6 (726), m_bAutoWideToContents at +0x2D9 (729),
//   Label::m_bAutoWideDirty at +0x2DA (730)
static constexpr ptrdiff_t CLIENT_IPANEL_RVA = 0xC7CEF8;
static constexpr size_t IPANEL_SET_POS_SLOT = 0x10 / sizeof(void*);
static constexpr size_t IPANEL_GET_POS_SLOT = 0x18 / sizeof(void*);
static constexpr size_t IPANEL_SET_SIZE_SLOT = 0x20 / sizeof(void*);
static constexpr size_t IPANEL_GET_SIZE_SLOT = 0x28 / sizeof(void*);
static constexpr size_t IPANEL_SET_SIBLING_PIN_SLOT = 0x228 / sizeof(void*);
static constexpr size_t PANEL_GET_VPANEL_SLOT = 0x00 / sizeof(void*);
static constexpr size_t PANEL_INVALIDATE_LAYOUT_SLOT = 0x228 / sizeof(void*);
static constexpr ptrdiff_t LABEL_TEXT_ALIGNMENT_OFFSET = 0x260;
static constexpr ptrdiff_t LABEL_TEXT_IMAGE_OFFSET = 0x268;
static constexpr ptrdiff_t LABEL_TEXT_INSET_X_OFFSET = 0x290;
static constexpr ptrdiff_t LABEL_WRAP_OFFSET = 0x2D6;
static constexpr ptrdiff_t LABEL_AUTO_WIDE_OFFSET = 0x2D9;
static constexpr ptrdiff_t LABEL_AUTO_WIDE_DIRTY_OFFSET = 0x2DA;
static constexpr ptrdiff_t TEXTIMAGE_DRAW_WIDTH_OFFSET = 0x34;
static constexpr ptrdiff_t TEXTIMAGE_FLAGS_OFFSET = 0x50;
static constexpr uint8 TEXTIMAGE_FLAG_WRAP = 0x02;
static constexpr int LABEL_ALIGN_NORTHEAST = 2;

// LoadingProgress progress bar fields, filled by native ApplySchemeSettings from
// ProgressBarAnchor's position and the LoadingProgress.* scheme values:
//   +0x988 bar x (anchor x), +0x990 NumDots, +0x994 DotGap, +0x998 DotWidth
static constexpr ptrdiff_t LOADINGPROGRESS_BAR_X_OFFSET = 0x988;
static constexpr ptrdiff_t LOADINGPROGRESS_BAR_DOTS_OFFSET = 0x990;
static constexpr ptrdiff_t LOADINGPROGRESS_BAR_GAP_OFFSET = 0x994;
static constexpr ptrdiff_t LOADINGPROGRESS_BAR_WIDTH_OFFSET = 0x998;

static void(*LoadingProgress__PaintBackground)(BaseModUI::LoadingProgress* thisptr);
static void(*LoadingProgress__SetupControlStates)(BaseModUI::LoadingProgress* thisptr, const char* pszLevelName, const char* pszGameMode);

static bool LoadingProgress_IsLobbyLevel(const char* const pszLevelName)
{
	return pszLevelName &&
		(_stricmp(pszLevelName, "mp_lobby") == 0 || _stricmp(pszLevelName, "mp_lobby_02") == 0);
}

static int LoadingProgress_GetPanelWidth(BaseModUI::LoadingProgress* const progress)
{
	void* const pIPanel = *g_ClientDll.Offset(CLIENT_IPANEL_RVA).RCast<void**>();
	if (!pIPanel)
		return 0;
	void** const pIPanelVt = *reinterpret_cast<void***>(pIPanel);
	if (!pIPanelVt)
		return 0;
	void** const pProgressVt = *reinterpret_cast<void***>(progress);
	if (!pProgressVt)
		return 0;

	using GetVPanel_t = uintptr_t(*)(void*);
	using GetPair_t = void(*)(void*, uintptr_t, int*, int*);
	const uintptr_t vpProgress = reinterpret_cast<GetVPanel_t>(pProgressVt[PANEL_GET_VPANEL_SLOT])(progress);
	if (!vpProgress)
		return 0;

	int nWide = 0, nTall = 0;
	reinterpret_cast<GetPair_t>(pIPanelVt[IPANEL_GET_SIZE_SLOT])(pIPanel, vpProgress, &nWide, &nTall);
	return nWide;
}

//-----------------------------------------------------------------------------
// Purpose: the native loading bar is a fixed dot count (LoadingProgress.NumDots
//          in the scheme) sized for 16:9, so on wider aspect ratios it stops
//          short of the right edge. Recompute the dot count so the bar spans
//          from ProgressBarAnchor to the right edge of the panel.
//-----------------------------------------------------------------------------
static void LoadingProgress_FitProgressBar(BaseModUI::LoadingProgress* const progress)
{
	if (!progress)
		return;

	uint8* const pBytes = reinterpret_cast<uint8*>(progress);
	const int nBarX = *reinterpret_cast<const int*>(pBytes + LOADINGPROGRESS_BAR_X_OFFSET);
	const int nDotGap = *reinterpret_cast<const int*>(pBytes + LOADINGPROGRESS_BAR_GAP_OFFSET);
	const int nDotWidth = *reinterpret_cast<const int*>(pBytes + LOADINGPROGRESS_BAR_WIDTH_OFFSET);
	if (nDotWidth <= 0)
		return;

	const int nPanelWide = LoadingProgress_GetPanelWidth(progress);
	const int nAvailable = nPanelWide - nBarX;
	const int nStep = nDotWidth + nDotGap;
	if (nAvailable <= 0 || nStep <= 0)
		return;

	const int nDots = (nAvailable + nStep - 1) / nStep;
	*reinterpret_cast<int*>(pBytes + LOADINGPROGRESS_BAR_DOTS_OFFSET) = nDots;
}

static void LoadingProgress_EnsureProgressLabelLayout(BaseModUI::LoadingProgress* const progress, vgui::Label* const pLabel)
{
	if (!progress || !pLabel)
		return;

	void* const pIPanel = *g_ClientDll.Offset(CLIENT_IPANEL_RVA).RCast<void**>();
	if (!pIPanel)
		return;

	void** const pIPanelVt = *reinterpret_cast<void***>(pIPanel);
	if (!pIPanelVt)
		return;

	using GetVPanel_t = uintptr_t(*)(void*);
	using GetPair_t = void(*)(void*, uintptr_t, int*, int*);
	using SetPair_t = void(*)(void*, uintptr_t, int, int);
	using InvalidateLayout_t = void(*)(void*, bool, bool);

	auto GetVPanel = [](void* pPanel) -> uintptr_t
	{
		void** const pVt = *reinterpret_cast<void***>(pPanel);
		return pVt ? reinterpret_cast<GetVPanel_t>(pVt[PANEL_GET_VPANEL_SLOT])(pPanel) : 0;
	};

	const uintptr_t vpParent = GetVPanel(progress);
	const uintptr_t vpLabel = GetVPanel(pLabel);
	if (!vpParent || !vpLabel)
		return;

	const auto fnGetPos = reinterpret_cast<GetPair_t>(pIPanelVt[IPANEL_GET_POS_SLOT]);
	const auto fnGetSize = reinterpret_cast<GetPair_t>(pIPanelVt[IPANEL_GET_SIZE_SLOT]);
	const auto fnSetPos = reinterpret_cast<SetPair_t>(pIPanelVt[IPANEL_SET_POS_SLOT]);
	const auto fnSetSize = reinterpret_cast<SetPair_t>(pIPanelVt[IPANEL_SET_SIZE_SLOT]);
	using SetSiblingPin_t = void(*)(void*, uintptr_t, uintptr_t, uint8, uint8);
	const auto fnSetSiblingPin = reinterpret_cast<SetSiblingPin_t>(pIPanelVt[IPANEL_SET_SIBLING_PIN_SLOT]);

	// loadingprogress.res pins ProgressLabel to WorkingAnim; VPanel::Solve()
	// would then ignore the explicit position set below and place the label
	// off-screen. Clear the pin so this layout works with any mounted .res.
	fnSetSiblingPin(pIPanel, vpLabel, 0, 0, 0);

	int nParentW = 0, nParentH = 0;
	fnGetSize(pIPanel, vpParent, &nParentW, &nParentH);
	if (nParentW <= 0 || nParentH <= 0)
		return;

	int nLabelX = 0, nLabelY = 0, nLabelW = 0, nLabelH = 0;
	fnGetPos(pIPanel, vpLabel, &nLabelX, &nLabelY);
	fnGetSize(pIPanel, vpLabel, &nLabelW, &nLabelH);

	// Anchor ProgressLabel across most of the screen width, right-aligned to
	// WorkingAnim's right edge (with safe left margin) so full status text like
	// "Sending client info..." never truncates with "..." regardless of aspect
	// ratio or whether stock/custom loadingprogress.res is mounted.
	const int nMargin = (nParentW / 20 > 32) ? (nParentW / 20) : 32;
	int nRightEdge = nParentW - nMargin;
	int nTargetY = nLabelY;
	int nMinTall = nLabelH;

	if (vgui::Panel* const pSpinner = progress->FindChildByName("WorkingAnim", false))
	{
		if (const uintptr_t vpSpinner = GetVPanel(pSpinner))
		{
			int nSpinX = 0, nSpinY = 0, nSpinW = 0, nSpinH = 0;
			fnGetPos(pIPanel, vpSpinner, &nSpinX, &nSpinY);
			fnGetSize(pIPanel, vpSpinner, &nSpinW, &nSpinH);
			if (nSpinW > 0 && nSpinH > 0)
			{
				const int nSpinRight = nSpinX + nSpinW;
				if (nSpinRight > nMargin + 160 && nSpinRight <= nParentW)
					nRightEdge = nSpinRight;
				nTargetY = nSpinY + nSpinH + (nSpinH / 4);
				if (nMinTall < nSpinH)
					nMinTall = nSpinH;
			}
		}
	}

	const int nTargetW = (nRightEdge > nMargin) ? (nRightEdge - nMargin) : nParentW;
	const int nTargetH = (nMinTall > 32) ? nMinTall : 32;

	uint8* const pLabelBytes = reinterpret_cast<uint8*>(pLabel);
	*reinterpret_cast<uint8*>(pLabelBytes + LABEL_AUTO_WIDE_OFFSET) = 0;
	*reinterpret_cast<uint8*>(pLabelBytes + LABEL_AUTO_WIDE_DIRTY_OFFSET) = 0;
	// With wrap on, Label::PerformLayout stretches the TextImage to the label's
	// full width, so right alignment becomes a no-op and text draws from the
	// left edge. Wrap off keeps the TextImage at its content width and lets
	// north-east alignment right-align it against the spinner.
	*reinterpret_cast<uint8*>(pLabelBytes + LABEL_WRAP_OFFSET) = 0;
	*reinterpret_cast<int*>(pLabelBytes + LABEL_TEXT_ALIGNMENT_OFFSET) = LABEL_ALIGN_NORTHEAST;

	fnSetPos(pIPanel, vpLabel, nMargin, nTargetY);
	fnSetSize(pIPanel, vpLabel, nTargetW, nTargetH);

	// Update TextImage draw width and run immediate layout so the very first
	// frame after a status change renders without stale ellipsis truncation.
	if (uint8* const pTextImage = *reinterpret_cast<uint8**>(pLabelBytes + LABEL_TEXT_IMAGE_OFFSET))
	{
		const int nInsetX = *reinterpret_cast<const int*>(pLabelBytes + LABEL_TEXT_INSET_X_OFFSET);
		const int nDrawW = (nTargetW > nInsetX) ? (nTargetW - nInsetX) : nTargetW;
		*reinterpret_cast<uint8*>(pTextImage + TEXTIMAGE_FLAGS_OFFSET) &= ~TEXTIMAGE_FLAG_WRAP;
		*reinterpret_cast<int*>(pTextImage + TEXTIMAGE_DRAW_WIDTH_OFFSET) = nDrawW;
		*reinterpret_cast<uint8*>(pTextImage + TEXTIMAGE_FLAGS_OFFSET) |= 0x01u;
	}

	void** const pLabelVt = *reinterpret_cast<void***>(pLabel);
	if (pLabelVt && pLabelVt[PANEL_INVALIDATE_LAYOUT_SLOT])
		reinterpret_cast<InvalidateLayout_t>(pLabelVt[PANEL_INVALIDATE_LAYOUT_SLOT])(pLabel, true, false);
}

void BaseModUI::LoadingProgress::PaintBackground(LoadingProgress* progress)
{
	const char* const pszStatusText = LoadingProgress_GetStatusText();
	// Unknown localization tokens would reach the label as a null string.
	const bool bShowable = pszStatusText[0] &&
		strcmp(pszStatusText, "#LoadingProgress_LoadResources") != 0 &&
		(pszStatusText[0] != '#' || Localize_Find(pszStatusText));

	if (bShowable)
	{
		vgui::Label* const pLabel = reinterpret_cast<vgui::Label*>(progress->FindChildByName("ProgressLabel", false));
		if (pLabel)
		{
			if (pLabel != s_pLastProgressLabel || strcmp(s_szLastProgressLabelText, pszStatusText) != 0)
			{
				s_pLastProgressLabel = pLabel;
				strncpy_s(s_szLastProgressLabelText, pszStatusText, _TRUNCATE);
				pLabel->SetText(pszStatusText, nullptr, 0);
				LoadingProgress_EnsureProgressLabelLayout(progress, pLabel);
				const uint8* const pTextImage = *reinterpret_cast<const uint8* const*>(
					reinterpret_cast<const uint8*>(pLabel) + LABEL_TEXT_IMAGE_OFFSET);
				const int nDrawW = pTextImage ? *reinterpret_cast<const int*>(pTextImage + TEXTIMAGE_DRAW_WIDTH_OFFSET) : 0;
				const void* const pEllipses = pTextImage ? *reinterpret_cast<const void* const*>(pTextImage + 0xB8) : nullptr;
				DevMsg(eDLL_T::CLIENT, "vloadingprogress: status=\"%s\" drawW=%d ellipses=%d\n",
					pszStatusText, nDrawW, pEllipses != nullptr ? 1 : 0);
			}
		}
	}

	LoadingProgress_FitProgressBar(progress);
	LoadingProgress__PaintBackground(progress);
}

//-----------------------------------------------------------------------------
// Purpose: restores R1's mp_lobby loading screen hiding (map name, mode, team
//          logo, description and tip) while preserving the lobby widescreen
//          background image and progress bar, and preserves the last valid
//          gamemode when a map name ("mp_*") arrives in pszGameMode.
//-----------------------------------------------------------------------------
void BaseModUI::LoadingProgress::SetupControlStates(LoadingProgress* const progress, const char* const pszLevelName, const char* const pszGameMode)
{
	// Match the native fallback to the stored map string at +0x6F3 when
	// pszLevelName is null or empty.
	const char* pszEffectiveLevel = pszLevelName ? pszLevelName : "";
	if (pszEffectiveLevel[0] == '\0')
	{
		const char* const pszStoredLevel =
			reinterpret_cast<const char*>(progress) + LOADINGPROGRESS_STORED_LEVEL_OFFSET;
		if (pszStoredLevel[0] != '\0')
			pszEffectiveLevel = pszStoredLevel;
	}

	const char* pszEffectiveGameMode = pszGameMode;
	if (pszGameMode && strncmp(pszGameMode, "mp_", 3) == 0)
	{
		if (s_szLastLoadingGameMode[0] != '\0')
			pszEffectiveGameMode = s_szLastLoadingGameMode;
	}
	else if (pszGameMode)
	{
		strncpy_s(s_szLastLoadingGameMode, pszGameMode, _TRUNCATE);
	}
	else
	{
		s_szLastLoadingGameMode[0] = '\0';
	}

	const bool bIsLobby = LoadingProgress_IsLobbyLevel(pszEffectiveLevel);
	// Pass an empty gamemode for the lobby so native SetupControlStates skips
	// tip selection and gamemode formatting while still loading the lobby
	// background image (loadscreens/mp_lobby_widescreen).
	const char* const pszNativeGameMode = bIsLobby ? "" : (pszEffectiveGameMode ? pszEffectiveGameMode : "");
	LoadingProgress__SetupControlStates(progress, pszLevelName, pszNativeGameMode);

	// Force ProgressLabel layout/text refresh on every loading screen setup.
	s_pLastProgressLabel = nullptr;
	s_szLastProgressLabelText[0] = '\0';
	if (vgui::Label* const pLabel = reinterpret_cast<vgui::Label*>(progress->FindChildByName("ProgressLabel", false)))
		LoadingProgress_EnsureProgressLabelLayout(progress, pLabel);

	if (bIsLobby)
	{
		static constexpr const char* const k_pszLobbyHiddenControls[] = {
			"LoadingTip",
			"LoadingMapName",
			"LoadingGameMode",
			"LoadingTeamLogo",
			"LoadingMapDesc",
		};

		for (const char* const pszControlName : k_pszLobbyHiddenControls)
		{
			if (vgui::Panel* const pChild = progress->FindChildByName(pszControlName, false))
				pChild->SetVisible(false);
		}
	}
}

DECLARE_HOOK(VLoadingProgress_LoadingProgress__PaintBackground, "client.dll + 0x43AD90 : 40 55 41 56 48 8D 6C 24 B1 48 81 EC 88 00 00 00 4C 8B F1", &LoadingProgress__PaintBackground, static_cast<void (*)(BaseModUI::LoadingProgress*)>(&BaseModUI::LoadingProgress::PaintBackground));
DECLARE_HOOK(VLoadingProgress_LoadingProgress__SetupControlStates, "client.dll + 0x43B350 : 4C 89 44 24 18 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 F8 FE FF FF", &LoadingProgress__SetupControlStates, static_cast<void (*)(BaseModUI::LoadingProgress*, const char*, const char*)>(&BaseModUI::LoadingProgress::SetupControlStates));
