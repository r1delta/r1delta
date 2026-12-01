//=============================================================================//
//
// Purpose: The dialog of a connect's automatic mod download (FastDL): which
//          mods the server requires, the live progress, Cancel; the reason
//          with OK when it fails. Success closes it before the retry loads
//          the level.
//
// The dialog is CORE's choice dialog (scripts/vscripts/ui/menu_dialog.nut:
// OpenChoiceDialog, CloseDialog, uiGlobal.activeDialog). A host frame
// callback runs a small UI script, at most every FASTDL_DIALOG_UPDATE_MS
// while there is something to show, that reads the state from the natives
// below and opens, updates or closes the dialog. It never replaces another
// dialog: while one is open it waits. The player's close (its button or the
// back key) cancels the download or acknowledges a failure; a script that
// closes it to show its own dialog changes nothing, and it comes back once
// the screen is free.
//
// The strings are plain English: R1Delta's localization file
// (resource/delta_<language>.txt) ships with CORE, not with the SDK.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "engine/fastdl.h"
#include "engine/baseclientstate.h"
#include "vscript/vscript.h"

#include <chrono>

// Dialog refreshes per second at most; a few keep the bytes counting
// without costing a UI script run every frame.
static constexpr int FASTDL_DIALOG_UPDATE_MS = 250;

// Opens, updates or closes the dialog from DeltaFastDL_DialogState(). It is
// defined in the UI VM's root table the first time (and again after a UI
// script reset), then called.
static const char FASTDL_DIALOG_SCRIPT[] = R"(
if ( !( "DeltaFastDL_SyncDialog" in getroottable() ) )
{
	::DeltaFastDL_dialogLayout <- null
	::DeltaFastDL_spinnerHome <- null

	// The choice dialog centres its spinner on the details' middle line: ours
	// goes into the empty part of the frame under the button, so it covers no
	// text at any resolution (the menu scales the elements; their live
	// positions are measured). The image's box is larger than its ring.
	::DeltaFastDL_PlaceSpinner <- function( menu )
	{
		local button = null
		foreach ( b in GetElementsByClassname( menu, "ChoiceDialogButtonClass" ) )
		{
			if ( b.IsVisible() )
				button = b
		}

		if ( button == null )
			return

		local below = button.GetAbsPos()[1] + button.GetHeight()
		foreach ( img in GetElementsByClassname( menu, "SpinningCircle" ) )
		{
			local pos = img.GetPos()
			if ( ::DeltaFastDL_spinnerHome == null )
				::DeltaFastDL_spinnerHome = pos

			img.SetPos( pos[0], pos[1] + ( below - img.GetAbsPos()[1] ) - img.GetHeight() / 12 )
		}
	}

	// Other dialogs expect the spinner where the menu puts it.
	::DeltaFastDL_RestoreSpinner <- function()
	{
		if ( ::DeltaFastDL_spinnerHome == null )
			return

		foreach ( img in GetElementsByClassname( GetMenu( "ChoiceDialog" ), "SpinningCircle" ) )
			img.SetPos( ::DeltaFastDL_spinnerHome[0], ::DeltaFastDL_spinnerHome[1] )

		::DeltaFastDL_spinnerHome = null
	}

	// Its button (after CloseDialog) or the back key (CloseDialog( true )).
	::DeltaFastDL_OnPlayerClose <- function( ... )
	{
		::DeltaFastDL_dialogLayout = null
		DeltaFastDL_CloseDialog()
	}

	// The choice dialog menu is shared: the dialog is ours while the active
	// one carries our button, not merely while that menu is open.
	::DeltaFastDL_IsOurs <- function()
	{
		if ( ::DeltaFastDL_dialogLayout == null || uiGlobal.activeDialog != GetMenu( "ChoiceDialog" ) || !uiGlobal.choiceDialogData )
			return false

		foreach ( entry in uiGlobal.choiceDialogData )
		{
			if ( "func" in entry && entry.func == ::DeltaFastDL_OnPlayerClose )
				return true
		}

		return false
	}

	// Runs for every close of our dialog: its button, the back key, a script.
	::DeltaFastDL_OnDialogClosed <- function( cancelled )
	{
		::DeltaFastDL_RestoreSpinner()

		if ( cancelled && ::DeltaFastDL_IsOurs() )
			::DeltaFastDL_OnPlayerClose()
	}

	::DeltaFastDL_SyncDialog <- function()
	{
		local state = DeltaFastDL_DialogState()
		local menu = GetMenu( "ChoiceDialog" )
		local ours = ::DeltaFastDL_IsOurs()

		if ( !ours )
			::DeltaFastDL_dialogLayout = null

		if ( !state.show || ( ours && state.layout != ::DeltaFastDL_dialogLayout ) )
		{
			if ( ours )
			{
				uiGlobal.dialogCloseCallback = null
				::DeltaFastDL_RestoreSpinner()
				CloseDialog()
				::DeltaFastDL_dialogLayout = null
				ours = false
			}

			if ( !state.show )
				return
		}

		if ( ours )
		{
			menu.GetChild( "LblMessage" ).SetText( state.header )
			menu.GetChild( "LblDetails" ).SetText( state.details )
			return
		}

		if ( uiGlobal.activeDialog != null )
			return

		local buttons = [ { name = state.button, func = ::DeltaFastDL_OnPlayerClose } ]
		local footer = [ { label = "#B_BUTTON_CANCEL" } ]
		OpenChoiceDialog( { header = state.header, detailsMessage = state.details, buttonData = buttons, footerData = footer, spinner = state.spinner } )
		uiGlobal.dialogCloseCallback = ::DeltaFastDL_OnDialogClosed
		::DeltaFastDL_dialogLayout = state.layout

		if ( state.spinner )
			::DeltaFastDL_PlaceSpinner( menu )
	}
}

DeltaFastDL_SyncDialog()
)";

namespace {

struct DialogState_t
{
	bool m_bShow = false;
	int m_nLayout = 0; // a change of buttons/spinner reopens the dialog
	bool m_bSpinner = false;
	std::string m_svHeader;
	std::string m_svDetails;
	std::string m_svButton;
};

}

static std::string FastDL_FormatMiB(const uint64 nBytes)
{
	char szText[32];
	snprintf(szText, sizeof(szText), "%.1f MiB", static_cast<double>(nBytes) / (1024.0 * 1024.0));
	return szText;
}

//-----------------------------------------------------------------------------
// Purpose: the stage of the addon being worked on, for the progress line
//-----------------------------------------------------------------------------
static std::string FastDL_DescribeStage(const FastDlClientAddonStatus_t& addon)
{
	const std::string& svStage = addon.m_svStage;

	if (svStage.empty() || svStage == "manifest")
		return "Checking the download";

	if (svStage == "downloading")
	{
		std::string svLine = "Downloading " + FastDL_FormatMiB(addon.m_nBytesDone);

		if (addon.m_nTotalBytes)
		{
			const uint64 nPercent = (addon.m_nBytesDone * 100ull) / addon.m_nTotalBytes;
			svLine += " / " + FastDL_FormatMiB(addon.m_nTotalBytes) + " (" + std::to_string(nPercent) + "%)";
		}

		return svLine;
	}

	if (svStage == "verifying")
		return "Verifying " + FastDL_FormatMiB(addon.m_nTotalBytes);

	if (svStage == "extracting")
		return "Installing " + FastDL_FormatMiB(addon.m_nTotalBytes);

	return "Installed " + FastDL_FormatMiB(addon.m_nTotalBytes);
}

//-----------------------------------------------------------------------------
// Purpose: the name the player reads: the manifest's title once it is known,
//          the addon ID before that or when the manifest has none
//-----------------------------------------------------------------------------
static const std::string& FastDL_AddonName(const FastDlClientStatus_t& status, const std::string& svAddonId)
{
	for (const FastDlClientAddonStatus_t& addon : status.m_vecAddons)
	{
		if (addon.m_svAddonId == svAddonId && !addon.m_svTitle.empty())
			return addon.m_svTitle;
	}

	return svAddonId;
}

//-----------------------------------------------------------------------------
// Purpose: what the dialog shows now
//-----------------------------------------------------------------------------
static DialogState_t FastDL_GetDialogState()
{
	DialogState_t state;

	// Only at the menus: a connect or a loaded level owns the screen.
	if (IsDedicated() || g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE)
		return state;

	const FastDlClientStatus_t status = FastDL_GetClientStatus();

	switch (status.m_Phase)
	{
	case FastDlClientPhase_t::DOWNLOADING:
	{
		if (status.m_vecAddons.empty())
			break;

		state.m_bShow = true;
		state.m_nLayout = 1;
		state.m_bSpinner = true;
		state.m_svButton = "Cancel";

		uint64 nTotal = 0;
		bool bAllKnown = true;
		size_t nCurrent = status.m_vecAddons.size() - 1;

		for (size_t i = status.m_vecAddons.size(); i-- > 0;)
		{
			const FastDlClientAddonStatus_t& addon = status.m_vecAddons[i];
			nTotal += addon.m_nTotalBytes;
			bAllKnown &= addon.m_nTotalBytes != 0;

			if (addon.m_svStage != "done")
				nCurrent = i;
		}

		// The choice dialog shows three lines of details (the spinner is moved
		// under the button): the mod, which may wrap to a second line, and its
		// progress. The total goes into the header once every mod's size is
		// known.
		const FastDlClientAddonStatus_t& current = status.m_vecAddons[nCurrent];
		state.m_svHeader = bAllKnown ? "Downloading mods (" + FastDL_FormatMiB(nTotal) + ")" : "Downloading required mods";
		state.m_svDetails = FastDL_AddonName(status, current.m_svAddonId) + " (" + std::to_string(nCurrent + 1) + " of "
			+ std::to_string(status.m_vecAddons.size()) + ")\n" + FastDL_DescribeStage(current);
		break;
	}
	case FastDlClientPhase_t::FAILED:
		state.m_bShow = true;
		state.m_nLayout = 2;
		state.m_svHeader = "Could not install a required mod";
		state.m_svButton = "OK";
		// Three lines: the mod and its error; joining needs it.
		state.m_svDetails = FastDL_AddonName(status, status.m_svFailedAddonId) + ": " + status.m_svError;
		break;
	case FastDlClientPhase_t::IDLE:
		break;
	}

	return state;
}

//-----------------------------------------------------------------------------
// Purpose: UI script natives the dialog script calls
//-----------------------------------------------------------------------------
static void FastDL_SetTableString(HSQUIRRELVM v, const char* const pszKey, const std::string& svValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushstring(v, svValue.c_str(), static_cast<SQInteger>(svValue.size()));
	sq_newslot(v, -3, SQFalse);
}

static SQInteger UIScript_DeltaFastDL_DialogState(HSQUIRRELVM v)
{
	const DialogState_t state = FastDL_GetDialogState();

	sq_newtable(v);

	sq_pushstring(v, "show", -1);
	sq_pushbool(v, state.m_bShow ? SQTrue : SQFalse);
	sq_newslot(v, -3, SQFalse);

	sq_pushstring(v, "spinner", -1);
	sq_pushbool(v, state.m_bSpinner ? SQTrue : SQFalse);
	sq_newslot(v, -3, SQFalse);

	sq_pushstring(v, "layout", -1);
	sq_pushinteger(v, state.m_nLayout);
	sq_newslot(v, -3, SQFalse);

	FastDL_SetTableString(v, "header", state.m_svHeader);
	FastDL_SetTableString(v, "details", state.m_svDetails);
	FastDL_SetTableString(v, "button", state.m_svButton);
	return 1;
}

static SQInteger UIScript_DeltaFastDL_CloseDialog(HSQUIRRELVM /*v*/)
{
	FastDL_ClientCloseDialog();
	return 0;
}

static void FastDL_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, DeltaFastDL_DialogState, "State of the mod download dialog", "table", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, DeltaFastDL_CloseDialog, "The player closed the mod download dialog: cancels the download or acknowledges its failure", "void", "", ".", 1);
}

//-----------------------------------------------------------------------------
// Purpose: keeps the dialog in step with the download
//-----------------------------------------------------------------------------
static void FastDL_DialogOnHostFrame(double /*flRealTime*/)
{
	using Clock = std::chrono::steady_clock;
	static Clock::time_point s_LastSync;
	static bool s_bShown = false;

	const DialogState_t state = FastDL_GetDialogState();

	// Nothing shown and nothing to show: no script runs.
	if (!state.m_bShow && !s_bShown)
		return;

	const Clock::time_point now = Clock::now();

	// A closing dialog goes at once, so it never lingers over a loading level.
	if (state.m_bShow && now - s_LastSync < std::chrono::milliseconds(FASTDL_DIALOG_UPDATE_MS))
		return;

	if (!Script_GetScriptHandle(SQCONTEXT::UI))
		return;

	s_LastSync = now;
	s_bShown = state.m_bShow;
	Script_Execute(FASTDL_DIALOG_SCRIPT, SQCONTEXT::UI);
}

ON_DLL_LOAD_CLIENT("client.dll", FastDLDialogNatives, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &FastDL_RegisterUIFunctions);
});

ON_DLL_LOAD_CLIENT("engine.dll", FastDLDialogFrame, [](CModule&)
{
	Host_AddFrameCallback(&FastDL_DialogOnHostFrame);
});
