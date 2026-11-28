#ifndef LOCALCHATWRITER_H
#define LOCALCHATWRITER_H
#include "tier0/platform.h"

class CBaseHudChat;
class Color;
namespace vgui { class RichText; class ISystem; }

//-----------------------------------------------------------------------------
// Writes text into the history of every chat panel of the client. Main thread
// only; does nothing while no chat panel exists.
//
// Text is UTF-8 and may contain ANSI SGR escapes ("\x1B[...m") that change
// the colour of the text after them:
//   0, 39            main text colour of the chat panel
//   30-37, 90-97     dark and light palette
//   38;5;N           256 colours (0-7 dark, 8-15 light, 16-231 6x6x6 cube,
//                    232-254 greys)
//   38;2;R;G;B       true colour (components below 255)
//   110, 111, 112    the panel's main text, same team and enemy team colour
// Every insertion restarts the fade of the chat line with
// 'hudchat_new_message_shown_duration' and 'hudchat_new_message_fade_duration'.
//-----------------------------------------------------------------------------
enum class EChatSwatch
{
	MAIN_TEXT,
	SAME_TEAM_NAME,
	ENEMY_TEAM_NAME
};

// Text with ANSI SGR escapes, appended to the current line.
void LocalChatWriter_Write(const char* const pszText);
// Starts a new line in the main text colour, then writes the text.
void LocalChatWriter_WriteLine(const char* const pszText);

void LocalChatWriter_InsertChar(const wchar_t wch);
void LocalChatWriter_InsertText(const wchar_t* const pwszText);
// UTF-8 text without escape handling.
void LocalChatWriter_InsertText(const char* const pszText, const size_t nLen);
void LocalChatWriter_InsertColorChange(const Color color);
void LocalChatWriter_InsertSwatchColorChange(const EChatSwatch eSwatch);

/* ==== CBASEHUDCHAT ==================================================================================================================================== */
// Newest chat panel; each links to the next older one.
inline CBaseHudChat** g_ppChatHudListHead;



#endif // LOCALCHATWRITER_H
