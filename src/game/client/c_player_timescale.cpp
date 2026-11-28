//=============================================================================//
//
// Purpose: host_timescale applies to the local player's movement.
//
// -----------------------------------------------------------------------------
// The engine scales the game's frame time by host_timescale, but the client
// builds each user command from the unscaled input sample time, so with
// host_timescale set the world slows down while the player still moves at
// full speed. The sample time passed to C_Player::CreateMove is multiplied by
// host_timescale, as the original R1Delta did on the 2015 client.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "game/client/c_baseplayer.h"

static bool(*C_Player__CreateMove)(C_BasePlayer*, float, CUserCmd*, bool);

//-----------------------------------------------------------------------------
// Purpose: host_timescale, 1 until the convar exists
//-----------------------------------------------------------------------------
static float PlayerTimescale_HostTimescale()
{
	static ConVar* s_pHostTimescale = nullptr;
	if (!s_pHostTimescale && g_pCVar)
		s_pHostTimescale = g_pCVar->FindVar("host_timescale");

	return s_pHostTimescale ? s_pHostTimescale->GetFloat() : 1.0f;
}

bool C_BasePlayer::CreateMove(C_BasePlayer* const pPlayer, const float flInputSampleTime, CUserCmd* const pCmd, const bool bActive)
{
	return C_Player__CreateMove(pPlayer, flInputSampleTime * PlayerTimescale_HostTimescale(), pCmd, bActive);
}

DECLARE_HOOK(PlayerTimescaleCreateMove,
	"client.dll + 0x112990 : 48 8B C4 44 88 48 20 55 56 57 41 54 41 55 41 56 41 57 48 8D 68 A1 48 81 EC 00 01 00 00",
	&C_Player__CreateMove, static_cast<decltype(C_Player__CreateMove)>(&C_BasePlayer::CreateMove));
