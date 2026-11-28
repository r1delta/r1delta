//=============================================================================//
//
// Purpose: Server commands: noclip, and key/value pairs for ent_create
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host_cmd.h"
#include "game/server/baseentity.h"
#include "game/server/server_commands.h"
#include "game/server/util_server.h"
#include "game/server/player.h"


constexpr int NOCLIP_PRINT_DEST = 0; // ClientPrint destination for "noclip OFF", as in the original R1Delta


//-----------------------------------------------------------------------------
// Purpose: noclip for the player that runs the command: toggles without an
//          argument, 'noclip 1' / 'noclip 0' set it
//-----------------------------------------------------------------------------
static void Noclip_f(const CCommand& args)
{
	CBaseEntity* const pPlayer = UTIL_GetCommandClient();

	if (!pPlayer)
		return;

	const bool bNoclip = pPlayer->GetMoveType() == MOVETYPE_NOCLIP;
	const bool bEnable = args.ArgC() >= 2 ? atoi(args.Arg(1)) != 0 : !bNoclip;

	if (bEnable && !bNoclip)
	{
		v_EnableNoClip(pPlayer);
	}
	else if (!bEnable && bNoclip)
	{
		pPlayer->SetMoveType(MOVETYPE_WALK, MOVECOLLIDE_DEFAULT);
		v_ClientPrint(pPlayer, NOCLIP_PRINT_DEST, "noclip OFF\n");
	}
}

static ConCommand noclip("noclip", Noclip_f, "Toggles NOCLIP mode.", FCVAR_GAMEDLL | FCVAR_CHEAT);


ON_DLL_LOAD("server_local.dll", VServerCommands, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x0DAC70, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 8B 01 33 F6").GetPtr(v_EnableNoClip);
	Module_CheckedRVA(g_ServerDll, 0x25D680, "48 85 C9 0F 84 BC 00 00 00 48 8B C4 57 48 81 EC 80 00 00 00").GetPtr(v_ClientPrint);
	LogFunAdr("EnableNoClip", v_EnableNoClip);
	LogFunAdr("ClientPrint", v_ClientPrint);
});
