//=============================================================================//
//
// Purpose: Server script access to per-player persistent data.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "game/server/util_server.h"
#include "game/server/vscript_server_util.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata_server.h"
#include "game/shared/persistentdata_slots.h"
#include "game/shared/vscript_shared.h"
#include "public/engine/maxplayers.h"

struct ScriptPlayerSlot_t
{
	int m_nSlot = -1;
	bool m_bReplay = false;
};

static bool PData_ResolveScriptPlayer(HSQUIRRELVM v, ScriptPlayerSlot_t& player, const char*& pszError)
{
	const CBaseEntity* const pEntity = Script_GetServerEntity(v, 2);

	if (!pEntity)
	{
		pszError = "player is null";
		return false;
	}

	player.m_nSlot = UTIL_GetPlayerSlot(pEntity);

	// The replay player's edict follows the client slots (entity 19 with
	// maxplayers below 19), so the slot search above does not find it.
	const int nReplaySlot = PersistentDataSlots::ReplayPlayerSlot(MaxPlayers_GetServerSlotCount());
	if (player.m_nSlot < 0 && pEntity == UTIL_GetEntityByIndex(nReplaySlot + 1))
		player.m_nSlot = nReplaySlot;

	player.m_bReplay = PersistentDataSlots::IsReplayPlayerSlot(player.m_nSlot, MaxPlayers_GetServerSlotCount());

	if (!player.m_bReplay && !PersistentDataSlots::IsValidPlayerSlot(player.m_nSlot, PData_ServerMaxClients()))
	{
		pszError = "player is not an active client";
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: GetPersistentStringForClient( player, key, defaultValue )
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetPersistentStringForClient(HSQUIRRELVM v)
{
	ScriptPlayerSlot_t player;
	const char* pszError = nullptr;

	if (!PData_ResolveScriptPlayer(v, player, pszError))
		return sq_throwerror(v, pszError);

	const SQChar* pszKey = nullptr;
	const SQChar* pszDefault = nullptr;

	if (SQ_FAILED(sq_getstring(v, 3, &pszKey)) || SQ_FAILED(sq_getstring(v, 4, &pszDefault)))
		return sq_throwerror(v, "Expected key and default string parameters");

	if (!PData_IsValidUserInfo(pszKey) || !PData_IsValidUserInfo(pszDefault))
		return sq_throwerror(v, "Invalid user info key or default value.");

	string svValue;
	const bool bFound = !player.m_bReplay && PData_ServerGetCurrentValue(player.m_nSlot, pszKey, svValue);

	sq_pushstring(v, bFound ? svValue.c_str() : pszDefault, -1);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: SetPersistentStringForClient( player, key, value ); returns value
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SetPersistentStringForClient(HSQUIRRELVM v)
{
	ScriptPlayerSlot_t player;
	const char* pszError = nullptr;

	if (!PData_ResolveScriptPlayer(v, player, pszError))
		return sq_throwerror(v, pszError);

	const SQChar* pszKey = nullptr;
	const SQChar* pszValue = nullptr;

	if (SQ_FAILED(sq_getstring(v, 3, &pszKey)) || SQ_FAILED(sq_getstring(v, 4, &pszValue)))
		return sq_throwerror(v, "Expected key and value string parameters");

	if (!PData_IsValidUserInfo(pszKey) || !PData_IsValidUserInfo(pszValue))
		return sq_throwerror(v, "Invalid user info key or value.");

	if (!player.m_bReplay) // The replay entity has nothing to persist.
		PData_ServerSetCurrentValue(player.m_nSlot, pszKey, pszValue);

	sq_pushstring(v, pszValue, -1);
	return 1;
}

static SQInteger ServerScript_IsPersistentDataReady(HSQUIRRELVM v)
{
	ScriptPlayerSlot_t player;
	const char* pszError = nullptr;
	if (!PData_ResolveScriptPlayer(v, player, pszError))
		return sq_throwerror(v, pszError);
	sq_pushbool(v, player.m_bReplay || PData_ServerIsReady(player.m_nSlot) ? SQTrue : SQFalse);
	return 1;
}

void PData_RegisterServerNatives(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetPersistentStringForClient, "Get a persistent userinfo value",
		"string", "string key, string defaultValue", "..ss", 4);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SetPersistentStringForClient,
		"Set a persistent userinfo value (this does NOT replicate you will need to send the replication command)",
		"string", "string key, string value", "..ss", 4);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, IsPersistentDataReady,
		"True once the player's persistent data has arrived on the current connection",
		"bool", "entity player", "..", 2);
}
