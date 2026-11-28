//===========================================================================//
//
// Purpose: Pixel-font debug overlay of the watermark (delta_watermark 2):
//          header, FPS panel lines, memory, position, lagometer and the
//          profiler pie.
//
//===========================================================================//
#ifndef OVERLAY_DEBUG_H
#define OVERLAY_DEBUG_H

#include "vgui/ISurface.h"
#include <string>

// Draws the overlay. 'svFpsText' is the captured FPS panel text (lines
// separated by '\n'), empty when nothing was captured. 'bHeavyDebug' adds the
// lagometer and the profiler pie. 'bSampleFrame' controls whether the per-frame
// timing sample is recorded (false on secondary panel passes in the same frame).
void DebugOverlay_Paint(vgui::ISurface* const pSurface, const std::string& svFpsText,
	const bool bWantsFps, const bool bWantsPos, const bool bHeavyDebug, const bool bSampleFrame = true);

#endif // OVERLAY_DEBUG_H
