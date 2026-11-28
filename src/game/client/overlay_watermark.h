//===========================================================================//
//
// Purpose: R1Delta version watermark (delta_watermark), the capture of the
//          FPS panel text into it, and the debug overlay toggle
//          (delta_toggle_debug).
//
//===========================================================================//
#ifndef OVERLAY_WATERMARK_H
#define OVERLAY_WATERMARK_H
#include <string>

// Begins the FPS panel's frame and returns the watermark's capture destination
// only when it is replacing the native FPS text.
std::string* Watermark_BeginFpsTextFrame();


#endif // OVERLAY_WATERMARK_H
