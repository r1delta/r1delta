//=============================================================================//
//
// Purpose: Server client command fallback chain (SEC-18, GAME-14).
//
// 'sub_1800DAE10' (the server's client command dispatch) calls the script
// handler first. The wpatch at server_local.dll+0xDAE4B turns the jump taken
// when the script handler handled the command into an unconditional one, so a
// command the script handler declined ends there: no built-in command
// (killtarget, te, bugpause, ...), no game rules handler, no "Unknown
// command". The handler is wrapped so the commands the game itself relies on
// still work, in the order the game's own handler chain runs them:
//  1. the script ClientCommand callbacks (the original handler);
//  2. the player's commands (spec_prev, spec_next, spec_mode, playerperf);
//  3. the voice manager's (vban, VModEnable), as the stock caller 0x15D460
//     does: only for a player entity;
//  4. 'resetidletimer'.
// Everything else is ignored.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "game/server/clientcommand.h"
#include "game/server/vehicle_tuning.h"
#include "game/server/baseentity.h"
#include "game/server/player.h"
#include "game/shared/voice_gamemgr.h"


constexpr char CLIENTCOMMAND_RESETIDLETIMER[] = "resetidletimer";
constexpr char CLIENTCOMMAND_BUGGY_UNSTUCK[] = "buggy_unstuck";

//-----------------------------------------------------------------------------
// Purpose: the client command handler; true when the command was handled
// Input  : *pPlayer - the player that sent the command
//          *pArgs - the command
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(HandleSquirrelClientCommand, "server_local.dll + 0x2820A0 : 40 55 41 56 48 81 EC 98 00 00 00 4C 8B F2 48 8B E9 48 85 C9 75 0D 32 C0",
	[](auto& hook, CBaseEntity* pPlayer, const CCommand* pArgs) -> bool
{
	if (hook.Original(pPlayer, pArgs))
		return true;

	if (!pPlayer || !pArgs)
		return false;

	if (pPlayer->IsPlayer())
	{
		if (_stricmp(pArgs->Arg(0), CLIENTCOMMAND_BUGGY_UNSTUCK) == 0)
			return VehicleTuning_HandleUnstuck(static_cast<CBasePlayer*>(pPlayer));

		if (static_cast<CBasePlayer*>(pPlayer)->CBasePlayer::ClientCommand(*pArgs))
			return true;

		if (g_pVoiceGameMgr->ClientCommand(pPlayer, pArgs))
			return true;
	}

	if (_stricmp(pArgs->Arg(0), CLIENTCOMMAND_RESETIDLETIMER) == 0)
	{
		v_CC_ResetIdleTimer();
		return true;
	}

	return false;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VClientCommand, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x0DB210, "48 83 EC 28 8B 05 ?? ?? ?? ?? FF C0 85 C0 7E 73 48 8B 0D").GetPtr(v_CC_ResetIdleTimer);
	LogFunAdr("CC_ResetIdleTimer", v_CC_ResetIdleTimer);
});
