//=============================================================================//
//
// Purpose: Dummy bots ('bot_dummy', 'spawnDummyPilot', 'spawnDummyTitan'), the
//          team they spawn on and their names.
//          Addresses are recorded in docs/re/server_features.md.
//=============================================================================//
#ifndef BOT_H
#define BOT_H
#include "game/server/portal/portal_player.h"
#include "game/server/gameinterface.h"
#include "game/server/util_server.h"

class CCommand;

#define BOTMANAGER_INTERFACE_VERSION "BotManager001"

//-----------------------------------------------------------------------------
// Purpose: the server's plugin bot manager (CPluginBotManager)
//-----------------------------------------------------------------------------
class IBotManager
{
public:
	virtual void* GetBotController(edict_t* pEdict) = 0;
	// Creates a fake client with the name; null on failure.
	virtual edict_t* CreateBot(const char* pszBotName) = 0;
};

// Applies the bot_dummy command's team only while that bot is being created.
int Bot_GetRequestedTeam(int iTeamNum);


#endif // BOT_H
