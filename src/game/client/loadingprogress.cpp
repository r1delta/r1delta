//=============================================================================//
//
// Purpose: Loading screen status text.
//
// The engine reports each loading step to the game UI with a status token
// ("#LoadingProgress_LoadMap", ...). The client keeps it and shows it in the
// 'ProgressLabel' of the loading screen (resource/ui/basemodui/
// loadingprogress.res of the content), and UI script reads it through
// GetLoadingStatusText().
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "game/client/loadingprogress.h"


// The old VGUI loading dialog (CLoadingDialog) the convar selected does not
// exist in this client.dll: its constructor and virtual table were removed
// at link time (no code creates the dialog or writes its handle, only the
// reset to an invalid handle remains). The convar is kept because the
// content's HUD settings menu (hudsettings_r1d.menu) binds a switch to it.
static ConVar delta_useLegacyProgressBar("delta_useLegacyProgressBar", "0", FCVAR_ARCHIVE, "Whether or not to use the old loading bar");

// Status texts of 2 characters or less are no loading step.
constexpr size_t STATUS_TEXT_MIN_LENGTH = 3;

static char s_szStatusText[256] = "";
static bool s_bProgressUpdated = false;

const char* LoadingProgress_GetStatusText()
{
	return s_szStatusText;
}

bool LoadingProgress_HasUpdated()
{
	return s_bProgressUpdated;
}

//-----------------------------------------------------------------------------
// Purpose: remembers the latest native game UI progress status
//-----------------------------------------------------------------------------
void LoadingProgress_RecordStatusText(const char* pszStatusText)
{
	if (pszStatusText && strnlen(pszStatusText, STATUS_TEXT_MIN_LENGTH) >= STATUS_TEXT_MIN_LENGTH)
		strncpy_s(s_szStatusText, pszStatusText, _TRUNCATE);

	s_bProgressUpdated = true;
}


