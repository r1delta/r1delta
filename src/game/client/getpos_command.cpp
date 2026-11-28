//=============================================================================//
//
// Purpose: Prints the position the 'getpos' and 'getpos_exact' commands dump.
//
// -----------------------------------------------------------------------------
// The retail callback (client.dll+0x322730, registered for both commands)
// fills its position and angle locals from the main view and, for
// 'getpos_exact' or 'getpos 2', from the local player, and returns: every
// Warning of the Source implementation was compiled out. The replacement
// prints one "setpos x y z;setang p y r" line that 'setpos' and 'setang'
// accept. The retail helper (client.dll+0x322570) indexes the main view and
// the local player table with the engine's active split screen slot, which is
// -1 for a command run outside a slot scope; the TFO client has one local
// player, so slot 0 is read here.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "game/client/c_baseplayer.h"

static const float* g_pMainViewOrigin;
static const float* g_pMainViewAngles;

// Split screen slot of the one local player.
constexpr int GETPOS_LOCAL_SLOT = 0;

constexpr int GETPOS_EXACT_ARG = 2;

//-----------------------------------------------------------------------------
// Purpose: whether the command asks for the local player's absolute position
//-----------------------------------------------------------------------------
static bool GetPos_WantsExact(const CCommand& args)
{
	return (args.ArgC() == 2 && atoi(args.Arg(1)) == GETPOS_EXACT_ARG) || _stricmp(args.Arg(0), "getpos_exact") == 0;
}


//-----------------------------------------------------------------------------
// Purpose: 'getpos' / 'getpos_exact'
//-----------------------------------------------------------------------------
DECLARE_HOOK(GetPosCommand,
	"client.dll + 0x322730 : 40 53 48 83 EC 40 45 33 C9 4C 8D 44 24 20 48 8D 54 24 30 48 8B D9",
	[](auto&, const CCommand& args) -> void
{
	float vecOrigin[3];
	float vecAngles[3];

	memcpy(vecOrigin, g_pMainViewOrigin + 3 * GETPOS_LOCAL_SLOT, sizeof(vecOrigin));
	memcpy(vecAngles, g_pMainViewAngles + 3 * GETPOS_LOCAL_SLOT, sizeof(vecAngles));

	if (GetPos_WantsExact(args))
	{
		C_BasePlayer* const pPlayer = C_BasePlayer::GetLocalPlayer(GETPOS_LOCAL_SLOT);

		if (pPlayer)
		{
			memcpy(vecOrigin, &pPlayer->GetAbsOrigin(), sizeof(vecOrigin));
			memcpy(vecAngles, &pPlayer->GetAbsAngles(), sizeof(vecAngles));
		}
	}

	Msg(eDLL_T::CLIENT, "setpos %f %f %f;setang %f %f %f\n",
		vecOrigin[0], vecOrigin[1], vecOrigin[2], vecAngles[0], vecAngles[1], vecAngles[2]);
});

ON_DLL_LOAD_CLIENT("client.dll", GetPosViewBindings, [](CModule& module)
{
	g_pMainViewOrigin = module.Offset(0x11DFF88).RCast<const float*>();
	g_pMainViewAngles = module.Offset(0x11E0050).RCast<const float*>();
});
