//=============================================================================//
//
// Purpose: R1Delta's host settings: variables the content's server, lobby
//          and vote scripts read, and the last hosted map and mode the lobby
//          menus preselect. Registered in the client (which hosts listen
//          servers) and the dedicated server.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/host.h"

//-----------------------------------------------------------------------------
// Settings read by scripts
//-----------------------------------------------------------------------------
static ConVar riff_floorislava("riff_floorislava", "0", FCVAR_HIDDEN, "Enable floor is lava mode");
static ConVar delta_ui_server_filter("delta_ui_server_filter", "0", FCVAR_NONE, "Script managed vgui filter convar");
static ConVar delta_autoBalanceTeams("delta_autoBalanceTeams", "1", FCVAR_NONE, "Whether to autobalance teams on death/private match/lobby start. Managed by script");
static ConVar delta_return_to_lobby("delta_return_to_lobby", "1", FCVAR_NONE, "Return to lobby after a game");
static ConVar delta_allow_empty_server("delta_allow_empty_server", "1", FCVAR_NONE, "Allow matches with no players.");
static ConVar delta_skip_waiting_for_players("delta_skip_waiting_for_players", "0", FCVAR_NONE, "Skip waiting for players.");

static ConVar delta_vote_allowed("delta_vote_allowed", "1", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Allow voting?");
static ConVar delta_vote_timer_duration("delta_vote_timer_duration", "12.0", FCVAR_GAMEDLL | FCVAR_REPLICATED, "How long to allow voting on an issue");
static ConVar delta_vote_failure_timer("delta_vote_failure_timer", "300.0", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Vote failure cooldown");
static ConVar delta_vote_creation_timer("delta_vote_creation_timer", "150.0", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Vote creation cooldown");
static ConVar delta_vote_holder_may_vote_no("delta_vote_holder_may_vote_no", "1", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Vote holder may vote no");
static ConVar delta_vote_next_map("delta_vote_next_map", "", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Next voted map.");
static ConVar delta_vote_next_mode("delta_vote_next_mode", "", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Next voted gamemode.");

//-----------------------------------------------------------------------------
// Last hosted map and mode. As in the original, each stores the value its
// source convar had before the change (the map that was hosted before the
// current one); the lobby map is never stored.
//-----------------------------------------------------------------------------
static ConVar host_mostRecentGamemode("host_mostRecentGamemode", "", FCVAR_HIDDEN, "Stores the last gamemode set via mp_gamemode.");
static ConVar host_mostRecentMap("host_mostRecentMap", "", FCVAR_HIDDEN, "Stores the last map set via host_map, excluding mp_lobby.");

static constexpr char HOST_LOBBY_MAP[] = "mp_lobby.bsp";
static constexpr char HOST_MAP_EXTENSION[] = ".bsp";

//-----------------------------------------------------------------------------
// Purpose: stores a map name without its '.bsp' extension
//-----------------------------------------------------------------------------
static void HostRecent_StoreMap(const char* const pszMap)
{
	string svMap = pszMap;
	constexpr size_t nExtensionLength = sizeof(HOST_MAP_EXTENSION) - 1;

	if (svMap.size() >= nExtensionLength && svMap.compare(svMap.size() - nExtensionLength, nExtensionLength, HOST_MAP_EXTENSION) == 0)
		svMap.resize(svMap.size() - nExtensionLength);

	host_mostRecentMap.SetValue(svMap.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: observes every convar change; mp_gamemode and host_map are the
//          engine's, so their changes only arrive through this callback
//-----------------------------------------------------------------------------
static void HostRecent_ConVarChanged(IConVar* pVar, const char* pszOldValue, float /*flOldValue*/)
{
	const char* const pszName = pVar->GetName();
	const char* const pszOld = pszOldValue ? pszOldValue : "";

	if (strcmp(pszName, "mp_gamemode") == 0)
	{
		host_mostRecentGamemode.SetValue(pszOld);
	}
	else if (strcmp(pszName, "host_map") == 0)
	{
		if (*pszOld && strcmp(pszOld, HOST_LOBBY_MAP) != 0)
			HostRecent_StoreMap(pszOld);
	}
}

static void HostRecent_OnHostInit()
{
	g_pCVar->InstallGlobalChangeCallback(&HostRecent_ConVarChanged);
}

static const bool s_bHostRecentRegistered = (Host_AddInitCallback(&HostRecent_OnHostInit), true);
