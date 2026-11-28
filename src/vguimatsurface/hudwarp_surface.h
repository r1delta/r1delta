//===========================================================================//
//
// Purpose: Main-thread side of the HUD warp in the VGUI surface:
//          hudwarp_disable (scaling only) for the CPU warp, and the GPU warp
//          (vertices scaled into the bordered warp target, markers queued
//          around the warped panels).
//
//===========================================================================//
#ifndef HUDWARP_SURFACE_H
#define HUDWARP_SURFACE_H

#include "tier0/platform.h"

#include "materialsystem/hudwarp_process.h"
#include "vguimatsurface/MatSystemSurface.h"

class ConVar;

// Engine settings block of ApplyHudwarpSettings (main-thread copy): chop
// size, 1 / chop size, screen size, tan(xWarp), tan(yWarp), then the
// effective warp parameters (hudwarp_override already applied).
struct HudwarpEngineSettings_t
{
	float m_flChopSize;
	float m_flInvChopSize;
	float m_flScreenWidth;
	float m_flScreenHeight;
	float m_flTanXWarp;
	float m_flTanYWarp;
	HudwarpSettings_t m_Settings;
};
static_assert(sizeof(HudwarpEngineSettings_t) == 0x2C);
static_assert(offsetof(HudwarpEngineSettings_t, m_Settings) == 0x18);


/* ==== CMATSYSTEMSURFACE =============================================================================================================================================== */
// ISurface slots 46-48: the client's vgui::Panel::PaintTraverse calls them
// for panels with the warp flag: Push, ApplyHudwarpSettings(settings,
// screen size), paint, Pop.
inline void(*CMatSystemSurface__ApplyHudwarpSettings)(CMatSystemSurface* thisptr, const HudwarpSettings_t* pSettings, int nScreenWidth, int nScreenHeight);
inline void(*CMatSystemSurface__PushHudwarp)(CMatSystemSurface* thisptr);
inline void(*CMatSystemSurface__PopHudwarp)(CMatSystemSurface* thisptr);

// The surface's hudwarp_chopsize convar (pixels per primitive before it is
// chopped for warping) and the main-thread settings block.
inline ConVar* g_pHudwarpChopSize;
inline const HudwarpEngineSettings_t* g_pHudwarpEngineSettings;


#endif // HUDWARP_SURFACE_H
