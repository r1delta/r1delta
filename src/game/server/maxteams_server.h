//=============================================================================//
//
// Purpose: TEAM_COUNT_SDK teams (public/engine/maxteams.h) in
//          server_local.dll: the SDK-owned per-team storage that replaces
//          the game's 16-entry arrays (game/server/maxteams_server.cpp,
//          docs/re/teams.md).
//
//=============================================================================//
#ifndef SERVER_MAXTEAMS_SERVER_H
#define SERVER_MAXTEAMS_SERVER_H
#include "tier0/platform.h"
#include "public/engine/maxteams.h"

class CBaseEntity;

// Team numbers the stock code skips in the spotting and spawn point logic.
constexpr int SV_TEAMS_FIRST_PLAYABLE = 2;

//-----------------------------------------------------------------------------
// Purpose: per-team spawn point data, the stock CTeamSpawnPoint member array
//          'TeamData[16]' at +0x66C (0x30 bytes per team) [INFERENCE: field
//          names from the debug overlay strings of 0x21ECD0]
//-----------------------------------------------------------------------------
struct SvSpawnPointTeamData_t
{
	float m_flAllyScore[3];    // +0x00 the team's members near the point, per TeamData category
	float m_flEnemyScore[3];   // +0x0C sum over the other teams
	float m_flNearestAlly[3];  // +0x18 distance of the team's nearest member, per category
	float m_flNearestEnemy[3]; // +0x24 minimum over the other teams
};
static_assert(sizeof(SvSpawnPointTeamData_t) == 0x30);

// TeamData of a CTeamSpawnPoint for every team, updated as the game's
// CTeamSpawnPoint update (0x21FA00) does; null when the entity has no handle
// slot. Valid until the entity's handle slot is reused.
SvSpawnPointTeamData_t* SvTeams_GetSpawnPointTeamData(CBaseEntity* const pSpawnPoint);

#endif // SERVER_MAXTEAMS_SERVER_H
