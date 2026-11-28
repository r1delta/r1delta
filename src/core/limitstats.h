//=============================================================================//
//
// Purpose: High-water marks of the fixed buffers that fill with the player
//          and entity count (docs/re/entity_limits.md 5.3, M2 to M5;
//          docs/PLAYERS64.md).
//
// Off unless the game is started with '-limitstats': native engine, game and
// material-system owners feed these SDK counters only while enabled. Samples are
// recorded from any thread; new maxima are logged from the main thread at
// most once per second, and 'delta_limit_stats' prints every maximum
// ('delta_limit_stats reset' clears them).
//
//=============================================================================//
#ifndef CORE_LIMITSTATS_H
#define CORE_LIMITSTATS_H

#include "tier0/platform.h"

constexpr const char* LIMITSTATS_PARM = "-limitstats";

enum class LimitStat_t : int
{
	// Server: bytes written into the per-client snapshot buffer (160,000 bytes
	// inline in each CGameClient), for full updates and delta snapshots, to
	// real clients and to bots (bots only receive snapshots with sv_stressbots 1).
	SNAPSHOT_FULL_CLIENT = 0,
	SNAPSHOT_DELTA_CLIENT,
	SNAPSHOT_FULL_BOT,
	SNAPSHOT_DELTA_BOT,

	// Client: bytes held in the 4 MiB entity delta ring.
	CLIENT_DELTA_RING,
	// Client: bone-to-world bytes of one DrawModels call (bone matrix stack).
	CLIENT_BONE_STACK,
	// Client: bytes of the material system's 32 MiB render ring that the render
	// thread has not consumed yet, and the frames it is behind.
	RENDER_RING_IN_FLIGHT,
	RENDER_RING_FRAMES_BEHIND,

	COUNT
};

// True when the game was started with LIMITSTATS_PARM.
bool LimitStats_Enabled();

// Registers the per-frame logger; called when native engine callbacks attach.
void LimitStats_Start();

// Records one sample (any thread). 'nCapacity' is the size of the buffer the
// value is measured against; 'nDetail' is printed with a new maximum (for
// snapshots the client slot).
void LimitStats_Record(const LimitStat_t stat, const int64 nValue, const int64 nCapacity, const int nDetail);

#endif // CORE_LIMITSTATS_H
