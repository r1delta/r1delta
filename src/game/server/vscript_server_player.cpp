//=============================================================================//
//
// Purpose: Expose native player progression to the server VScript API
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/server/player.h"
#include "game/server/vscript_server_util.h"

//-----------------------------------------------------------------------------
// Purpose: sets the networked xp of a player
// Input  : player, xp
//-----------------------------------------------------------------------------
static SQInteger ServerScript_AddXpServer(HSQUIRRELVM v)
{
	SQInteger nXP = 0;

	if (SQ_FAILED(sq_getinteger(v, 3, &nXP)))
		return sq_throwerror(v, "xp must be an integer");

	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	static_cast<CBasePlayer*>(pPlayer)->AddXP(nXP);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: sets the networked generation of a player, clamped to 0..9
// Input  : player, gen
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SetGen(HSQUIRRELVM v)
{
	SQInteger nGen = 0;

	if (SQ_FAILED(sq_getinteger(v, 3, &nGen)))
		return sq_throwerror(v, "generation must be an integer");

	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	static_cast<CBasePlayer*>(pPlayer)->SetGeneration(nGen);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: sets whether a player plays ranked
// Input  : player, isPlayingRanked
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SetIsPlayingRanked(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	SQBool bRanked = SQFalse;

	if (SQ_FAILED(sq_getbool(v, 3, &bRanked)))
		return sq_throwerror(v, "ranked state must be a boolean");

	static_cast<CBasePlayer*>(pPlayer)->SetIsPlayingRanked(bRanked != SQFalse);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: sets the networked active burn card index of a player
// Input  : player, index
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SetActiveBurnCardIndexForPlayer(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	SQInteger nIndex = 0;

	if (SQ_FAILED(sq_getinteger(v, 3, &nIndex)))
		return sq_throwerror(v, "burn card index must be an integer");

	static_cast<CBasePlayer*>(pPlayer)->SetActiveBurnCardIndex(nIndex);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: returns the active burn card index of a player
// Input  : player
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetActiveBurnCardIndex(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	sq_pushinteger(v, static_cast<CBasePlayer*>(pPlayer)->GetActiveBurnCardIndex());
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns the platform user id of a player as a decimal string
// Input  : player
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetPlayerPlatformUserId(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	char szUserId[32];
	snprintf(szUserId, sizeof(szUserId), "%llu", static_cast<CBasePlayer*>(pPlayer)->GetPlatformUserId());

	sq_pushstring(v, szUserId, -1);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: registers the progression natives in the server VM
//-----------------------------------------------------------------------------
static void Player_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, AddXpServer, "Sets the networked xp of a player", "void", "entity player, int xp", ".Ii", 3);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SetGen, "Sets the networked generation of a player (0 to 9)", "void", "entity player, int gen", ".Ii", 3);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SetIsPlayingRanked, "Sets whether a player plays ranked", "void", "entity player, bool isPlayingRanked", ".Ib", 3);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SetActiveBurnCardIndexForPlayer, "Sets the networked active burn card index of a player", "void", "entity player, int index", ".Ii", 3);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetActiveBurnCardIndex, "Returns the active burn card index of a player", "int", "entity player", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetPlayerPlatformUserId, "Returns the platform user id of a player", "string", "entity player", ".I", 2);
}

ON_DLL_LOAD("server_local.dll", VPlayerCallbacks, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &Player_RegisterServerFunctions);
});
