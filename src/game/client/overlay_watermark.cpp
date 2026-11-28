//=============================================================================//
//
// Purpose: R1Delta version watermark, FPS panel capture and the debug overlay
//          toggle.
//
// delta_watermark 1 draws a small box in the top right corner: "R1Delta
// <display version>" and under it the build version, or with cl_showfps 1
// the FPS panel's text, which the panel then does not draw itself.
// delta_watermark 2 draws the pixel-font debug overlay (overlay_debug.cpp).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/delta_version.h"
#include "engine/cmd.h"
#include "tier1/cvar.h"
#include "game/client/loadingprogress.h"
#include "vgui/vgui_paint.h"
#include "vguimatsurface/MatSystemSurface.h"
#include "game/client/overlay_debug.h"
#include "game/client/overlay_profiler.h"
#include "game/client/overlay_watermark.h"

static void Watermark_ModeChanged(IConVar* pConVar, const char* pszOldValue, float flOldValue, ChangeUserData_t pUserData);

static ConVar delta_watermark("delta_watermark", "1", FCVAR_GAMEDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Show R1Delta watermark with version information", &Watermark_ModeChanged);

constexpr int WATERMARK_MODE_OFF = 0;
constexpr int WATERMARK_MODE_SMALL = 1;
constexpr int WATERMARK_MODE_DEBUG = 2;

// Layout of the small watermark, designed for 1024x768 and scaled.
constexpr int WATERMARK_BASE_WIDE = 1024;
constexpr int WATERMARK_BASE_TALL = 768;
constexpr int WATERMARK_TITLE_FONT_TALL = 14;
constexpr int WATERMARK_TITLE_FONT_WEIGHT = 650;
constexpr int WATERMARK_LINE_FONT_TALL = 12;
constexpr int WATERMARK_LINE_FONT_WEIGHT = 100;
constexpr int WATERMARK_BACKGROUND_ALPHA = 120;

constexpr int WATERMARK_MAX_TEXT = 4096;

// Second line of the watermark while the FPS panel is off.
constexpr const char* WATERMARK_SUBTITLE = "https://r1delta.net/";

// FPS panel text of the current frame, captured while the watermark shows it.
static std::string s_svFpsText;

static vgui::HFont s_hTitleFont = 0;
static vgui::HFont s_hLineFont = 0;
static int s_nWatermarkScreenWide = 0;
static int s_nWatermarkScreenTall = 0;

static void Watermark_ModeChanged(IConVar* /*pConVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	OverlayProfiler_SetEnabled(delta_watermark.GetInt() == WATERMARK_MODE_DEBUG);
}

//-----------------------------------------------------------------------------
// Purpose: integer value of a game convar (cl_showfps, cl_showpos)
//-----------------------------------------------------------------------------
static int Watermark_GetGameConVarInt(ConVar*& pCache, const char* const pszName)
{
	if (!pCache && g_pCVar)
		pCache = g_pCVar->FindVar(pszName);

	return pCache ? pCache->GetInt() : 0;
}

static int Watermark_ShowFps()
{
	static ConVar* s_pShowFps = nullptr;
	return Watermark_GetGameConVarInt(s_pShowFps, "cl_showfps");
}

static int Watermark_ShowPos()
{
	static ConVar* s_pShowPos = nullptr;
	return Watermark_GetGameConVarInt(s_pShowPos, "cl_showpos");
}

//-----------------------------------------------------------------------------
// Purpose: the watermark appears once the engine reported loading progress
//          for the first time (as the original, which waited for the first
//          CGameUI::UpdateProgressBar), so the startup screens stay clean
//-----------------------------------------------------------------------------
static bool Watermark_CanDraw()
{
	return LoadingProgress_HasUpdated() && delta_watermark.GetInt() != WATERMARK_MODE_OFF;
}

//-----------------------------------------------------------------------------
// Purpose: cycles off -> FPS and position in the watermark -> debug overlay
//          with profiler -> off
//-----------------------------------------------------------------------------
static void Watermark_ToggleDebug_f(const CCommand& /*args*/)
{
	const int nShowFps = Watermark_ShowFps();
	const int nShowPos = Watermark_ShowPos();
	const int nWatermark = delta_watermark.GetInt();

	if (nShowFps == 0 && nShowPos == 0 && nWatermark == WATERMARK_MODE_SMALL)
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "cl_showfps 1; cl_showpos 1; delta_watermark 1\n");
	else if (nShowFps == 1 && nShowPos == 1 && nWatermark == WATERMARK_MODE_SMALL)
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "cl_showfps 1; cl_showpos 1; delta_watermark 2\n");
	else
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "cl_showfps 0; cl_showpos 0; delta_watermark 1\n");
}

static ConCommand delta_toggle_debug("delta_toggle_debug", Watermark_ToggleDebug_f, "Cycle R1Delta debug overlay modes.", FCVAR_CLIENTDLL);

//-----------------------------------------------------------------------------
// Purpose: chooses the watermark's text capture for this FPS panel frame
//-----------------------------------------------------------------------------
std::string* Watermark_BeginFpsTextFrame()
{
	s_svFpsText.clear();
	return Watermark_CanDraw() && Watermark_ShowFps() == 1 ? &s_svFpsText : nullptr;
}

static int Watermark_Scale(const int nValue, const float flScale)
{
	return std::max(1, static_cast<int>(std::lround(nValue * flScale)));
}

static void Watermark_ToWide(const char* const pszText, wchar_t (&wszOut)[WATERMARK_MAX_TEXT])
{
	if (MultiByteToWideChar(CP_UTF8, 0, pszText, -1, wszOut, WATERMARK_MAX_TEXT) <= 0)
		wszOut[0] = L'\0';

	wszOut[WATERMARK_MAX_TEXT - 1] = L'\0';
}

//-----------------------------------------------------------------------------
// Purpose: small watermark (delta_watermark 1), top right
//-----------------------------------------------------------------------------
static void Watermark_DrawSmall(vgui::ISurface* const pSurface, const bool bShowFpsText)
{
	int nScreenWide = 0, nScreenTall = 0;
	pSurface->GetScreenSize(nScreenWide, nScreenTall);

	const float flScale = std::min(static_cast<float>(nScreenWide) / WATERMARK_BASE_WIDE,
		static_cast<float>(nScreenTall) / WATERMARK_BASE_TALL);

	// A video mode change drops the surface's fonts; create them again.
	if (nScreenWide != s_nWatermarkScreenWide || nScreenTall != s_nWatermarkScreenTall)
	{
		s_hTitleFont = s_hLineFont = 0;
		s_nWatermarkScreenWide = nScreenWide;
		s_nWatermarkScreenTall = nScreenTall;
	}

	if (!s_hTitleFont)
	{
		s_hTitleFont = pSurface->CreateFont();
		pSurface->SetFontGlyphSet(s_hTitleFont, "Verdana", Watermark_Scale(WATERMARK_TITLE_FONT_TALL, flScale),
			WATERMARK_TITLE_FONT_WEIGHT, 0, 0, vgui::ISurface::FONTFLAG_DROPSHADOW | vgui::ISurface::FONTFLAG_ANTIALIAS);
	}

	if (!s_hLineFont)
	{
		s_hLineFont = pSurface->CreateFont();
		pSurface->SetFontGlyphSet(s_hLineFont, "Verdana", Watermark_Scale(WATERMARK_LINE_FONT_TALL, flScale),
			WATERMARK_LINE_FONT_WEIGHT, 0, 0, vgui::ISurface::FONTFLAG_DROPSHADOW | vgui::ISurface::FONTFLAG_ANTIALIAS);
	}

	static wchar_t s_wszTitle[WATERMARK_MAX_TEXT];
	static wchar_t s_wszLines[WATERMARK_MAX_TEXT];

	Watermark_ToWide("R1Delta " R1D_DISPLAY_VERSION, s_wszTitle);
	// Without FPS text the second line is the project URL (the original showed a fixed
	// "Release candidate 6" before 3.0).
	Watermark_ToWide(bShowFpsText ? s_svFpsText.c_str() : WATERMARK_SUBTITLE, s_wszLines);

	// Split the lines once; empty lines are skipped.
	std::vector<const wchar_t*> lines;
	wchar_t* pwszContext = nullptr;

	for (wchar_t* pwszLine = wcstok_s(s_wszLines, L"\n", &pwszContext); pwszLine; pwszLine = wcstok_s(nullptr, L"\n", &pwszContext))
	{
		if (*pwszLine)
			lines.push_back(pwszLine);
	}

	int nTitleWide = 0, nTitleTall = 0;
	pSurface->GetTextSize(s_hTitleFont, s_wszTitle, nTitleWide, nTitleTall);

	const int nLineSpacing = Watermark_Scale(1, flScale);
	const int nHeadingGap = Watermark_Scale(2, flScale);
	const int nPadding = Watermark_Scale(5, flScale);

	int nMaxLineWide = nTitleWide;
	int nTotalTall = nTitleTall;

	for (size_t i = 0; i < lines.size(); i++)
	{
		int nLineWide = 0, nLineTall = 0;
		pSurface->GetTextSize(s_hLineFont, lines[i], nLineWide, nLineTall);

		nMaxLineWide = std::max(nMaxLineWide, nLineWide);
		nTotalTall += (i == 0 ? nHeadingGap : nLineSpacing) + nLineTall;
	}

	// The solid background covers the right half of the text; a fade to
	// transparent continues it to the left.
	nMaxLineWide /= 2;

	const int nBackgroundX0 = std::max(0, nScreenWide - nMaxLineWide - nPadding * 2);
	const int nBackgroundY1 = nTotalTall + nPadding;

	pSurface->DrawSetColor(0, 0, 0, WATERMARK_BACKGROUND_ALPHA);
	pSurface->DrawFilledRect(nBackgroundX0, 0, nScreenWide, nBackgroundY1);

	const int nFadeWide = std::max(Watermark_Scale(50, flScale), nTitleWide - Watermark_Scale(10, flScale));
	const int nFadeTail = Watermark_Scale(50, flScale);
	const int nFadeStartX = std::max(0, nScreenWide - nMaxLineWide - nPadding * 2 - nFadeWide);
	int nFadeStep = 1;

	for (int i = nFadeWide; i > -nFadeTail; --i)
	{
		const int nAlpha = std::max(0, WATERMARK_BACKGROUND_ALPHA - static_cast<int>(nFadeStep * 2.0f / flScale));
		const int nLineX = nFadeStartX + i;

		if (nLineX < 0 || nLineX >= nBackgroundX0)
			continue;

		pSurface->DrawSetColor(0, 0, 0, nAlpha);
		pSurface->DrawFilledRect(nLineX, 0, nLineX + 1, nBackgroundY1);
		++nFadeStep;
	}

	pSurface->DrawSetTextFont(s_hTitleFont);
	pSurface->DrawSetTextColor(255, 255, 255, 255);
	pSurface->DrawSetTextPos(nScreenWide - nTitleWide - nPadding, nPadding / 2);
	pSurface->DrawPrintText(s_wszTitle, static_cast<int>(wcslen(s_wszTitle)));

	pSurface->DrawSetTextFont(s_hLineFont);
	pSurface->DrawSetTextColor(255, 255, 255, 220);

	int y = nTitleTall + nHeadingGap;

	for (const wchar_t* const pwszLine : lines)
	{
		int nLineWide = 0, nLineTall = 0;
		pSurface->GetTextSize(s_hLineFont, pwszLine, nLineWide, nLineTall);

		pSurface->DrawSetTextPos(nScreenWide - nLineWide - nPadding, y);
		pSurface->DrawPrintText(pwszLine, static_cast<int>(wcslen(pwszLine)));

		y += nLineTall + nLineSpacing;
	}
}

//-----------------------------------------------------------------------------
// Purpose: draws the watermark on top of the root or game UI panel
//-----------------------------------------------------------------------------
static void Watermark_PaintImpl(vgui::ISurface* const pSurface, const bool bSampleFrame)
{
	const int nMode = delta_watermark.GetInt();
	OverlayProfiler_SetEnabled(nMode == WATERMARK_MODE_DEBUG);

	if (!Watermark_CanDraw())
		return;

	const bool bWantsFps = Watermark_ShowFps() == 1;
	const bool bWantsPos = bWantsFps && Watermark_ShowPos() == 1;

	// The text is from this frame's FPS panel paint; without cl_showfps the
	// panel does not paint and the text is stale.
	static const std::string s_svNoText;
	const std::string& svFpsText = bWantsFps ? s_svFpsText : s_svNoText;

	if (nMode == WATERMARK_MODE_SMALL)
		Watermark_DrawSmall(pSurface, !svFpsText.empty());
	else
		DebugOverlay_Paint(pSurface, svFpsText, bWantsFps, bWantsPos, nMode == WATERMARK_MODE_DEBUG, bSampleFrame);
}

static void Watermark_PaintTop(vgui::ISurface* const pSurface)
{
	Watermark_PaintImpl(pSurface, true);
}

static void Watermark_PaintBaseMod(vgui::ISurface* const pSurface)
{
	Watermark_PaintImpl(pSurface, false);
}


ON_DLL_LOAD_CLIENT("client.dll", VWatermarkPatches, [](CModule&)
{
	// BaseModPanel paints menu Bink after TOP; render both without sampling twice.
	VGui_AddPaintCallback(EVGuiPaintPanel::TOP, &Watermark_PaintTop);
	VGui_AddPaintCallback(EVGuiPaintPanel::BASE_MOD, &Watermark_PaintBaseMod);
});
