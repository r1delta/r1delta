//=============================================================================//
//
// Purpose: The 8x8 pixel font of the debug overlay.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/overlay_font_atlas.h"
#include "game/client/overlay_pixelfont.h"

constexpr int PIXELFONT_ATLAS_COLUMNS = OVERLAY_FONT_ATLAS_WIDE / PIXELFONT_GLYPH_TALL;
constexpr int PIXELFONT_GLYPH_COUNT = 256;
constexpr int PIXELFONT_FIRST_PRINTABLE = 32;
constexpr int PIXELFONT_SPACE_WIDE = 4; // Advance of ' ' (an empty glyph).
constexpr int PIXELFONT_GLYPH_GAP = 2;  // Advance past the last lit column.

// Minimum virtual GUI size of PixelFont_GuiScale.
constexpr int PIXELFONT_MIN_GUI_WIDE = 320;
constexpr int PIXELFONT_MIN_GUI_TALL = 240;

constexpr int PIXELFONT_MAX_TEXT = 512;

// Atlas state: 0 not created yet, 1 ready, -1 creation failed (not retried).
static int s_nAtlasState = 0;
static vgui::HTextureID s_nAtlasTexture = -1;
static int s_GlyphAdvance[PIXELFONT_GLYPH_COUNT];
static vgui::HTextureID s_nWhiteTexture = -1;

int PixelFont_GuiScale(const int nScreenWide, const int nScreenTall)
{
	int nScale = 1;

	while (nScreenWide / (nScale + 1) >= PIXELFONT_MIN_GUI_WIDE && nScreenTall / (nScale + 1) >= PIXELFONT_MIN_GUI_TALL)
		++nScale;

	return nScale;
}

static bool PixelFont_IsAtlasPixelSet(const int x, const int y)
{
	return (g_OverlayFontAtlasMask[y * OVERLAY_FONT_ATLAS_ROW_BYTES + x / 8] >> (x % 8)) & 1;
}

//-----------------------------------------------------------------------------
// Purpose: advance of each glyph: its last lit column plus a gap
//-----------------------------------------------------------------------------
static void PixelFont_BuildGlyphAdvances()
{
	for (int i = 0; i < PIXELFONT_GLYPH_COUNT; i++)
	{
		const int nCellX = (i % PIXELFONT_ATLAS_COLUMNS) * PIXELFONT_GLYPH_TALL;
		const int nCellY = (i / PIXELFONT_ATLAS_COLUMNS) * PIXELFONT_GLYPH_TALL;
		int nLastColumn = PIXELFONT_GLYPH_TALL - 1;

		for (; nLastColumn >= 0; --nLastColumn)
		{
			bool bLit = false;

			for (int y = 0; y < PIXELFONT_GLYPH_TALL && !bLit; y++)
				bLit = PixelFont_IsAtlasPixelSet(nCellX + nLastColumn, nCellY + y);

			if (bLit)
				break;
		}

		s_GlyphAdvance[i] = (i == ' ') ? PIXELFONT_SPACE_WIDE : nLastColumn + PIXELFONT_GLYPH_GAP;
	}
}

//-----------------------------------------------------------------------------
// Purpose: uploads the atlas as a procedural texture the first time
//-----------------------------------------------------------------------------
static bool PixelFont_EnsureAtlas(vgui::ISurface* const pSurface)
{
	if (s_nAtlasState != 0)
		return s_nAtlasState > 0;

	std::vector<unsigned char> rgba(static_cast<size_t>(OVERLAY_FONT_ATLAS_WIDE) * OVERLAY_FONT_ATLAS_TALL * 4);

	for (int y = 0; y < OVERLAY_FONT_ATLAS_TALL; y++)
	{
		for (int x = 0; x < OVERLAY_FONT_ATLAS_WIDE; x++)
		{
			const unsigned char nValue = PixelFont_IsAtlasPixelSet(x, y) ? 0xFF : 0x00;
			unsigned char* const pPixel = &rgba[(static_cast<size_t>(y) * OVERLAY_FONT_ATLAS_WIDE + x) * 4];
			pPixel[0] = pPixel[1] = pPixel[2] = pPixel[3] = nValue;
		}
	}

	PixelFont_BuildGlyphAdvances();

	s_nAtlasTexture = pSurface->CreateNewTextureID(true);
	pSurface->DrawSetTextureRGBA(s_nAtlasTexture, rgba.data(), OVERLAY_FONT_ATLAS_WIDE, OVERLAY_FONT_ATLAS_TALL);

	if (!pSurface->IsTextureIDValid(s_nAtlasTexture))
	{
		Warning(eDLL_T::CLIENT, "Debug overlay: the VGUI surface rejected the pixel font texture\n");
		s_nAtlasState = -1;
		return false;
	}

	s_nAtlasState = 1;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: converts UTF-8 text to the atlas indices (Latin-1, '?' otherwise)
//-----------------------------------------------------------------------------
static int PixelFont_ToGlyphs(const char* const pszText, wchar_t (&wszOut)[PIXELFONT_MAX_TEXT])
{
	const int nLen = MultiByteToWideChar(CP_UTF8, 0, pszText, -1, wszOut, PIXELFONT_MAX_TEXT);

	if (nLen <= 0)
	{
		wszOut[0] = L'\0';
		return 0;
	}

	wszOut[PIXELFONT_MAX_TEXT - 1] = L'\0';
	return nLen - 1;
}

static int PixelFont_GlyphIndex(const wchar_t wch)
{
	return wch < PIXELFONT_GLYPH_COUNT ? static_cast<int>(wch) : '?';
}

static void PixelFont_DrawTextRaw(vgui::ISurface* const pSurface, const int x, const int y, const int nScale,
	const int r, const int g, const int b, const int a, const wchar_t* pwszText)
{
	pSurface->DrawSetColor(r, g, b, a);
	pSurface->DrawSetTexture(s_nAtlasTexture);

	int nCursorX = x;
	const int nGlyphSize = PIXELFONT_GLYPH_TALL * nScale;

	for (; *pwszText; pwszText++)
	{
		const int nIndex = PixelFont_GlyphIndex(*pwszText);

		if (nIndex < PIXELFONT_FIRST_PRINTABLE)
			continue;

		const int nCellX = (nIndex % PIXELFONT_ATLAS_COLUMNS) * PIXELFONT_GLYPH_TALL;
		const int nCellY = (nIndex / PIXELFONT_ATLAS_COLUMNS) * PIXELFONT_GLYPH_TALL;
		const float s0 = static_cast<float>(nCellX) / OVERLAY_FONT_ATLAS_WIDE;
		const float t0 = static_cast<float>(nCellY) / OVERLAY_FONT_ATLAS_TALL;
		const float s1 = static_cast<float>(nCellX + PIXELFONT_GLYPH_TALL) / OVERLAY_FONT_ATLAS_WIDE;
		const float t1 = static_cast<float>(nCellY + PIXELFONT_GLYPH_TALL) / OVERLAY_FONT_ATLAS_TALL;

		pSurface->DrawTexturedSubRect(nCursorX, y, nCursorX + nGlyphSize, y + nGlyphSize, s0, t0, s1, t1);
		nCursorX += s_GlyphAdvance[nIndex] * nScale;
	}
}

static int PixelFont_MeasureGlyphs(const int nScale, const wchar_t* pwszText)
{
	int nWide = 0;

	for (; *pwszText; pwszText++)
	{
		const int nIndex = PixelFont_GlyphIndex(*pwszText);

		if (nIndex >= PIXELFONT_FIRST_PRINTABLE)
			nWide += s_GlyphAdvance[nIndex] * nScale;
	}

	return nWide;
}

bool PixelFont_DrawText(vgui::ISurface* const pSurface, const int x, const int y, const int nScale,
	const int r, const int g, const int b, const int a, const char* const pszText)
{
	if (!PixelFont_EnsureAtlas(pSurface))
		return false;

	wchar_t wszText[PIXELFONT_MAX_TEXT];
	PixelFont_ToGlyphs(pszText, wszText);

	const int nShadowOffset = std::max(1, nScale);
	PixelFont_DrawTextRaw(pSurface, x + nShadowOffset, y + nShadowOffset, nScale, r / 4, g / 4, b / 4, a, wszText);
	PixelFont_DrawTextRaw(pSurface, x, y, nScale, r, g, b, a, wszText);

	return true;
}

void PixelFont_DrawTextRight(vgui::ISurface* const pSurface, const int nRightX, const int y, const int nScale,
	const int r, const int g, const int b, const int a, const char* const pszText)
{
	PixelFont_DrawText(pSurface, nRightX - PixelFont_MeasureText(pSurface, nScale, pszText), y, nScale, r, g, b, a, pszText);
}

int PixelFont_MeasureText(vgui::ISurface* const pSurface, const int nScale, const char* const pszText)
{
	if (!PixelFont_EnsureAtlas(pSurface))
		return 0;

	wchar_t wszText[PIXELFONT_MAX_TEXT];
	PixelFont_ToGlyphs(pszText, wszText);

	return PixelFont_MeasureGlyphs(nScale, wszText);
}

//-----------------------------------------------------------------------------
// Purpose: solid triangle through a 1x1 white texture
//-----------------------------------------------------------------------------
void PixelFont_DrawFilledTriangle(vgui::ISurface* const pSurface, const int x0, const int y0,
	const int x1, const int y1, const int x2, const int y2)
{
	if (s_nWhiteTexture < 0 || !pSurface->IsTextureIDValid(s_nWhiteTexture))
	{
		static const unsigned char s_WhitePixel[4] = { 0xFF, 0xFF, 0xFF, 0xFF };

		s_nWhiteTexture = pSurface->CreateNewTextureID(true);
		pSurface->DrawSetTextureRGBA(s_nWhiteTexture, s_WhitePixel, 1, 1);

		if (!pSurface->IsTextureIDValid(s_nWhiteTexture))
			return;
	}

	pSurface->DrawSetTexture(s_nWhiteTexture);

	vgui::Vertex_t vertices[3] =
	{
		{ Vector2D(static_cast<float>(x0), static_cast<float>(y0)), Vector2D(0.0f, 0.0f) },
		{ Vector2D(static_cast<float>(x1), static_cast<float>(y1)), Vector2D(0.0f, 0.0f) },
		{ Vector2D(static_cast<float>(x2), static_cast<float>(y2)), Vector2D(0.0f, 0.0f) },
	};

	pSurface->DrawTexturedPolygon(3, vertices);
}
