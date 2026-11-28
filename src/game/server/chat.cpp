//=============================================================================//
//
// Purpose: Server chat: the script chat callback, FFA team chat routing and the
//          dedicated server chat log
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "const.h"
#include "tier1/cvar.h"
#include "game/server/chat.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "game/server/util_server.h"
#include "game/server/baseentity.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/ffa_targeting_logic.h"


// SayText: byte sender entity index, string text, bool team, bool dead.
constexpr int SAYTEXT_SENDER_BITS = 8;



//-----------------------------------------------------------------------------
// Purpose: sends one SayText line
//-----------------------------------------------------------------------------
bool Chat_SendMessage(CRecipientFilter& filter, const int nFromIndex, const char* const pszText,
	const bool bTeam, const bool bDead)
{
	filter.MakeReliable();

	if (!UserMessage_Begin(filter, "SayText"))
		return false;

	UserMessage_WriteBits(static_cast<unsigned int>(nFromIndex), SAYTEXT_SENDER_BITS);
	UserMessage_WriteString(pszText);
	UserMessage_WriteBool(bTeam);
	UserMessage_WriteBool(bDead);
	UserMessage_End();

	return true;
}


