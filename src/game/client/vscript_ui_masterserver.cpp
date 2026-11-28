//=============================================================================//
//
// Purpose: UI script natives for the master-server browser.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "networksystem/masterserver_internal.h"
//-----------------------------------------------------------------------------
// Purpose: starts a numbered server list request; the cached list is cleared
//-----------------------------------------------------------------------------
static SQInteger UIScript_DispatchServerListReq(HSQUIRRELVM /*v*/)
{
	MasterServer_RequestServerList();
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: pushes a string slot into the table on top of the stack
//-----------------------------------------------------------------------------
static void Script_NewSlotString(HSQUIRRELVM v, const SQChar* const pszKey, const std::string& svValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushstring(v, svValue.c_str(), static_cast<SQInteger>(svValue.size()));
	sq_newslot(v, -3, false);
}

static void Script_NewSlotInteger(HSQUIRRELVM v, const SQChar* const pszKey, const int nValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushinteger(v, nValue);
	sq_newslot(v, -3, false);
}

//-----------------------------------------------------------------------------
// Purpose: returns the newest answer, or null while its request is pending
//-----------------------------------------------------------------------------
static SQInteger UIScript_PollServerList(HSQUIRRELVM v)
{
	std::vector<MasterServerEntry_t> serverList;

	if (!MasterServer_PollServerList(serverList))
	{
		sq_pushnull(v);
		return 1;
	}

	sq_newarray(v, 0);

	for (const MasterServerEntry_t& server : serverList)
	{
		sq_newtable(v);
		Script_NewSlotString(v, "host_name", server.m_svHostName);
		Script_NewSlotString(v, "map_name", server.m_svMapName);
		Script_NewSlotString(v, "game_mode", server.m_svGameMode);
		Script_NewSlotInteger(v, "max_players", server.m_nMaxPlayers);
		Script_NewSlotInteger(v, "port", server.m_nPort);
		Script_NewSlotString(v, "ip", server.m_svIp);
		Script_NewSlotInteger(v, "has_password", server.m_bHasPassword ? 1 : 0);
		Script_NewSlotInteger(v, "has_auth", server.m_bHasAuth ? 1 : 0);
		Script_NewSlotString(v, "description", server.m_svDescription);
		Script_NewSlotString(v, "playlist", server.m_svPlaylist);
		Script_NewSlotString(v, "playlist_display_name", server.m_svPlaylistDisplayName);
		Script_NewSlotString(v, "version", server.m_svVersion);
		Script_NewSlotString(v, "transports", server.m_svTransports);

		sq_pushstring(v, "players", -1);
		sq_newarray(v, 0);

		for (const MasterServerPlayer_t& player : server.m_Players)
		{
			sq_newtable(v);
			Script_NewSlotString(v, "name", player.m_svName);
			Script_NewSlotInteger(v, "gen", player.m_nGen);
			Script_NewSlotInteger(v, "lvl", player.m_nLevel);
			Script_NewSlotInteger(v, "team", player.m_nTeam);
			sq_arrayappend(v, -2);
		}

		sq_newslot(v, -3, false);
		sq_arrayappend(v, -2);
	}

	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: why the newest answered request has no servers
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetServerListError(HSQUIRRELVM v)
{
	const std::string svError = MasterServer_GetServerListError();
	sq_pushstring(v, svError.c_str(), static_cast<SQInteger>(svError.size()));
	return 1;
}

static void MasterServer_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, DispatchServerListReq, "Clears the server list and starts fetching it from the master server",
		"void", "()", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, PollServerList, "Returns the answer of the newest DispatchServerListReq, null while it is pending",
		"array", "()", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetServerListError, "Returns why the newest server list answer is empty, an empty string if it is not",
		"string", "()", ".", 1);
}

ON_DLL_LOAD_CLIENT("launcher.dll", VMasterServerScriptUIPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &MasterServer_RegisterUIFunctions);
});
