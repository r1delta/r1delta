//=============================================================================//
//
// Purpose: Usercmd processing budget (anti speedhack) and sub-tick command
//          time batching
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "const.h"
#include "engine/server/vengineserver_impl.h"
#include "game/server/player.h"
#include "game/server/server_usercmd.h"
#include "game/shared/movement/movement_runtime.h"

#include <algorithm>
#include <chrono>
#include <cfloat>
#include <climits>
#include <cmath>

static ConVar sv_maxusrcmdprocessticks("sv_maxusrcmdprocessticks", "300", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Maximum accumulated server ticks available for processing user commands (0 = unlimited).");
static ConVar sv_maxusrcmdprocessticks_warning("sv_maxusrcmdprocessticks_warning", "-1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Minimum seconds between sustained usercmd budget warnings (-1 = disabled).");


// Player fields.
constexpr ptrdiff_t PLAYER_ACCUMULATED_FRAMETIME_OFFSET = 7036; // float
constexpr ptrdiff_t PLAYER_FRAMETIME_REFERENCE_OFFSET = 7040;   // float
constexpr ptrdiff_t PLAYER_PAUSED_OFFSET = 7052;                // bool



// Frame time clamp the game applies (CPlayerMove::RunCommand).
constexpr float CLAMP_SLACK_SCALE = 0.016669999808073044f;
constexpr float CLAMP_SLACK_MIN = 3.0f;
constexpr float CLAMP_SLACK_MAX = 10.0f;

constexpr size_t MAX_TRACKED_PLAYERS = 128;
constexpr unsigned int SUSTAINED_DROP_THRESHOLD = 4;
constexpr double DROP_WINDOW_SECONDS = 1.0;

//-----------------------------------------------------------------------------
// Per-player command time budget
//-----------------------------------------------------------------------------
class CUserCmdProcessingBudget
{
public:
	// Adds one tick of time, once per server tick, up to the cap.
	constexpr bool GrantForTick(const int nServerTick, const int nMaxProcessTicks, const float flIntervalPerTick)
	{
		if (m_nLastGrantedTick == nServerTick)
			return false;

		m_nLastGrantedTick = nServerTick;

		if (nMaxProcessTicks <= 0 || flIntervalPerTick <= 0.0f)
		{
			m_flRemaining = 0.0f;
			return true;
		}

		const double flMaximum = static_cast<double>(nMaxProcessTicks) * flIntervalPerTick;
		const float flMaximumTime = flMaximum >= FLT_MAX ? FLT_MAX : static_cast<float>(flMaximum);

		m_flRemaining += flIntervalPerTick;

		if (m_flRemaining > flMaximumTime)
			m_flRemaining = flMaximumTime;

		return true;
	}

	// Takes the time of one command; false when the budget does not cover it.
	constexpr bool Consume(const int nMaxProcessTicks, const float flRequired)
	{
		if (nMaxProcessTicks <= 0 || flRequired <= 0.0f)
			return true;
		if (m_flRemaining <= 0.0f)
			return false;

		if (flRequired > m_flRemaining + FLT_EPSILON)
		{
			m_flRemaining = 0.0f;
			return false;
		}

		m_flRemaining -= flRequired;

		if (m_flRemaining < 0.0f)
			m_flRemaining = 0.0f;

		return true;
	}

	constexpr float Remaining() const { return m_flRemaining; }

private:
	float m_flRemaining = 0.0f;
	int m_nLastGrantedTick = INT_MIN;
};

constexpr bool ValidateUserCmdProcessingBudget()
{
	CUserCmdProcessingBudget budget;

	for (int i = 0; i < 20; ++i)
		budget.GrantForTick(i, 16, 0.01f);
	if (budget.GrantForTick(19, 16, 0.01f))
		return false;

	for (int i = 0; i < 80; ++i)
	{
		if (!budget.Consume(16, 0.002f))
			return false;
	}

	if (budget.Consume(16, 0.002f))
		return false;

	budget.GrantForTick(20, 16, 0.01f);

	if (!budget.Consume(16, 0.006f) || !budget.Consume(16, 0.004f))
		return false;
	if (budget.Consume(16, 0.001f))
		return false;

	return budget.Consume(16, 0.0f) && budget.Consume(0, 1000.0f);
}
static_assert(ValidateUserCmdProcessingBudget());

constexpr float ResolveUserCmdProcessingTime(const float flCommandFrameTime, const float flIntervalPerTick)
{
	return flCommandFrameTime != 0.0f ? flCommandFrameTime : flIntervalPerTick;
}
static_assert(ResolveUserCmdProcessingTime(0.002f, 0.01f) == 0.002f);
static_assert(ResolveUserCmdProcessingTime(0.0f, 0.01f) == 0.01f);


constexpr float ApplyPausedNoclipFrameTime(const bool bPaused, const uint8 nMoveType,
	const bool bCheatsEnabled, const bool bNoclipDuringPause, const float flIntervalPerTick, const float flSelectedFrameTime)
{
	return bPaused && nMoveType == MOVETYPE_NOCLIP && bCheatsEnabled && bNoclipDuringPause
		? flIntervalPerTick
		: flSelectedFrameTime;
}
static_assert(ApplyPausedNoclipFrameTime(true, MOVETYPE_NOCLIP, true, true, 0.01f, 0.0f) == 0.01f);
static_assert(ApplyPausedNoclipFrameTime(true, MOVETYPE_NOCLIP, false, true, 0.01f, 0.0f) == 0.0f);

// The game still runs the command's think and advances the player's command
// clock when its movement frame time is zero; drop such commands instead.
constexpr bool ShouldProcessUserCmdLifecycle(const float flProcessingTime, const float flMovementFrameTime)
{
	return flProcessingTime <= 0.0f || flMovementFrameTime != 0.0f;
}
static_assert(ShouldProcessUserCmdLifecycle(0.001f, 0.001f));
static_assert(!ShouldProcessUserCmdLifecycle(0.001f, 0.0f));

struct UserCmdProcessingState_t
{
	const CBaseEntity* m_pPlayer = nullptr;
	CUserCmdProcessingBudget m_Budget;
	int m_nLastTouchedFrame = 0;
	double m_flDropWindowStart = 0.0;
	double m_flNextWarningTime = 0.0;
	unsigned int m_nDropsInWindow = 0;
};

static UserCmdProcessingState_t s_UserCmdStates[MAX_TRACKED_PLAYERS];

// Seconds on a monotonic clock, for the drop warning windows.
static double UserCmd_Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template<typename T>
static T PlayerField(const CBaseEntity* const pPlayer, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<const T*>(reinterpret_cast<const uint8*>(pPlayer) + nOffset);
}

//-----------------------------------------------------------------------------
// Purpose: the budget of a player; the least recently used one is reused
//-----------------------------------------------------------------------------
static UserCmdProcessingState_t& UserCmd_FindState(const CBaseEntity* const pPlayer)
{
	UserCmdProcessingState_t* pOldest = &s_UserCmdStates[0];

	for (UserCmdProcessingState_t& state : s_UserCmdStates)
	{
		if (state.m_pPlayer == pPlayer)
			return state;

		if (!state.m_pPlayer)
		{
			state.m_pPlayer = pPlayer;
			return state;
		}

		if (state.m_nLastTouchedFrame < pOldest->m_nLastTouchedFrame)
			pOldest = &state;
	}

	*pOldest = {};
	pOldest->m_pPlayer = pPlayer;
	return *pOldest;
}

static int UserCmd_GetMaxProcessTicks()
{
	return std::max(sv_maxusrcmdprocessticks.GetInt(), 0);
}

//-----------------------------------------------------------------------------
// Purpose: logs sustained drops, at most once per warning interval
//-----------------------------------------------------------------------------
static void UserCmd_RecordDrop(UserCmdProcessingState_t& state, const CBaseEntity* const pPlayer, const float flRequired)
{
	const float flWarningInterval = sv_maxusrcmdprocessticks_warning.GetFloat();

	if (flWarningInterval < 0.0f)
		return;

	const double flNow = UserCmd_Now();

	if (state.m_flDropWindowStart == 0.0 || flNow - state.m_flDropWindowStart > DROP_WINDOW_SECONDS)
	{
		state.m_flDropWindowStart = flNow;
		state.m_nDropsInWindow = 0;
	}

	++state.m_nDropsInWindow;

	if (state.m_nDropsInWindow < SUSTAINED_DROP_THRESHOLD || flNow < state.m_flNextWarningTime)
		return;

	Warning(eDLL_T::SERVER, "R1Delta: ignored excessive usercmd processing for player %p "
		"(required %.6f sec, remaining %.6f sec)\n",
		pPlayer, flRequired, state.m_Budget.Remaining());

	state.m_nDropsInWindow = 0;
	state.m_flDropWindowStart = flNow;
	state.m_flNextWarningTime = flNow + flWarningInterval;
}

//-----------------------------------------------------------------------------
// Purpose: the frame time the game's movement code will use for a command
//          (CPlayerMove::RunCommand: pause, frame time clamp, paused noclip)
//-----------------------------------------------------------------------------
static float UserCmd_GetMovementFrameTime(const CBaseEntity* const pPlayer, const void* const pUserCmd)
{
	const bool bPaused = PlayerField<bool>(pPlayer, PLAYER_PAUSED_OFFSET);
	float flFrameTime = bPaused ? 0.0f : g_ServerGlobalVariables->interval_per_tick;

	const float flCommandFrameTime = *reinterpret_cast<const float*>(static_cast<const uint8*>(pUserCmd) + USERCMD_FRAMETIME_OFFSET);

	if (flCommandFrameTime != 0.0f)
		flFrameTime = flCommandFrameTime;

	if (g_pClampPlayerFrameTime->GetInt() != 0)
	{
		const float flBaseTime = *g_pClampFrameTimeBase;
		const float flSlack = std::clamp((flBaseTime - PlayerField<float>(pPlayer, PLAYER_FRAMETIME_REFERENCE_OFFSET)) * CLAMP_SLACK_SCALE,
			CLAMP_SLACK_MIN, CLAMP_SLACK_MAX);
		const float flLimit = *g_pClampFrameTimeOffset + flBaseTime + flSlack;

		if (!(flLimit >= PlayerField<float>(pPlayer, PLAYER_ACCUMULATED_FRAMETIME_OFFSET)))
			flFrameTime = 0.0f;
	}

	const ConVar* const pSvCheats = *g_ppSvCheats;

	return ApplyPausedNoclipFrameTime(
		bPaused,
		pPlayer->GetMoveType(),
		pSvCheats && pSvCheats->GetInt() != 0,
		g_pSvNoclipDuringPause->GetInt() != 0,
		g_ServerGlobalVariables->interval_per_tick,
		flFrameTime);
}


//-----------------------------------------------------------------------------
// Purpose: grants one tick of command time per server tick
//-----------------------------------------------------------------------------
void UserCmd_GrantForPlayerTick(CBasePlayer* thisptr)
{
	if (thisptr && g_ServerGlobalVariables)
	{
		UserCmdProcessingState_t& state = UserCmd_FindState(thisptr);
		const float flIntervalPerTick = g_ServerGlobalVariables->interval_per_tick;

		state.m_nLastTouchedFrame = g_ServerGlobalVariables->framecount;

		if (std::isfinite(flIntervalPerTick))
			state.m_Budget.GrantForTick(g_ServerGlobalVariables->tickcount, UserCmd_GetMaxProcessTicks(), flIntervalPerTick);
	}
}

//-----------------------------------------------------------------------------
// Purpose: runs a command only when the player's budget covers its time
//-----------------------------------------------------------------------------
bool UserCmd_ShouldRunCommand(CBaseEntity* pPlayer, void* pUserCmd)
{
	if (!pPlayer || !pUserCmd || !g_ServerGlobalVariables ||
		(pPlayer->GetFlags() & FL_FAKECLIENT))
	{
		return true;
	}

	// Budget the command's declared time before the game's movement-only
	// pause and clamp, which can zero the frame time while still running the
	// command's think and advancing the player's command clock.
	const float flRequired = ResolveUserCmdProcessingTime(
		*reinterpret_cast<const float*>(static_cast<const uint8*>(pUserCmd) + USERCMD_FRAMETIME_OFFSET),
		g_ServerGlobalVariables->interval_per_tick);

	UserCmdProcessingState_t& state = UserCmd_FindState(pPlayer);
	state.m_nLastTouchedFrame = g_ServerGlobalVariables->framecount;

	const float flMovementFrameTime = UserCmd_GetMovementFrameTime(pPlayer, pUserCmd);

	if (!std::isfinite(flRequired) || flRequired < 0.0f ||
		!state.m_Budget.Consume(UserCmd_GetMaxProcessTicks(), flRequired) ||
		!ShouldProcessUserCmdLifecycle(flRequired, flMovementFrameTime))
	{
		UserCmd_RecordDrop(state, pPlayer, flRequired);
		return false;
	}

	return true;
}

ON_DLL_LOAD("server_local.dll", VServerUserCmd, [](CModule&)
{
	g_ppUserCmdEngineServer = g_ServerDll.Offset(0xC31018).RCast<IVEngineServer**>();
	g_ppSvCheats = g_ServerDll.Offset(0xC30900).RCast<ConVar**>();
	g_pSvNoclipDuringPause = g_ServerDll.Offset(0xB5A0C0).RCast<ConVar*>();
	g_pClampPlayerFrameTime = g_ServerDll.Offset(0xB5A940).RCast<ConVar*>();
	g_pClampFrameTimeBase = g_ServerDll.Offset(0xC310F8).RCast<float*>();
	g_pClampFrameTimeOffset = g_ServerDll.Offset(0xC31100).RCast<float*>();
	LogVarAdr("g_ppUserCmdEngineServer", g_ppUserCmdEngineServer);
	LogVarAdr("g_ppSvCheats", g_ppSvCheats);
	LogVarAdr("g_pSvNoclipDuringPause", g_pSvNoclipDuringPause);
	LogVarAdr("g_pClampPlayerFrameTime", g_pClampPlayerFrameTime);
	LogVarAdr("g_pClampFrameTimeBase", g_pClampFrameTimeBase);
	LogVarAdr("g_pClampFrameTimeOffset", g_pClampFrameTimeOffset);
});

