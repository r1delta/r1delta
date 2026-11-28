//=============================================================================//
//
// Purpose: Floating damage numbers.
//
// Client script (scripts/vscripts/client/cl_player.nut) reports each hit
// through AddDamageNumber; the numbers rise 40 units from the hit position
// and fade over delta_damage_numbers_lifetime seconds, drawn on top of the
// root VGUI panel. Hits of one source inside the batching window merge.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "vgui/vgui_paint.h"
#include "game/client/damagenumbers.h"
#include "game/client/cdll_util.h"

#include <chrono>

static void DamageNumbers_FontSizeChanged(IConVar* pConVar, const char* pszOldValue, float flOldValue, ChangeUserData_t pUserData);

static ConVar delta_damage_numbers("delta_damage_numbers", "0", FCVAR_GAMEDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show TF2-style floating damage numbers on hit.");
static ConVar delta_damage_numbers_lifetime("delta_damage_numbers_lifetime", "1.5", FCVAR_GAMEDLL, "How long damage numbers stay on screen.");
static ConVar delta_damage_numbers_size("delta_damage_numbers_size", "32", FCVAR_GAMEDLL, "Font size for normal damage numbers.", &DamageNumbers_FontSizeChanged);
static ConVar delta_damage_numbers_crit_size("delta_damage_numbers_crit_size", "36", FCVAR_GAMEDLL, "Font size for critical damage numbers.", &DamageNumbers_FontSizeChanged);
static ConVar delta_damage_numbers_batching("delta_damage_numbers_batching", "1", FCVAR_GAMEDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Batch damage numbers from the same source within a time window.");
static ConVar delta_damage_numbers_batching_window("delta_damage_numbers_batching_window", "3", FCVAR_GAMEDLL, "Time window for batching damage numbers (seconds).");

// More queued numbers than this are dropped (script spam guard).
constexpr size_t DAMAGE_NUMBERS_MAX_QUEUED = 50;

// Hits this close to the world origin carry no real position.
constexpr float DAMAGE_NUMBERS_ORIGIN_EPSILON = 0.1f;

constexpr float DAMAGE_NUMBERS_RISE_UNITS = 40.0f;
constexpr float DAMAGE_NUMBERS_RISE_EXPONENT = 2.5f;
constexpr float DAMAGE_NUMBERS_FADE_START = 0.5f;
constexpr float DAMAGE_NUMBERS_FADE_EXPONENT = 3.0f;

constexpr int DAMAGE_NUMBERS_FONT_WEIGHT = 800;
constexpr int DAMAGE_NUMBERS_CRIT_FONT_WEIGHT = 900;

struct DamageNumber_t
{
	int m_nDamage;
	float m_vecPos[3];
	double m_flSpawnTime;
	bool m_bCritical;
	bool m_bKillShot;
	float m_flBatchWindow; // 0 when batching was off at the hit.
	int m_nSourceID;       // -1 without a source.
};

static std::vector<DamageNumber_t> s_DamageNumbers;

static vgui::HFont s_hFont = 0;
static vgui::HFont s_hCritFont = 0;
static int s_nFontScreenWide = 0;
static int s_nFontScreenTall = 0;

static double DamageNumbers_Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void DamageNumbers_FontSizeChanged(IConVar* /*pConVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	s_hFont = 0;
	s_hCritFont = 0;
}

//-----------------------------------------------------------------------------
// Purpose: drops the numbers whose lifetime ended
//-----------------------------------------------------------------------------
static void DamageNumbers_Expire(const double flNow)
{
	const double flLifetime = delta_damage_numbers_lifetime.GetFloat();

	std::erase_if(s_DamageNumbers, [flNow, flLifetime](const DamageNumber_t& number) {
		return flNow > number.m_flSpawnTime + flLifetime;
	});
}

//-----------------------------------------------------------------------------
// Purpose: expires old hits and checks capacity before a new hit is decoded
//-----------------------------------------------------------------------------
bool DamageNumbers_PrepareHit(double& flNow)
{
	flNow = DamageNumbers_Now();
	DamageNumbers_Expire(flNow);
	return s_DamageNumbers.size() <= DAMAGE_NUMBERS_MAX_QUEUED;
}

//-----------------------------------------------------------------------------
// Purpose: queues a hit at the timestamp captured before argument decoding
//-----------------------------------------------------------------------------
void DamageNumbers_Add(const float flDamage, const float* const pvecPos,
	const bool bCritical, const bool bKillShot, const int nSourceID, const double flNow)
{

	if (fabsf(pvecPos[0]) < DAMAGE_NUMBERS_ORIGIN_EPSILON &&
		fabsf(pvecPos[1]) < DAMAGE_NUMBERS_ORIGIN_EPSILON &&
		fabsf(pvecPos[2]) < DAMAGE_NUMBERS_ORIGIN_EPSILON)
		return;

	DamageNumber_t number;
	number.m_nDamage = static_cast<int>(flDamage);
	number.m_vecPos[0] = pvecPos[0];
	number.m_vecPos[1] = pvecPos[1];
	number.m_vecPos[2] = pvecPos[2];
	number.m_flSpawnTime = flNow;
	number.m_bCritical = bCritical != 0;
	number.m_bKillShot = bKillShot != 0;
	number.m_flBatchWindow = delta_damage_numbers_batching.GetBool() ? delta_damage_numbers_batching_window.GetFloat() : 0.0f;
	number.m_nSourceID = nSourceID;

	s_DamageNumbers.push_back(number);
}


//-----------------------------------------------------------------------------
// Purpose: draws one number with an 8-direction outline
//-----------------------------------------------------------------------------
static void DamageNumbers_DrawNumber(vgui::ISurface* const pSurface, const DamageNumber_t& number, int x, int y, const int nAlpha)
{
	static const int s_OutlineOffsets[8][2] =
	{
		{ -1, -1 }, { 0, -1 }, { 1, -1 },
		{ -1,  0 },            { 1,  0 },
		{ -1,  1 }, { 0,  1 }, { 1,  1 }
	};

	wchar_t wszText[16];
	swprintf_s(wszText, L"%d", number.m_nDamage);
	const int nTextLen = static_cast<int>(wcslen(wszText));

	const vgui::HFont hFont = number.m_bCritical ? s_hCritFont : s_hFont;

	int nTextWide = 0, nTextTall = 0;
	pSurface->GetTextSize(hFont, wszText, nTextWide, nTextTall);

	x -= nTextWide / 2;
	y -= nTextTall / 2;

	pSurface->DrawSetTextFont(hFont);

	if (number.m_bCritical)
		pSurface->DrawSetTextColor(255, 128, 0, nAlpha);
	else
		pSurface->DrawSetTextColor(255, 0, 0, nAlpha);

	for (const int (&offset)[2] : s_OutlineOffsets)
	{
		pSurface->DrawSetTextPos(x + offset[0], y + offset[1]);
		pSurface->DrawPrintText(wszText, nTextLen);
	}

	if (number.m_bKillShot)
		pSurface->DrawSetTextColor(0, 0, 0, nAlpha);
	else
		pSurface->DrawSetTextColor(255, 255, 255, nAlpha);

	pSurface->DrawSetTextPos(x, y);
	pSurface->DrawPrintText(wszText, nTextLen);
}

//-----------------------------------------------------------------------------
// Purpose: expires, batches and draws the queued numbers
//-----------------------------------------------------------------------------
static void DamageNumbers_Paint(vgui::ISurface* const pSurface)
{
	const double flNow = DamageNumbers_Now();

	// Expire first, so the queue drains while the numbers are hidden too.
	DamageNumbers_Expire(flNow);

	if (!delta_damage_numbers.GetBool() || s_DamageNumbers.empty())
		return;

	int nScreenWide = 0, nScreenTall = 0;
	pSurface->GetScreenSize(nScreenWide, nScreenTall);

	// A video mode change drops the surface's fonts; create them again.
	if (nScreenWide != s_nFontScreenWide || nScreenTall != s_nFontScreenTall)
	{
		s_hFont = s_hCritFont = 0;
		s_nFontScreenWide = nScreenWide;
		s_nFontScreenTall = nScreenTall;
	}

	if (!s_hFont)
	{
		s_hFont = pSurface->CreateFont();
		pSurface->SetFontGlyphSet(s_hFont, "ConduitITCPro-Medium", delta_damage_numbers_size.GetInt(),
			DAMAGE_NUMBERS_FONT_WEIGHT, 0, 0, vgui::ISurface::FONTFLAG_ANTIALIAS);
	}

	if (!s_hCritFont)
	{
		s_hCritFont = pSurface->CreateFont();
		pSurface->SetFontGlyphSet(s_hCritFont, "ConduitITCPro-Medium", delta_damage_numbers_crit_size.GetInt(),
			DAMAGE_NUMBERS_CRIT_FONT_WEIGHT, 0, 0, vgui::ISurface::FONTFLAG_ANTIALIAS);
	}

	const float flLifetime = delta_damage_numbers_lifetime.GetFloat();
	const bool bBatching = delta_damage_numbers_batching.GetBool();

	// Backwards, so a number can merge into the one queued before it.
	for (int i = static_cast<int>(s_DamageNumbers.size()) - 1; i >= 0; --i)
	{
		DamageNumber_t& number = s_DamageNumbers[i];

		if (bBatching && number.m_flBatchWindow > 0.0f && number.m_nSourceID != -1 && i > 0)
		{
			DamageNumber_t& previous = s_DamageNumbers[i - 1];

			if (number.m_flSpawnTime - previous.m_flSpawnTime <= number.m_flBatchWindow && previous.m_nSourceID == number.m_nSourceID)
			{
				// The merged number restarts from the newest hit.
				previous.m_nDamage += number.m_nDamage;
				previous.m_flSpawnTime = number.m_flSpawnTime;
				memcpy(previous.m_vecPos, number.m_vecPos, sizeof(previous.m_vecPos));
				previous.m_bCritical = previous.m_bCritical || number.m_bCritical;
				previous.m_bKillShot = previous.m_bKillShot || number.m_bKillShot;

				s_DamageNumbers.erase(s_DamageNumbers.begin() + i);
				continue;
			}
		}

		const float flLifeFrac = flLifetime > 0.0f ? static_cast<float>(flNow - number.m_flSpawnTime) / flLifetime : 1.0f;

		// Ease in: slow rise first, fast at the end.
		const float vecAnimated[3] =
		{
			number.m_vecPos[0],
			number.m_vecPos[1],
			number.m_vecPos[2] + powf(flLifeFrac, DAMAGE_NUMBERS_RISE_EXPONENT) * DAMAGE_NUMBERS_RISE_UNITS
		};

		int x = 0, y = 0;

		if (!GetVectorInScreenSpace(vecAnimated, x, y))
			continue;

		// Fades over the second half of the lifetime, slowly at first.
		int nAlpha = 255;

		if (flLifeFrac > DAMAGE_NUMBERS_FADE_START)
		{
			const float flFadeFrac = (flLifeFrac - DAMAGE_NUMBERS_FADE_START) / (1.0f - DAMAGE_NUMBERS_FADE_START);
			nAlpha = std::max(0, static_cast<int>(255.0f * (1.0f - powf(flFadeFrac, DAMAGE_NUMBERS_FADE_EXPONENT))));
		}

		DamageNumbers_DrawNumber(pSurface, number, x, y, nAlpha);
	}
}


ON_DLL_LOAD_CLIENT("client.dll", VDamageNumbersPatches, [](CModule&)
{
	VGui_AddPaintCallback(EVGuiPaintPanel::TOP, &DamageNumbers_Paint);
});
