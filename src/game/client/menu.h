//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef HUD_MENU_H
#define HUD_MENU_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"

#define MENU_SELECTION_TIMEOUT	5.0f

//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
class CHudMenu
{
public:
	void SelectMenuItem( int menu_item );
	void HideMenu();

	MEMBER_AT_OFFSET(bool, Active, 0x10);
	MEMBER_AT_OFFSET(bool, MenuDisplayed, 0x2E0);
	MEMBER_AT_OFFSET(int, ValidSlots, 0x2E4);
	MEMBER_AT_OFFSET(int, SelectedItem, 0x2F0);
	static void OnThink(void* pPanel);

private:

	struct ProcessedLine
	{
		int	menuitem; // -1 for just text
		int startchar;
		int length;
		int pixels;
		int height;
	};

};

constexpr ptrdiff_t CHUDMENU_PANEL_OFFSET = 0x58;
constexpr ptrdiff_t CHUDMENU_PANEL_MENU_DISPLAYED_OFFSET = 0x2E0 - CHUDMENU_PANEL_OFFSET;
constexpr size_t CHUD_SIZE = 0xC0;

#endif // HUD_MENU_H
