//=============================================================================//
//
// Purpose: Frame time per engine frame stage for the debug overlay's pie.
//
// The original timed 22 engine functions with detours. The TFO engine keeps
// its own per-stage totals (CFrameTimer g_HostTimes), so the pie samples them
// once per host frame instead; the categories are the engine's stages.
//
//=============================================================================//
#include "core/stdafx.h"
#include "common/timeconstants.h"
#include "core/init.h"
#include "engine/host.h"
#include "game/client/overlay_profiler.h"

// The engine frame stages shown in the pie, with the original's names.
struct OverlayProfilerStage_t
{
	EHostFrameSegment m_eSegment;
	const char* m_pszName;
};

static const OverlayProfilerStage_t s_ProfilerStages[] =
{
	{ EHostFrameSegment::INPUT,       "input" },
	{ EHostFrameSegment::CLIENT,      "client" },
	{ EHostFrameSegment::SERVER,      "server" },
	{ EHostFrameSegment::RENDER,      "render" },
	{ EHostFrameSegment::CLIENT_DLL,  "clientDll" },
	{ EHostFrameSegment::CMD_EXECUTE, "cmdExecute" },
};

constexpr int PROFILER_STAGE_COUNT = static_cast<int>(sizeof(s_ProfilerStages) / sizeof(s_ProfilerStages[0]));

// Smoothing as in the original: averages weigh the newest frame by 10 %,
// the displayed value follows the average every 100 ms by 25 % and the drawn
// value approaches it at 18 per second.
constexpr double PROFILER_AVERAGE_WEIGHT = 0.10;
constexpr double PROFILER_DISPLAY_INTERVAL = 0.10;
constexpr double PROFILER_DISPLAY_WEIGHT = 0.25;
constexpr double PROFILER_RENDER_RATE = 18.0;


static std::atomic<bool> s_bProfilerEnabled{ false };
static std::vector<OverlayProfilerEntry_t> s_ProfilerEntries;
static double s_flLastStageSeconds[PROFILER_STAGE_COUNT];
static uint64 s_nProfilerFrameIndex = 0;
static double s_flAverageFrameMs = 0.0;

//-----------------------------------------------------------------------------
// Purpose: colour of a category from the hash of its name (as the original)
//-----------------------------------------------------------------------------
static void OverlayProfiler_PickColor(const char* pszName, int& r, int& g, int& b)
{
	uint32 nHash = 0;

	for (const char* p = pszName; *p; p++)
		nHash = nHash * 31u + static_cast<unsigned char>(*p);

	const int nColor = static_cast<int>((nHash & 0xAAAAAAu) + 0x444444u);
	r = (nColor >> 16) & 0xFF;
	g = (nColor >> 8) & 0xFF;
	b = nColor & 0xFF;
}

static void OverlayProfiler_InitEntries()
{
	if (!s_ProfilerEntries.empty())
		return;

	s_ProfilerEntries.reserve(PROFILER_STAGE_COUNT);

	for (int i = 0; i < PROFILER_STAGE_COUNT; i++)
	{
		OverlayProfilerEntry_t entry{};
		entry.m_pszName = s_ProfilerStages[i].m_pszName;
		entry.m_nDisplayOrder = i;
		OverlayProfiler_PickColor(entry.m_pszName, entry.m_nColorR, entry.m_nColorG, entry.m_nColorB);

		s_ProfilerEntries.push_back(entry);
	}
}

void OverlayProfiler_SetEnabled(const bool bEnabled)
{
	s_bProfilerEnabled.store(bEnabled, std::memory_order_relaxed);
}

bool OverlayProfiler_IsEnabled()
{
	return s_bProfilerEnabled.load(std::memory_order_relaxed);
}

double OverlayProfiler_GetAverageFrameMs()
{
	return s_flAverageFrameMs;
}

//-----------------------------------------------------------------------------
// Purpose: samples the engine's stage totals once per host frame; the
//          difference to the previous sample is the time of the last frame
//-----------------------------------------------------------------------------
static void OverlayProfiler_HostFrame(double /*flRealTime*/)
{
	const bool bEnabled = OverlayProfiler_IsEnabled();

	if (bEnabled)
		OverlayProfiler_InitEntries();

	for (int i = 0; i < PROFILER_STAGE_COUNT; i++)
	{
		const double flSeconds = g_pHostFrameSegmentSeconds[static_cast<int>(s_ProfilerStages[i].m_eSegment)];

		if (bEnabled)
		{
			const double flDelta = flSeconds - s_flLastStageSeconds[i];
			s_ProfilerEntries[i].m_flPendingMs += std::max(0.0, flDelta) * MS_PER_SECOND;
		}

		s_flLastStageSeconds[i] = flSeconds;
	}
}

//-----------------------------------------------------------------------------
// Purpose: closes the painted frame
//-----------------------------------------------------------------------------
void OverlayProfiler_BeginFrame(const double flFrameMs)
{
	OverlayProfiler_InitEntries();
	++s_nProfilerFrameIndex;

	double flProfiledMs = 0.0;

	for (const OverlayProfilerEntry_t& entry : s_ProfilerEntries)
		flProfiledMs += std::max(0.0, entry.m_flPendingMs);

	const double flLastFrameMs = std::max(flFrameMs > 0.001 ? flFrameMs : flProfiledMs, flProfiledMs);
	const bool bFirst = s_nProfilerFrameIndex <= 1;

	s_flAverageFrameMs = bFirst ? flLastFrameMs
		: s_flAverageFrameMs * (1.0 - PROFILER_AVERAGE_WEIGHT) + flLastFrameMs * PROFILER_AVERAGE_WEIGHT;

	for (OverlayProfilerEntry_t& entry : s_ProfilerEntries)
	{
		entry.m_flLastMs = entry.m_flPendingMs;
		entry.m_flAverageMs = bFirst ? entry.m_flPendingMs
			: entry.m_flAverageMs * (1.0 - PROFILER_AVERAGE_WEIGHT) + entry.m_flPendingMs * PROFILER_AVERAGE_WEIGHT;
		entry.m_flPendingMs = 0.0;
	}
}

//-----------------------------------------------------------------------------
// Purpose: advances the smoothed values the pie draws
//-----------------------------------------------------------------------------
std::vector<OverlayProfilerEntry_t>& OverlayProfiler_UpdateDisplaySamples()
{
	static double s_flLastUpdateTime = 0.0;
	static double s_flLastRenderTime = 0.0;
	static bool s_bInitialized = false;

	OverlayProfiler_InitEntries();

	const double flNow = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	const double flRenderDelta = s_flLastRenderTime > 0.0 ? std::max(0.0, flNow - s_flLastRenderTime) : 0.0;
	s_flLastRenderTime = flNow;

	if (!s_bInitialized || flNow - s_flLastUpdateTime >= PROFILER_DISPLAY_INTERVAL)
	{
		s_flLastUpdateTime = flNow;

		for (OverlayProfilerEntry_t& entry : s_ProfilerEntries)
		{
			entry.m_flDisplayMs = s_bInitialized
				? entry.m_flDisplayMs * (1.0 - PROFILER_DISPLAY_WEIGHT) + entry.m_flAverageMs * PROFILER_DISPLAY_WEIGHT
				: entry.m_flAverageMs;
		}

		s_bInitialized = true;
	}

	const double flAlpha = std::min(1.0, flRenderDelta * PROFILER_RENDER_RATE);

	for (OverlayProfilerEntry_t& entry : s_ProfilerEntries)
		entry.m_flRenderMs += (entry.m_flDisplayMs - entry.m_flRenderMs) * flAlpha;

	return s_ProfilerEntries;
}


ON_DLL_LOAD_CLIENT("engine.dll", VOverlayProfilerPatches, [](CModule&)
{
	Host_AddFrameCallback(&OverlayProfiler_HostFrame);
});
