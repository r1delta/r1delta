//===========================================================================//
//
// Purpose: Overlay drawing on the game's VGUI panels: SDK callbacks paint on
//          top of a panel after the panel and its children painted.
//
//===========================================================================//
#ifndef VGUI_PAINT_H
#define VGUI_PAINT_H

#include "vgui/ISurface.h"
#include "vgui/IPanel.h"

// Set on the first client panel paint; never populated on the dedicated server.
inline vgui::ISurface* g_pVGuiSurface = nullptr;
inline vgui::IPanel* g_pVGuiPanel = nullptr;

//-----------------------------------------------------------------------------
// Panels the SDK draws on, found by name the first time they paint.
//-----------------------------------------------------------------------------
enum class EVGuiPaintPanel : int
{
	TOP = 0,  // 'MatSystemTopPanel', the root panel of vguimatsurface (HUD and menus).
	BASE_MOD, // 'CBaseModPanel', the client's game UI root (main menu, dialogs).

	COUNT
};

// Called after the panel painted, on the main thread, with the surface's
// draw state set up for that panel.
typedef void (*VGuiPaintCallback_t)(vgui::ISurface* const pSurface);

// Registers a callback; call before the client paints its first frame (from a
// module's post-load callback). The client only: the dedicated server attaches
// no paint hook.
void VGui_AddPaintCallback(const EVGuiPaintPanel ePanel, const VGuiPaintCallback_t pfnCallback);

#endif // VGUI_PAINT_H
