//=============================================================================//
// Purpose: Native portal-player team changes with dummy-bot team selection.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/portal/portal_player.h"
#include "game/server/ai/bot.h"

static bool(*CPortal_Player__ChangeTeam)(CPortal_Player* thisptr, int iTeamNum);

bool CPortal_Player::ChangeTeam(CPortal_Player* const thisptr, int iTeamNum)
{
	return CPortal_Player__ChangeTeam(thisptr, Bot_GetRequestedTeam(iTeamNum));
}
DECLARE_HOOK(VBotChangeTeam, "server_local.dll + 0x554660 : 48 89 5C 24 10 48 89 6C 24 18 57 48 83 EC 30 48 8B F9 8B EA", &CPortal_Player__ChangeTeam,
	static_cast<bool(*)(CPortal_Player*, int)>(&CPortal_Player::ChangeTeam));
