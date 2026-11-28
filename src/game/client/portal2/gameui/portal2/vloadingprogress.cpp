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

static void(*LoadingProgress__PaintBackground)(BaseModUI::LoadingProgress* thisptr);
static void(*LoadingProgress__SetupControlStates)(BaseModUI::LoadingProgress* thisptr, const char* pszLevelName, const char* pszGameMode);

static bool LoadingProgress_IsLobbyLevel(const char* const pszLevelName)
{
	return pszLevelName &&
		(_stricmp(pszLevelName, "mp_lobby") == 0 || _stricmp(pszLevelName, "mp_lobby_02") == 0);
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
			pLabel->SetText(pszStatusText, nullptr, 0);
	}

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
