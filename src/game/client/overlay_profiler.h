//===========================================================================//
//
// Purpose: Frame time per engine frame stage for the profiler pie of the
//          debug overlay (delta_watermark 2).
//
//===========================================================================//
#ifndef OVERLAY_PROFILER_H
#define OVERLAY_PROFILER_H

#include <vector>

// One pie category.
struct OverlayProfilerEntry_t
{
	const char* m_pszName;
	double m_flPendingMs; // Measured since the last OverlayProfiler_BeginFrame.
	double m_flLastMs;
	double m_flAverageMs;
	double m_flDisplayMs;
	double m_flRenderMs;  // Smoothed value the pie draws.
	int m_nColorR;
	int m_nColorG;
	int m_nColorB;
	int m_nDisplayOrder;
};

// Measuring runs only while enabled (delta_watermark 2).
void OverlayProfiler_SetEnabled(const bool bEnabled);
bool OverlayProfiler_IsEnabled();

// Closes the frame that was painted: moves the pending samples into the
// averages. 'flFrameMs' is the time since the previous painted frame.
void OverlayProfiler_BeginFrame(const double flFrameMs);

// Advances the smoothed values of the pie and returns the categories.
std::vector<OverlayProfilerEntry_t>& OverlayProfiler_UpdateDisplaySamples();

// Exponential average of the painted frame time.
double OverlayProfiler_GetAverageFrameMs();

#endif // OVERLAY_PROFILER_H
