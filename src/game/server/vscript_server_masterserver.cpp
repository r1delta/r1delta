//=============================================================================//
//
// Purpose: SERVER script heartbeat collection for the master server.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "vscript/vscript.h"
#include "networksystem/masterserver_internal.h"

static constexpr int MASTERSERVER_MAX_SCRIPT_PLAYERS = 128;

//-----------------------------------------------------------------------------
// Purpose: reads the string or integer on top of the stack
//-----------------------------------------------------------------------------
static bool Script_TopString(HSQUIRRELVM v, std::string& svValue)
{
	if (sq_gettype(v, -1) != OT_STRING)
		return false;

	const SQChar* pszValue = nullptr;
	if (SQ_FAILED(sq_getstring(v, -1, &pszValue)) || !pszValue)
		return false;

	svValue.assign(pszValue, static_cast<size_t>(sq_getsize(v, -1)));
	return true;
}

static bool Script_TopInteger(HSQUIRRELVM v, int& nValue)
{
	if (sq_gettype(v, -1) != OT_INTEGER)
		return false;

	SQInteger nInteger = 0;
	if (SQ_FAILED(sq_getinteger(v, -1, &nInteger)))
		return false;

	nValue = nInteger;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: reads a {name, gen, lvl, team} table on top of the stack
// Output : false if the table has none of the keys
//-----------------------------------------------------------------------------
static bool MasterServer_ReadPlayerTable(HSQUIRRELVM v, MasterServerPlayer_t& player)
{
	if (sq_gettype(v, -1) != OT_TABLE)
		return false;

	const SQInteger nTable = sq_gettop(v);
	bool bParsedAny = false;

	sq_pushnull(v);
	while (SQ_SUCCEEDED(sq_next(v, nTable)))
	{
		// Key at -2, value at -1.
		std::string svKey;
		sq_push(v, -2);
		const bool bHasKey = Script_TopString(v, svKey);
		sq_pop(v, 1);

		if (bHasKey)
		{
			if (svKey == "name")
				bParsedAny |= Script_TopString(v, player.m_svName);
			else if (svKey == "gen")
				bParsedAny |= Script_TopInteger(v, player.m_nGen);
			else if (svKey == "lvl")
				bParsedAny |= Script_TopInteger(v, player.m_nLevel);
			else if (svKey == "team")
				bParsedAny |= Script_TopInteger(v, player.m_nTeam);
		}

		sq_pop(v, 2);
	}
	sq_pop(v, 1);

	return bParsedAny;
}

//-----------------------------------------------------------------------------
// Purpose: reads the players array on top of the stack
//-----------------------------------------------------------------------------
static void MasterServer_ReadPlayersArray(HSQUIRRELVM v, std::vector<MasterServerPlayer_t>& players)
{
	const SQInteger nArray = sq_gettop(v);

	sq_pushnull(v);
	while (SQ_SUCCEEDED(sq_next(v, nArray)))
	{
		MasterServerPlayer_t player;
		if (players.size() < MASTERSERVER_MAX_SCRIPT_PLAYERS && MasterServer_ReadPlayerTable(v, player))
			players.push_back(std::move(player));

		sq_pop(v, 2);
	}
	sq_pop(v, 1);
}

//-----------------------------------------------------------------------------
// Purpose: reads the heartbeat table at a stack index
// Output : false if the table has none of the known keys
//-----------------------------------------------------------------------------
static bool MasterServer_ReadHeartbeatTable(HSQUIRRELVM v, const SQInteger nTable, MasterServerHeartbeat_t& heartbeat)
{
	bool bParsedAny = false;

	sq_pushnull(v);
	while (SQ_SUCCEEDED(sq_next(v, nTable)))
	{
		std::string svKey;
		sq_push(v, -2);
		const bool bHasKey = Script_TopString(v, svKey);
		sq_pop(v, 1);

		if (bHasKey)
		{
			int nHasAuth = 0;

			if (svKey == "host_name")
				bParsedAny |= Script_TopString(v, heartbeat.m_svHostName);
			else if (svKey == "map_name")
				bParsedAny |= Script_TopString(v, heartbeat.m_svMapName);
			else if (svKey == "game_mode")
				bParsedAny |= Script_TopString(v, heartbeat.m_svGameMode);
			else if (svKey == "playlist")
				bParsedAny |= Script_TopString(v, heartbeat.m_svPlaylist);
			else if (svKey == "playlist_display_name")
				bParsedAny |= Script_TopString(v, heartbeat.m_svPlaylistDisplayName);
			else if (svKey == "max_players")
				bParsedAny |= Script_TopInteger(v, heartbeat.m_nMaxPlayers);
			else if (svKey == "has_auth")
				bParsedAny |= Script_TopInteger(v, nHasAuth); // Sent from delta_online_auth_enable instead.
			else if (svKey == "players" && sq_gettype(v, -1) == OT_ARRAY)
			{
				heartbeat.m_Players.clear();
				MasterServer_ReadPlayersArray(v, heartbeat.m_Players);
				bParsedAny = true;
			}
		}

		sq_pop(v, 2);
	}
	sq_pop(v, 1);

	return bParsedAny;
}

//-----------------------------------------------------------------------------
// Purpose: hands the heartbeat table to the master server client
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SendDataToCppServer(HSQUIRRELVM v)
{
	MasterServerHeartbeat_t heartbeat;

	if (!MasterServer_ReadHeartbeatTable(v, 2, heartbeat) && IsDedicated())
	{
		static bool s_bWarned = false;

		if (!s_bWarned)
		{
			s_bWarned = true;
			Warning(eDLL_T::SERVER, "GetServerHeartbeat: R1O heartbeat table parse failed; using shared cvar fallbacks\n");
		}
	}

	MasterServer_UpdateHeartbeat(heartbeat);
	return 0;
}


//-----------------------------------------------------------------------------
// Purpose: native registration
//-----------------------------------------------------------------------------
static void MasterServer_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SendDataToCppServer, "Hands the heartbeat table to the master server client",
		"void", "( table data )", ".t", 2);
}


ON_DLL_LOAD("launcher.dll", VMasterServerScriptServerPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &MasterServer_RegisterServerFunctions);
});
