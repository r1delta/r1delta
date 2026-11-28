//=============================================================================//
// Purpose: Native game UI progress reporting.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/portal2/gameui/gameui_interface.h"
#include "game/client/loadingprogress.h"

static bool(*CGameUI__UpdateProgressBar)(CGameUI* thisptr, float flProgress, const char* pszStatusText);

bool CGameUI::UpdateProgressBar(CGameUI* gameUI, float flProgress, const char* pszStatusText)
{
	const bool bResult = CGameUI__UpdateProgressBar(gameUI, flProgress, pszStatusText);
	LoadingProgress_RecordStatusText(pszStatusText);
	return bResult;
}

DECLARE_HOOK(VLoadingProgress_CGameUI__UpdateProgressBar, "client.dll + 0x3CE490 : 48 8B 0D ?? ?? ?? ?? E9 ?? ?? ?? ?? CC CC CC CC", &CGameUI__UpdateProgressBar, static_cast<bool (*)(CGameUI*, float, const char*)>(&CGameUI::UpdateProgressBar));
