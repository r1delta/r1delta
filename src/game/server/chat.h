//=============================================================================//
//
// Purpose: Server chat: the script chat callback, FFA team chat routing and the
//          dedicated server chat log
//
//=============================================================================//
#ifndef SERVER_CHAT_H
#define SERVER_CHAT_H
#include "game/server/gameinterface.h"
#include <string>

class CBaseEntity;
class CRecipientFilter;

// Lets the server script filter or replace a chat line before it is routed.
void Chat_RunScriptCallback(int nClientIndex, std::string& svText, bool bTeamChat);


//-----------------------------------------------------------------------------
// Purpose: sends one SayText line
// Input  : nFromIndex - entity index of the speaking player (0 for none)
//-----------------------------------------------------------------------------
bool Chat_SendMessage(CRecipientFilter& filter, const int nFromIndex, const char* const pszText,
	const bool bTeam, const bool bDead);



#endif // SERVER_CHAT_H
