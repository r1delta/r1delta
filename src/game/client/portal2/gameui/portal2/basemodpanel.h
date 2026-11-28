//========= Copyright � 1996-2008, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=====================================================================================//

#ifndef _BASEMODFACTORYBASEPANEL_H__
#define _BASEMODFACTORYBASEPANEL_H__

#define GAMEUI_BASEMODPANEL_VGUI
#define GAMEUI_BASEMODPANEL_SCHEME "basemodui_scheme"

#include "tier0/platform.h"
#include "tier1/utlstring.h"
#include "vgui_controls/EditablePanel.h"
#include <time.h>

// must supply some non-trivial time to let the movie startup smoothly
#define TRANSITION_FROM_OVERLAY_DELAY_TIME	0.5f	// how long to wait before starting the fade
#define TRANSITION_OVERLAY_FADE_TIME		0.7f	// how fast to fade


enum OverlayResult_t
{
	RESULT_OK = 0,
	RESULT_FAIL_OVERLAY_DISABLED,
	RESULT_FAIL_INVALID_UNIVERSE,
	RESULT_FAIL_INVALID_USER_ID,
	RESULT_FAIL_MISSING_API
};


struct SaveGameInfo_t
{
	SaveGameInfo_t()
	{
		m_nFileTime = 0;
		m_nElapsedSeconds = 0;
		m_nChapterNum = 1;
		m_bIsAutoSave = false;
		m_bIsCloudSave = false;
		m_bIsInCloud = false;
	}

	CUtlString		m_InternalIDname;
	CUtlString		m_Filename;
	CUtlString		m_FullFilename;
	CUtlString		m_ScreenshotFilename;
	CUtlString		m_MapName;
	CUtlString		m_Comment;
	time_t			m_nFileTime;
	unsigned int	m_nElapsedSeconds;
	int				m_nChapterNum;
	bool			m_bIsAutoSave;
	bool			m_bIsCloudSave;
	bool			m_bIsInCloud;
};

namespace BaseModUI 
{
	enum WINDOW_TYPE 
	{
		WT_NONE = 0,
		WT_ACHIEVEMENTS,
		WT_AUDIO,
		WT_AUDIOVIDEO,
		WT_CLOUD,
		WT_CONTROLLER,
		WT_CONTROLLER_STICKS,
		WT_CONTROLLER_BUTTONS,
		WT_DOWNLOADS,
		WT_GAMELOBBY,
		WT_GAMEOPTIONS,
		WT_GAMESETTINGS,
		WT_GENERICCONFIRMATION,
		WT_INGAMEDIFFICULTYSELECT,
		WT_INGAMEMAINMENU,
		WT_INGAMECHAPTERSELECT,
		WT_INGAMEKICKPLAYERLIST,
		WT_VOTEOPTIONS,
		WT_KEYBOARDMOUSE,
		WT_LOADINGPROGRESS,
		WT_MAINMENU,
		WT_ENDINGSPLITSCREEN,
		WT_MULTIPLAYER,
		WT_OPTIONS,
		WT_OPTIONSCLOUD,
		WT_SEARCHINGFORLIVEGAMES,
		WT_SIGNINDIALOG,
		WT_STEAMLINKDIALOG,
		WT_SINGLEPLAYER,
		WT_COOPMODESELECT,
		WT_GENERICWAITSCREEN,
		WT_ATTRACTSCREEN,
		WT_STARTCOOPGAME,
		WT_ALLGAMESEARCHRESULTS,
		WT_PVP_LOBBY,
		WT_FOUNDPUBLICGAMES,
		WT_TRANSITIONSCREEN,
		WT_PASSWORDENTRY,
		WT_VIDEO,
		WT_STEAMCLOUDCONFIRM,
		WT_STEAMGROUPSERVERS,
		WT_CUSTOMCAMPAIGNS,
		WT_ADDONS,
		WT_DOWNLOADCAMPAIGN,
		WT_LEADERBOARD,
		WT_ADDONASSOCIATION,
		WT_GETLEGACYDATA,
		WT_NEWGAME,
		WT_CHALLENGEMODE,
		WT_SAVEGAME,
		WT_LOADGAME,
		WT_MOVIEPLAYER,
		WT_COMMENTARY,
		WT_XBOXLIVE,
		WT_AUTOSAVENOTICE,
		WT_FADEOUTSTARTGAME,
		WT_ADVANCEDVIDEO,
		WT_KEYBINDINGS,
		WT_SOUNDTEST,
		WT_PORTALLEADERBOARD,
		WT_PORTALCOOPLEADERBOARD,
		WT_PORTALLEADERBOARDHUD,
		WT_COOPEXITCHOICE,
		WT_EXTRAS,
		WT_FADEOUTTOECONUI,
#if defined( PORTAL2_PUZZLEMAKER )
		WT_COMMUNITYMAP,
		WT_RATEMAP,
		WT_PLAYTESTDEMOS,
		WT_PLAYTESTUPLOADWAIT,
		WT_EDITORMAINMENU,
		WT_EDITORCHAMBERLIST,
		WT_PUZZLEMAKEREXITCONRFIRMATION,
		WT_PUZZLEMAKERSAVEDIALOG,
		WT_PUZZLEMAKERCOMPILEDIALOG,
		WT_PUZZLEMAKERPUBLISHPROGRESS,
		WT_QUICKPLAY,
#endif // PORTAL2_PUZZLEMAKER
		WT_WINDOW_COUNT // WT_WINDOW_COUNT must be last in the list!
	};

	enum WINDOW_PRIORITY 
	{
		WPRI_NONE,
		WPRI_BKGNDSCREEN,
		WPRI_NORMAL,
		WPRI_WAITSCREEN,
		WPRI_MESSAGE,
		WPRI_LOADINGPLAQUE,
		WPRI_TOPMOST,			// must be highest priority, no other windows can obscure
		WPRI_COUNT				// WPRI_COUNT must be last in the list!
	};

	enum UISound_t
	{
		UISOUND_BACK,
		UISOUND_ACCEPT,
		UISOUND_INVALID,
		UISOUND_COUNTDOWN,
		UISOUND_FOCUS,
		UISOUND_CLICK,
		UISOUND_DENY,
		UISOUND_TILE_CLICK1,
		UISOUND_TILE_CLICK2,
	};

	class CBaseModFrame;
	class CBaseModFooterPanel;
	class CBaseModTransitionPanel;

	//=============================================================================
	//
	//=============================================================================
	class CBaseModPanel : public vgui::EditablePanel
	{

	public:
		CBaseModPanel() = delete;

		// IMatchEventSink implementation
	public:
		virtual void OnEvent( KeyValues *pEvent );

	public:
		enum CloseWindowsPolicy_t
		{
			CLOSE_POLICY_DEFAULT = 0,			// will keep msg boxes alive
			CLOSE_POLICY_EVEN_MSGS = 1,			// will kill even msg boxes
			CLOSE_POLICY_EVEN_LOADING = 2,		// will kill even loading screen
			CLOSE_POLICY_KEEP_BKGND = 0x100,	// will keep bkgnd screen
		};
		int64 OpenFrontScreen( bool bIgnoreMatchSession = false );
	protected:
		CBaseModPanel(const CBaseModPanel&) = delete;
		CBaseModPanel& operator=(const CBaseModPanel&) = delete;
		~CBaseModPanel() override;

		void ApplySchemeSettings(vgui::IScheme *pScheme);
		void PaintBackground();
		virtual void PostChildPaint();

		void OnCommand(const char *command);
		void OnSetFocus();
		virtual void OnKeyCodePressed( ButtonCode_t code );

		virtual void OnMovedPopupToFront();
		virtual void HideGameConsole();
		

	public:
		// Native virtual entry replacement; explicit receiver avoids a dispatch thunk.
		static void PostChildPaint(CBaseModPanel* pPanel);
	};
};

#endif
