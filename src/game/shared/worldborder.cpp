//=============================================================================//
//
// Purpose: Shared convars and Friday Night Fights zone preset / ring shrink
//          commands for the mp_wargames-style diegetic world border.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/worldborder.h"
#include "tier1/cmd.h"
#include "tier1/cvar.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

ConVar r1d_border_enable("r1d_border_enable", "-1", FCVAR_REPLICATED,
	"Diegetic world border: -1 = auto-enable on Kings Canyon ([-31800, 64500]), 0 = off, 1 = force on.");
ConVar r1d_border_shape("r1d_border_shape", "0", FCVAR_REPLICATED,
	"World border shape: 0 = axis-aligned box (min/max X/Y), 1 = vertical cylinder / arena ring (center X/Y + radius).");
ConVar r1d_border_min_x("r1d_border_min_x", "-31800", FCVAR_REPLICATED,
	"World border box minimum X coordinate.");
ConVar r1d_border_max_x("r1d_border_max_x", "64500", FCVAR_REPLICATED,
	"World border box maximum X coordinate.");
ConVar r1d_border_min_y("r1d_border_min_y", "-31800", FCVAR_REPLICATED,
	"World border box minimum Y coordinate.");
ConVar r1d_border_max_y("r1d_border_max_y", "64500", FCVAR_REPLICATED,
	"World border box maximum Y coordinate.");
ConVar r1d_border_center_x("r1d_border_center_x", "0", FCVAR_REPLICATED,
	"World border cylinder/ring center X coordinate.");
ConVar r1d_border_center_y("r1d_border_center_y", "0", FCVAR_REPLICATED,
	"World border cylinder/ring center Y coordinate.");
ConVar r1d_border_radius("r1d_border_radius", "12000", FCVAR_REPLICATED,
	"World border cylinder/ring radius in world units.");
ConVar r1d_border_z_min("r1d_border_z_min", "-4096", FCVAR_REPLICATED,
	"World border holographic curtain minimum Z height.");
ConVar r1d_border_z_max("r1d_border_z_max", "8192", FCVAR_REPLICATED,
	"World border holographic curtain maximum Z height.");
ConVar r1d_border_vis_dist("r1d_border_vis_dist", "4800", FCVAR_REPLICATED,
	"Distance at which the box world border fades in (0 = always visible everywhere; rings always show up to 4x this range).");
ConVar r1d_border_pushback("r1d_border_pushback", "1", FCVAR_REPLICATED,
	"1 = smoothly push players and vehicles back inside the border, 0 = visual + out-of-bounds timer only.");
ConVar r1d_border_oob_time("r1d_border_oob_time", "5.0", FCVAR_REPLICATED,
	"Seconds before a player outside the world border is killed by TF1's native out-of-bounds timer (0 = disabled).");
ConVar r1d_border_color("r1d_border_color", "0 200 255", FCVAR_REPLICATED,
	"Base RGB color of the holographic world border grid (0-255 each; shifts amber/red on close proximity).");
ConVar r1d_border_material("r1d_border_material", "r1d/worldborder_grid", FCVAR_REPLICATED,
	"Material of the holographic world border wall (vertex color and alpha, one tile every 192 units); a client without it draws r1d/worldborder_grid.");
ConVar r1d_border_glow_width("r1d_border_glow_width", "0", FCVAR_REPLICATED,
	"World units over which the world border wall glows where it meets the ground and other geometry (0 = no glow); clients turn it off with r1d_border_glow 0.",
	true, 0.0f, false, 0.0f);
ConVar r1d_border_glow_brightness("r1d_border_glow_brightness", "1", FCVAR_REPLICATED,
	"Brightness of the world border wall's contact glow.", true, 0.0f, false, 0.0f);

ConVar r1d_border_shrink_seq("r1d_border_shrink_seq", "0", FCVAR_NONE,
	"Internal sequence counter bumped by fnf_ring_shrink to trigger or cancel live ring shrink in sv_r1delta_worldborder.nut.");
ConVar r1d_border_shrink_target("r1d_border_shrink_target", "0", FCVAR_NONE,
	"Target radius for active fnf_ring_shrink (<= 0 cancels an active shrink).");
ConVar r1d_border_shrink_duration("r1d_border_shrink_duration", "60", FCVAR_NONE,
	"Duration in seconds for active fnf_ring_shrink.");
ConVar r1d_border_shrink_delay("r1d_border_shrink_delay", "0", FCVAR_NONE,
	"Delay in seconds before active fnf_ring_shrink starts.");

WorldBorderConfig_t WorldBorder_ReadConfig(const char* const pszMapName)
{
	WorldBorderConfig_t cfg{};
	cfg.m_bActive = WorldBorder_IsActiveForMap(r1d_border_enable.GetInt(), pszMapName);
	cfg.m_Shape = (r1d_border_shape.GetInt() == 1) ? EWorldBorderShape::CYLINDER : EWorldBorderShape::BOX;
	cfg.m_flMinX = r1d_border_min_x.GetFloat();
	cfg.m_flMaxX = r1d_border_max_x.GetFloat();
	cfg.m_flMinY = r1d_border_min_y.GetFloat();
	cfg.m_flMaxY = r1d_border_max_y.GetFloat();
	cfg.m_flCenterX = r1d_border_center_x.GetFloat();
	cfg.m_flCenterY = r1d_border_center_y.GetFloat();
	cfg.m_flRadius = (std::max)(r1d_border_radius.GetFloat(), 128.0f);
	cfg.m_flZMin = r1d_border_z_min.GetFloat();
	cfg.m_flZMax = r1d_border_z_max.GetFloat();
	cfg.m_flVisDist = (std::max)(r1d_border_vis_dist.GetFloat(), 0.0f);
	WorldBorder_ParseColor(r1d_border_color.GetString(), cfg.m_ColorR, cfg.m_ColorG, cfg.m_ColorB);
	return cfg;
}

//-----------------------------------------------------------------------------
// Purpose: Friday Night Fights zone presets (server/host console convenience)
//-----------------------------------------------------------------------------
static void WorldBorder_Preset_f(const CCommand& args)
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::SERVER, "Usage: fnf_border_preset <full|skulltown|market|airbase|artillery|bunker|off>\n");
		return;
	}

	const char* const pszPreset = args.Arg(1);

	// Cancel any active ring shrink when switching presets.
	r1d_border_shrink_target.SetValue(0.0f);
	r1d_border_shrink_seq.SetValue(r1d_border_shrink_seq.GetInt() + 1);

	if (_stricmp(pszPreset, "off") == 0)
	{
		r1d_border_enable.SetValue(0);
		Msg(eDLL_T::SERVER, "World border disabled.\n");
		return;
	}

	if (_stricmp(pszPreset, "full") == 0)
	{
		r1d_border_enable.SetValue(1);
		r1d_border_shape.SetValue(0);
		r1d_border_min_x.SetValue(-31800.0f);
		r1d_border_max_x.SetValue(64500.0f);
		r1d_border_min_y.SetValue(-31800.0f);
		r1d_border_max_y.SetValue(64500.0f);
		r1d_border_vis_dist.SetValue(4800.0f);
		r1d_border_color.SetValue("0 200 255");
		Msg(eDLL_T::SERVER, "World border preset 'full': safe Kings Canyon box [-31800, 64500].\n");
		return;
	}

	// Kings Canyon POI circular arena rings (coordinates inside +-31,800).
	struct RingPreset_t
	{
		const char* pszName;
		float x;
		float y;
		float r;
	};

	static constexpr RingPreset_t kPresets[] = {
		{ "skulltown", -14500.0f, -15500.0f, 6500.0f },
		{ "market",      2500.0f,  -8500.0f, 7000.0f },
		{ "airbase",   -24500.0f,  -4500.0f, 6500.0f },
		{ "artillery",   3500.0f,  17500.0f, 6500.0f },
		{ "bunker",     -8500.0f,   4500.0f, 6000.0f },
	};

	for (const RingPreset_t& p : kPresets)
	{
		if (_stricmp(pszPreset, p.pszName) == 0)
		{
			r1d_border_enable.SetValue(1);
			r1d_border_shape.SetValue(1);
			r1d_border_center_x.SetValue(p.x);
			r1d_border_center_y.SetValue(p.y);
			r1d_border_radius.SetValue(p.r);
			r1d_border_vis_dist.SetValue(4800.0f);
			r1d_border_color.SetValue("0 200 255");
			Msg(eDLL_T::SERVER, "World border preset '%s': ring center=(%.0f, %.0f) radius=%.0f.\n", p.pszName, p.x, p.y, p.r);
			return;
		}
	}

	Warning(eDLL_T::SERVER, "Unknown preset '%s'. Valid: full, skulltown, market, airbase, artillery, bunker, off\n", pszPreset);
}

//-----------------------------------------------------------------------------
// Purpose: Smoothly shrinks the circular arena ring over time (or stops it)
//-----------------------------------------------------------------------------
static void WorldBorder_RingShrink_f(const CCommand& args)
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::SERVER, "Usage: fnf_ring_shrink <target_radius|stop> [duration_sec=60] [delay_sec=0]\n");
		return;
	}

	if (_stricmp(args.Arg(1), "stop") == 0)
	{
		r1d_border_shrink_target.SetValue(0.0f);
		r1d_border_shrink_seq.SetValue(r1d_border_shrink_seq.GetInt() + 1);
		Msg(eDLL_T::SERVER, "World border ring shrink stopped at radius=%.0f.\n", r1d_border_radius.GetFloat());
		return;
	}

	const float flTarget = (std::max)(static_cast<float>(atof(args.Arg(1))), 256.0f);
	const float flDuration = (args.ArgC() >= 3) ? (std::max)(static_cast<float>(atof(args.Arg(2))), 0.0f) : 60.0f;
	const float flDelay = (args.ArgC() >= 4) ? (std::max)(static_cast<float>(atof(args.Arg(3))), 0.0f) : 0.0f;

	r1d_border_enable.SetValue(1);
	r1d_border_shape.SetValue(1);
	r1d_border_shrink_target.SetValue(flTarget);
	r1d_border_shrink_duration.SetValue(flDuration);
	r1d_border_shrink_delay.SetValue(flDelay);
	r1d_border_shrink_seq.SetValue(r1d_border_shrink_seq.GetInt() + 1);

	Msg(eDLL_T::SERVER, "World border ring shrink queued: radius %.0f -> %.0f over %.1fs (delay %.1fs).\n",
		r1d_border_radius.GetFloat(), flTarget, flDuration, flDelay);
}

static ConCommand fnf_border_preset("fnf_border_preset", WorldBorder_Preset_f,
	"Applies a Friday Night Fights diegetic world border preset (full, skulltown, market, airbase, artillery, bunker, off).", FCVAR_NONE);

static ConCommand fnf_ring_shrink("fnf_ring_shrink", WorldBorder_RingShrink_f,
	"Smoothly shrinks the arena ring: fnf_ring_shrink <target_radius|stop> [duration_sec=60] [delay_sec=0].", FCVAR_NONE);
