//=============================================================================//
//
// Purpose: High-water marks of the fixed buffers that fill with the player
//          and entity count: storage, the 'delta_limit_stats' command and the
//          per-frame log of new maxima (docs/PLAYERS64.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include <atomic>
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "core/limitstats.h"

// New maxima are logged at most this often.
constexpr double LIMITSTATS_LOG_INTERVAL = 1.0;

struct LimitStatInfo_t
{
	const char* m_pszName;
	const char* m_pszUnit;
	const char* m_pszDetail; // Label of the detail value, null when it means nothing.
};

static const LimitStatInfo_t s_LimitStatInfo[] =
{
	{ "snapshot full update, real client", "bytes", "slot" },
	{ "snapshot delta, real client", "bytes", "slot" },
	{ "snapshot full update, bot", "bytes", "slot" },
	{ "snapshot delta, bot", "bytes", "slot" },
	{ "client entity delta ring", "bytes", nullptr },
	{ "client bone matrix stack per DrawModels", "bytes", "models" },
	{ "render ring in flight", "bytes", "frames behind" },
	{ "render thread frames behind", "frames", nullptr },
};

static_assert(sizeof(s_LimitStatInfo) / sizeof(s_LimitStatInfo[0]) == static_cast<size_t>(LimitStat_t::COUNT));

struct LimitStatState_t
{
	std::atomic<int64> m_nMax{ 0 };
	std::atomic<int64> m_nCapacity{ 0 };
	std::atomic<int64> m_nSamples{ 0 };
	std::atomic<int> m_nDetailAtMax{ 0 };
	int64 m_nLoggedMax = 0; // Main thread only.
};

static LimitStatState_t s_LimitStats[static_cast<size_t>(LimitStat_t::COUNT)];
static double s_flNextLogTime = 0.0;

//-----------------------------------------------------------------------------
// Purpose: '-limitstats' enables the hooks and the log
//-----------------------------------------------------------------------------
bool LimitStats_Enabled()
{
	static const bool s_bEnabled = CommandLine_HasRawParm(GetCommandLineA(), LIMITSTATS_PARM);
	return s_bEnabled;
}

//-----------------------------------------------------------------------------
// Purpose: records one sample
//-----------------------------------------------------------------------------
void LimitStats_Record(const LimitStat_t stat, const int64 nValue, const int64 nCapacity, const int nDetail)
{
	LimitStatState_t& state = s_LimitStats[static_cast<size_t>(stat)];
	state.m_nSamples.fetch_add(1, std::memory_order_relaxed);

	int64 nMax = state.m_nMax.load(std::memory_order_relaxed);

	while (nValue > nMax)
	{
		if (state.m_nMax.compare_exchange_weak(nMax, nValue, std::memory_order_relaxed))
		{
			state.m_nCapacity.store(nCapacity, std::memory_order_relaxed);
			state.m_nDetailAtMax.store(nDetail, std::memory_order_relaxed);
			break;
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: prints one statistic
//-----------------------------------------------------------------------------
static void LimitStats_Print(const char* const pszPrefix, const LimitStat_t stat)
{
	const LimitStatInfo_t& info = s_LimitStatInfo[static_cast<size_t>(stat)];
	const LimitStatState_t& state = s_LimitStats[static_cast<size_t>(stat)];

	const int64 nMax = state.m_nMax.load(std::memory_order_relaxed);
	const int64 nCapacity = state.m_nCapacity.load(std::memory_order_relaxed);
	const double flPercent = nCapacity > 0 ? 100.0 * static_cast<double>(nMax) / static_cast<double>(nCapacity) : 0.0;

	char szDetail[64] = "";
	if (info.m_pszDetail)
		snprintf(szDetail, sizeof(szDetail), ", %s %d", info.m_pszDetail, state.m_nDetailAtMax.load(std::memory_order_relaxed));

	Msg(eDLL_T::ENGINE, "%s%s: max %lld of %lld %s (%.1f%%)%s, %lld samples\n", pszPrefix, info.m_pszName,
		static_cast<long long>(nMax), static_cast<long long>(nCapacity), info.m_pszUnit, flPercent, szDetail,
		static_cast<long long>(state.m_nSamples.load(std::memory_order_relaxed)));
}

//-----------------------------------------------------------------------------
// Purpose: logs the maxima that grew since the last log
//-----------------------------------------------------------------------------
static void LimitStats_Frame(const double flRealTime)
{
	if (flRealTime < s_flNextLogTime)
		return;

	s_flNextLogTime = flRealTime + LIMITSTATS_LOG_INTERVAL;

	for (int i = 0; i < static_cast<int>(LimitStat_t::COUNT); ++i)
	{
		LimitStatState_t& state = s_LimitStats[i];
		const int64 nMax = state.m_nMax.load(std::memory_order_relaxed);

		if (nMax <= state.m_nLoggedMax)
			continue;

		state.m_nLoggedMax = nMax;
		LimitStats_Print("limitstats: new maximum: ", static_cast<LimitStat_t>(i));
	}
}

void LimitStats_Start()
{
	static bool s_bStarted = false;

	if (s_bStarted)
		return;

	s_bStarted = true;
	Host_AddFrameCallback(&LimitStats_Frame);
	Msg(eDLL_T::ENGINE, "limitstats: recording buffer high-water marks ('delta_limit_stats' prints them)\n");
}

//-----------------------------------------------------------------------------
// Purpose: delta_limit_stats [reset]
//-----------------------------------------------------------------------------
static void LimitStats_f(const CCommand& args)
{
	if (!LimitStats_Enabled())
	{
		Msg(eDLL_T::ENGINE, "delta_limit_stats: start the game with %s to record buffer high-water marks.\n", LIMITSTATS_PARM);
		return;
	}

	if (args.ArgC() >= 2 && _stricmp(args.Arg(1), "reset") == 0)
	{
		for (LimitStatState_t& state : s_LimitStats)
		{
			state.m_nMax.store(0, std::memory_order_relaxed);
			state.m_nSamples.store(0, std::memory_order_relaxed);
			state.m_nDetailAtMax.store(0, std::memory_order_relaxed);
			state.m_nLoggedMax = 0;
		}

		Msg(eDLL_T::ENGINE, "delta_limit_stats: cleared.\n");
		return;
	}

	for (int i = 0; i < static_cast<int>(LimitStat_t::COUNT); ++i)
		LimitStats_Print("", static_cast<LimitStat_t>(i));
}

static ConCommand delta_limit_stats("delta_limit_stats", LimitStats_f,
	"Print the high-water marks of the snapshot buffer, the client delta ring, the bone matrix stack and the render ring "
	"(needs -limitstats). 'delta_limit_stats reset' clears them.", FCVAR_NONE);
