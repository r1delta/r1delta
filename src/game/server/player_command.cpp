//=============================================================================//
// Purpose: Server player command execution with the shared command-time budget.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/player_command.h"
#include "game/server/server_usercmd.h"

static int64(*CPlayerMove__RunCommand)(CPlayerMove* thisptr, CBaseEntity* pPlayer, void* pUserCmd, void* pMoveHelper);

int64 CPlayerMove::RunCommand(CBaseEntity* pPlayer, void* pUserCmd, void* pMoveHelper)
{
	if (!UserCmd_ShouldRunCommand(pPlayer, pUserCmd))
		return 0;

	return CPlayerMove__RunCommand(this, pPlayer, pUserCmd, pMoveHelper);
}
DECLARE_HOOK(VServerRunCommand, "server_local.dll + 0x514F00 : 48 8B C4 48 89 58 08 48 89 70 10 48 89 78 18 55", &CPlayerMove__RunCommand, &CPlayerMove::RunCommand);
