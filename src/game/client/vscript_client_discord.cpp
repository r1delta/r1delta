//=============================================================================//
//
// Purpose: Client script reports the match state to Discord; this does
//          nothing when Discord is not running.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "discordsdk/discord.h"
#include "discordsdk/discord_invite.h"

#include <ctime>


// The lobby has no match end to count down to.
static const char LOBBY_MAP_NAME[] = "mp_lobby";

//-----------------------------------------------------------------------------
// Purpose: fields every activity starts with
//-----------------------------------------------------------------------------
static void Discord_InitActivity(DiscordActivity& activity)
{
	memset(&activity, 0, sizeof(activity));
	Discord_SetField(activity.name, DISCORD_ACTIVITY_NAME);
	activity.type = DiscordActivityType_Playing;
	activity.supported_platforms = DiscordActivitySupportedPlatformFlags_Desktop;
}


struct DiscordMatchInfo_t
{
	std::string m_svMapName;
	std::string m_svGameMode;
	std::string m_svMapDisplayName;
	std::string m_svPlaylistDisplayName;
	SQInteger m_nPlayerCount = 0;
	SQInteger m_nMaxPlayers = 0;
	SQFloat m_flEndTime = 0.0f;
};

//-----------------------------------------------------------------------------
// Purpose: reads the keys of the match table the presence uses
//-----------------------------------------------------------------------------
static void Discord_ReadMatchTable(HSQUIRRELVM v, const SQInteger nTableIndex, DiscordMatchInfo_t& info)
{
	sq_push(v, nTableIndex);
	sq_pushnull(v); // Iterator.

	while (SQ_SUCCEEDED(sq_next(v, -2)))
	{
		const SQChar* pszKey = nullptr;

		if (sq_gettype(v, -2) == OT_STRING && SQ_SUCCEEDED(sq_getstring(v, -2, &pszKey)))
		{
			const SQChar* pszValue = nullptr;

			switch (sq_gettype(v, -1))
			{
			case OT_STRING:
				sq_getstring(v, -1, &pszValue);

				if (strcmp(pszKey, "map_name") == 0)
					info.m_svMapName = pszValue;
				else if (strcmp(pszKey, "game_mode") == 0)
					info.m_svGameMode = pszValue;
				else if (strcmp(pszKey, "map_display_name") == 0)
					info.m_svMapDisplayName = pszValue;
				else if (strcmp(pszKey, "playlist_display_name") == 0)
					info.m_svPlaylistDisplayName = pszValue;
				break;

			case OT_INTEGER:
				if (strcmp(pszKey, "max_players") == 0)
					sq_getinteger(v, -1, &info.m_nMaxPlayers);
				else if (strcmp(pszKey, "player_count") == 0)
					sq_getinteger(v, -1, &info.m_nPlayerCount);
				break;

			case OT_FLOAT:
				if (strcmp(pszKey, "end_time") == 0)
					sq_getfloat(v, -1, &info.m_flEndTime);
				break;

			default:
				break;
			}
		}

		sq_pop(v, 2); // Key and value.
	}

	sq_pop(v, 2); // Iterator and table.
}

//-----------------------------------------------------------------------------
// Purpose: in-match presence with a join secret
// Input  : data - map_name, game_mode, playlist, map_display_name,
//                 playlist_display_name, max_players, player_count, team,
//                 end_time (seconds left)
//          init - the match started: the elapsed time starts now
//-----------------------------------------------------------------------------
static SQInteger ClientScript_SendDiscordClient(HSQUIRRELVM v)
{
	if (!Discord_IsRunning())
		return 0;

	if (sq_gettype(v, 2) != OT_TABLE)
	{
		Warning(eDLL_T::CLIENT, "SendDiscordClient: argument 1 is not a table\n");
		return 0;
	}

	SQBool bInit = false;

	if (sq_gettype(v, 3) == OT_BOOL)
		sq_getbool(v, 3, &bInit);

	DiscordMatchInfo_t info;
	Discord_ReadMatchTable(v, 2, info);

	DiscordActivity activity;
	Discord_InitActivity(activity);
	Discord_SetField(activity.details, info.m_svPlaylistDisplayName.c_str());
	Discord_SetField(activity.state, info.m_svGameMode.c_str());
	Discord_SetField(activity.assets.large_image, info.m_svMapName.c_str());
	Discord_SetField(activity.assets.large_text, info.m_svMapDisplayName.c_str());
	Discord_SetField(activity.assets.small_image, DISCORD_LOGO_IMAGE);
	Discord_SetField(activity.assets.small_text, DISCORD_ACTIVITY_NAME);

	const time_t nNow = time(nullptr);

	if (bInit)
		activity.timestamps.start = static_cast<DiscordTimestamp>(nNow);

	if (info.m_flEndTime != 0.0f && info.m_svMapName != LOBBY_MAP_NAME)
		activity.timestamps.end = static_cast<DiscordTimestamp>(nNow + static_cast<time_t>(info.m_flEndTime));

	const std::string svSecret = Discord_CreateJoinSecret();

	Discord_SetField(activity.party.id, ("delta_" + svSecret).c_str());
	activity.party.privacy = DiscordActivityPartyPrivacy_Private;
	activity.party.size.current_size = static_cast<int32>(info.m_nPlayerCount);
	activity.party.size.max_size = static_cast<int32>(info.m_nMaxPlayers);

	if (!svSecret.empty())
		Discord_SetField(activity.secrets.join, svSecret.c_str());

	Discord_UpdateActivity(activity);
	return 0;
}


static void DiscordScript_RegisterClientFunctions(CSquirrelVM* const s)
{
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, SendDiscordClient, "Send discord client", "void", "table data, bool init", "..", 3);
}



ON_DLL_LOAD_CLIENT("client.dll", VDiscordScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &DiscordScript_RegisterClientFunctions);
});
