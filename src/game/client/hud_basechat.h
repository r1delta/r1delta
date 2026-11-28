//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef HUD_BASECHAT_H
#define HUD_BASECHAT_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "tier1/strtools.h"
#include "color.h"
#include <vgui_controls/TextEntry.h>
#include <vgui_controls/RichText.h>

class CBaseHudChatInputLine;
class CBaseHudChatEntry;
class CHudChatFilterPanel;
class CUserMessageReader;

namespace vgui
{
	class IScheme;
	class Label;
};

#define CHATLINE_NUM_FLASHES 8.0f
#define CHATLINE_FLASH_TIME 5.0f
#define CHATLINE_FADE_TIME 1.0f

#define CHAT_HISTORY_FADE_TIME 0.25f
#define CHAT_HISTORY_IDLE_TIME 15.0f
#define CHAT_HISTORY_IDLE_FADE_TIME 2.5f
#define CHAT_HISTORY_ALPHA 127


enum ChatFilters
{
	CHAT_FILTER_NONE		= 0,
	CHAT_FILTER_JOINLEAVE	= 0x000001,
	CHAT_FILTER_NAMECHANGE	= 0x000002,
	CHAT_FILTER_PUBLICCHAT	= 0x000004,
	CHAT_FILTER_SERVERMSG	= 0x000008,
	CHAT_FILTER_TEAMCHANGE	= 0x000010,
    //=============================================================================
    // HPE_BEGIN:
    // [tj]Added a filter for achievement announce
    //=============================================================================
     
    CHAT_FILTER_ACHIEVEMENT	= 0x000020,
     
    //=============================================================================
    // HPE_END
    //=============================================================================
};


//-----------------------------------------------------------------------------
enum TextColor
{
	COLOR_NORMAL = 1,
	COLOR_USEOLDCOLORS = 2,
	COLOR_PLAYERNAME = 3,
	COLOR_LOCATION = 4,
	COLOR_ACHIEVEMENT = 5,
	COLOR_CUSTOM = 6,		// Will use the most recently SetCustomColor()
	COLOR_HEXCODE = 7,		// Reads the color from the next six characters
	COLOR_HEXCODE_ALPHA = 8,// Reads the color and alpha from the next eight characters
	COLOR_MAX
};

//--------------------------------------------------------------------------------------------------------------
struct TextRange
{
	TextRange() { preserveAlpha = false; }
	int start;
	int end;
	Color color;
	bool preserveAlpha;
};


//--------------------------------------------------------------------------------------------------------
/**
 * Simple utility function to allocate memory and duplicate a wide string
 */
inline wchar_t *CloneWString( const wchar_t *str )
{
	const int nLen = V_wcslen(str)+1;
	wchar_t *cloneStr = new wchar_t [ nLen ];
	const int nSize = nLen * sizeof( wchar_t );
	V_wcsncpy( cloneStr, str, nSize );
	return cloneStr;
}

enum
{
	MESSAGE_MODE_NONE = 0,
	MESSAGE_MODE_SAY = 1,
	MESSAGE_MODE_SAY_TEAM = 2,
	MESSAGE_MODE_ALWAYS_ON = 3,
};

//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
class CBaseHudChat
{
public:
	enum
	{
		CHAT_INTERFACE_LINES = 6,
		MAX_CHARS_PER_LINE = 128
	};

	static void MsgFunc_SayText(CUserMessageReader* pMsg);
	void StartMessageModeAlwaysOn();
	MEMBER_AT_OFFSET(int, MessageMode, 0x2BC);
	MEMBER_AT_OFFSET(Color, SameTeamColor, 0x2C8);
	MEMBER_AT_OFFSET(Color, EnemyTeamColor, 0x2CC);
	MEMBER_AT_OFFSET(Color, MainTextColor, 0x2D0);
	MEMBER_AT_OFFSET(CBaseHudChatInputLine*, InputLine, 0x2E0);
	MEMBER_AT_OFFSET(vgui::RichText*, ChatHistory, 0x2E8);
	MEMBER_AT_OFFSET(CBaseHudChat*, Next, 0x2F0);

	CBaseHudChatInputLine	*GetChatInput( void ) { return InputLine(); }
	int				GetMessageMode( void ) { return MessageMode(); }

};


//-----------------------------------------------------------------------------
// Purpose: The prompt and text entry area for chat messages
//-----------------------------------------------------------------------------
class CBaseHudChatInputLine
{
public:
	void* Construct(void* pParent);
	MEMBER_AT_OFFSET(void*, Prompt, 0x260);
	MEMBER_AT_OFFSET(vgui::TextEntry*, Input, 0x268);

	vgui::Label		*GetPrompt( void ) { return static_cast<vgui::Label*>(Prompt()); }

};



#endif // HUD_BASECHAT_H
