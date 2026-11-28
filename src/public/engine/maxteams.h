//=============================================================================//
//
// Purpose: Team limit of the SDK's team patches, shared by the engine.dll,
//          server_local.dll and client.dll patch sets (docs/re/teams.md).
//
// The stock TFO 2017 build creates 14 teams (0 unassigned, 1 spectator,
// 2 IMC, 3 Militia, 4 both, 5 Spectre/neutral, 6..13 Survival) and sizes its
// per-team storage for 16 (game DLLs) or 19 (engine). The SDK creates
// TEAM_COUNT_SDK teams and moves every per-team storage that a team number
// past the stock size would overrun. Every team bitmask stays 32 bits wide,
// so TEAM_COUNT_SDK must not exceed 32.
//
//=============================================================================//
#ifndef PUBLIC_ENGINE_MAXTEAMS_H
#define PUBLIC_ENGINE_MAXTEAMS_H

// Teams the server creates and every patched per-team storage holds.
constexpr int TEAM_COUNT_SDK = 32;

// Stock values of the TFO 2017 build.
constexpr int TEAM_COUNT_STOCK = 14;        // team_manager entities CR1MPGameRules creates.
constexpr int TEAM_ARRAY_STOCK = 16;        // per-team arrays of server_local.dll and client.dll.
constexpr int TEAM_ARRAY_ENGINE_STOCK = 19; // per-team arrays of engine.dll (sized by the slot count).

// Teams with a bit in the minimap visibility masks (bits 0..13; player bits
// follow at entindex + 13). The SDK keeps that layout: per-team minimap
// visibility exists for these teams only, as in Respawn's late-2017 build.
constexpr int TEAM_COUNT_MINIMAP_MASK = 14;

// First Survival team (TEAM_SURVIVAL0 of the scripts).
constexpr int TEAM_SURVIVAL_FIRST = 6;

static_assert(TEAM_COUNT_SDK <= 32, "team bitmasks are 32 bits wide; DT_PlayerResource m_iTeam (6 bits, signed) holds teams up to 31");
static_assert(TEAM_COUNT_SDK >= TEAM_ARRAY_ENGINE_STOCK, "the SDK limit must not lower a stock array size");

#endif // PUBLIC_ENGINE_MAXTEAMS_H
