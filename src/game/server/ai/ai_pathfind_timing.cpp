//=============================================================================//
//
// Purpose: Times the server's node route search. The detour only measures
//          the call; arguments and result pass through unchanged.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include <chrono>
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "game/server/ai_network.h"
#include "game/server/ai_networkmanager.h"

class CAI_Pathfinder;
struct AI_Waypoint_t;

static ConVar ai_path_timing_log_ms("ai_path_timing_log_ms", "0", FCVAR_GAMEDLL,
	"Logs every AI node route search that takes longer than this many milliseconds (0: off)");

// Searches since the last 'ai_path_timing' print (server main thread only).
static int64 s_nSearches = 0;
static int64 s_nFailed = 0;
static double s_flTotalMs = 0.0;
static double s_flMaxMs = 0.0;
static int s_nMaxStart = -1;
static int s_nMaxEnd = -1;

//-----------------------------------------------------------------------------
// Purpose: the timed route search
//-----------------------------------------------------------------------------
DECLARE_HOOK(VAI_PathfindTiming,
	"server_local.dll + 0x36F910 : 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 70 01 00 00",
	[](auto& hook, CAI_Pathfinder* pPathfinder, int nStartID, int nEndID) -> AI_Waypoint_t*
{
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	AI_Waypoint_t* const pResult = hook.Original(pPathfinder, nStartID, nEndID);
	const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	++s_nSearches;
	s_nFailed += pResult ? 0 : 1;
	s_flTotalMs += flMs;

	if (flMs > s_flMaxMs)
	{
		s_flMaxMs = flMs;
		s_nMaxStart = nStartID;
		s_nMaxEnd = nEndID;
	}

	const float flLogMs = ai_path_timing_log_ms.GetFloat();

	if (flLogMs > 0.0f && flMs > flLogMs)
	{
		Msg(eDLL_T::SERVER, "ai_path_timing: route %d -> %d took %.2f ms (%s)\n",
			nStartID, nEndID, flMs, pResult ? "found" : "no route");
	}

	return pResult;
});

//-----------------------------------------------------------------------------
// Purpose: prints and resets the search statistics
//-----------------------------------------------------------------------------
static void AI_PathTiming_f(const CCommand& /*args*/)
{
	const CAI_Network* const pNetwork = AI_GetBigNet();

	Msg(eDLL_T::SERVER, "ai_path_timing: %lld searches (%lld without a route), total %.2f ms, mean %.3f ms, "
		"longest %.2f ms (%d -> %d); %d nodes\n",
		s_nSearches, s_nFailed, s_flTotalMs, s_nSearches ? s_flTotalMs / static_cast<double>(s_nSearches) : 0.0,
		s_flMaxMs, s_nMaxStart, s_nMaxEnd, pNetwork ? pNetwork->m_iNumNodes : 0);

	s_nSearches = 0;
	s_nFailed = 0;
	s_flTotalMs = 0.0;
	s_flMaxMs = 0.0;
	s_nMaxStart = -1;
	s_nMaxEnd = -1;
}

static ConCommand ai_path_timing("ai_path_timing", AI_PathTiming_f,
	"Prints and resets the AI node route search timing (count, total, mean, longest)", FCVAR_GAMEDLL);

