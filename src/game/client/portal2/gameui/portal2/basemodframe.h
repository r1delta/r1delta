
//========= Copyright © 1996-2008, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=====================================================================================//

#ifndef __BASEMODFRAME_H__
#define __BASEMODFRAME_H__

#include "vgui_controls/Panel.h"
#include "vgui_controls/Frame.h"

namespace BaseModUI {

	class BaseModHybridButton;

	struct DialogMetrics_t
	{
		int titleY;
		int titleHeight;
		int dialogY;
		int dialogHeight;
	};

	enum MenuTiles_e
	{
		MT_TOP_LEFT = 0,
		MT_TOP,
		MT_TOP_RIGHT,
		MT_LEFT,
		MT_INTERIOR,
		MT_INTERIOR_ALT,
		MT_RIGHT,
		MT_BOTTOM_LEFT,
		MT_BOTTOM,
		MT_BOTTOM_RIGHT,
		MAX_MENU_TILES
	};

	enum DialogStyle_e
	{
		DS_SIMPLE = 1,
		DS_CONFIRMATION = 2,
		DS_WAITSCREEN = 3,
		DS_CUSTOMTITLE = 4,
	};

	//=============================================================================
	//
	//=============================================================================
	class IBaseModFrameListener
	{
	public:
		virtual void RunFrame() = 0;
	};

	//=============================================================================
	//
	//=============================================================================
	class CBaseModFrame : public vgui::Frame
	{

	public:
		CBaseModFrame() = delete;
		CBaseModFrame(const CBaseModFrame&) = delete;
		CBaseModFrame& operator=(const CBaseModFrame&) = delete;

		virtual void SetTitleUTF8(const char *title, bool surfaceTitle);
		virtual void SetTitleWide(const wchar_t *title, bool surfaceTitle);
		
		virtual void SetDataSettings( KeyValues *pSettings );

		virtual void LoadLayout();

		virtual void OnKeyCodePressed(ButtonCode_t code);
#ifndef _GAMECONSOLE
		virtual void OnKeyCodeTyped( ButtonCode_t code );
#endif
		virtual void OnMousePressed( ButtonCode_t code );

		virtual void OnOpen();
		virtual void OnClose();
		virtual void OnThink();
		virtual void Activate();
		virtual void OnCommand( char const *szCommand );

		virtual vgui::Panel *NavigateBack();

		virtual void PostChildPaint();
		virtual void PaintBackground();

		virtual void FindAndSetActiveControl();

		virtual void RunFrame();

		// Load the control settings 
		virtual void LoadControlSettings( const char *dialogResourceName, const char *pathID = NULL, KeyValues *pPreloadedKeyValues = NULL, KeyValues *pConditions = NULL );


		virtual bool GetFooterEnabled();


		virtual KeyValues * GetResourceLoadConditions();

	protected:
		virtual void ApplySchemeSettings(vgui::IScheme *pScheme);
		virtual void ApplySettings(KeyValues *inResourceData);
		virtual void PerformLayout();

		virtual void PostApplySettings();
		virtual void CreateVirtualUiControls();
		virtual void ExecuteCommandForEntity( char const *szEntityName );
		virtual void GetEntityNameForControl( char const *szControlId, char chEntityName[256] );
		virtual void ResolveEntityName( char const *szEntityName, char chEntityName[256] );

		virtual ~CBaseModFrame();
	};
};


#endif
