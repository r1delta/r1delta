//===========================================================================//
//
// Purpose: Render-thread side of the GPU HUD warp. The main thread queues a
//          begin and an end marker around the warped HUD panels through the
//          render context's BeginPIXEvent; when the render thread executes
//          them, the HUD is redirected to the warp target and composited.
//
//===========================================================================//
#ifndef HUDWARP_RENDER_H
#define HUDWARP_RENDER_H

#include "tier0/platform.h"

#include "materialsystem/hudwarp_process.h"
#include "materialsystem/cmaterialsystem.h"

// True while the current device has a working warp process. Main thread.
bool HudwarpRender_IsAvailable();

// True while the HUD draws being executed go to the warp target: between
// the execution of the begin and the end marker. Valid on the thread that
// executes the queued draws.
bool HudwarpRender_IsRedirecting();

// Queue the begin and the end marker into the current render context. Main
// thread, around the warped HUD panels.
void HudwarpRender_QueueBegin();
void HudwarpRender_QueueEnd();

// Warp parameters the next composite uses. Main thread.
void HudwarpRender_SetSettings(const HudwarpSettings_t& settings);

#endif // HUDWARP_RENDER_H
