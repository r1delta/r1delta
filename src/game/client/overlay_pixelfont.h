//===========================================================================//
//
// Purpose: The 8x8 pixel font of the debug overlay, drawn as textured quads
//          from an atlas texture of the VGUI surface.
//
//===========================================================================//
#ifndef OVERLAY_PIXELFONT_H
#define OVERLAY_PIXELFONT_H

#include "vgui/ISurface.h"

// Height of a glyph cell in atlas pixels, and the line pitch of the overlay.
constexpr int PIXELFONT_GLYPH_TALL = 8;
constexpr int PIXELFONT_LINE_PITCH = 10;

// Integer scale of the font for a screen size (Minecraft's GUI scale: the
// largest scale that leaves at least 320x240 virtual pixels).
int PixelFont_GuiScale(const int nScreenWide, const int nScreenTall);

// Draws UTF-8 text with a shadow at (x, y) at 'nScale'; returns false when
// the atlas texture could not be created.
bool PixelFont_DrawText(vgui::ISurface* const pSurface, const int x, const int y, const int nScale,
	const int r, const int g, const int b, const int a, const char* const pszText);

// Same, right-aligned at 'nRightX'.
void PixelFont_DrawTextRight(vgui::ISurface* const pSurface, const int nRightX, const int y, const int nScale,
	const int r, const int g, const int b, const int a, const char* const pszText);

// Width of UTF-8 text in screen pixels at 'nScale'.
int PixelFont_MeasureText(vgui::ISurface* const pSurface, const int nScale, const char* const pszText);

// Solid triangle in the current draw colour (the pie slices).
void PixelFont_DrawFilledTriangle(vgui::ISurface* const pSurface, const int x0, const int y0,
	const int x1, const int y1, const int x2, const int y2);

#endif // OVERLAY_PIXELFONT_H
