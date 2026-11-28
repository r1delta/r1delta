//===========================================================================//
//
// Purpose: Unit tests for the engine-free diegetic world border geometry and
//          configuration logic (worldborder_logic.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "game/shared/worldborder_logic.h"
#include "game_tests.h"

#include <cmath>

static bool WB_Near(const float a, const float b, const float eps = 1.0e-3f)
{
	return std::fabs(a - b) <= eps;
}

void WorldBorder_RunTests()
{
	// Auto-enable rules
	::Check(WorldBorder_IsActiveForMap(-1, "mp_rr_canyonlands_64k_x_64k"), "WorldBorder auto-enables on Kings Canyon");
	::Check(WorldBorder_IsActiveForMap(-1, "MP_RR_CANYONLANDS_64K_X_64K"), "WorldBorder auto-enable is case-insensitive");
	::Check(!WorldBorder_IsActiveForMap(-1, "mp_wargames"), "WorldBorder auto-disables on non-KC maps");
	::Check(!WorldBorder_IsActiveForMap(0, "mp_rr_canyonlands_64k_x_64k"), "WorldBorder mode 0 disables on KC");
	::Check(WorldBorder_IsActiveForMap(1, "mp_wargames"), "WorldBorder mode 1 forces on any map");
	::Check(!WorldBorder_IsActiveForMap(-1, nullptr), "WorldBorder null map returns false in auto mode");

	// Color parser
	uint8 r = 0, g = 0, b = 0;
	WorldBorder_ParseColor("255 128 16", r, g, b);
	::Check(r == 255 && g == 128 && b == 16, "WorldBorder parses valid RGB");
	WorldBorder_ParseColor("999 -10 42", r, g, b);
	::Check(r == 255 && g == 0 && b == 42, "WorldBorder clamps out-of-range RGB");
	WorldBorder_ParseColor("bad", r, g, b);
	::Check(r == 0 && g == 200 && b == 255, "WorldBorder falls back to default cyan on invalid string");

	// Box mode evaluation
	WorldBorderConfig_t boxCfg{};
	boxCfg.m_bActive = true;
	boxCfg.m_Shape = EWorldBorderShape::BOX;
	boxCfg.m_flMinX = -31800.0f;
	boxCfg.m_flMaxX = 31800.0f;
	boxCfg.m_flMinY = -31800.0f;
	boxCfg.m_flMaxY = 31800.0f;

	{
		const WorldBorderSample_t s = WorldBorder_Eval2D(31000.0f, 0.0f, boxCfg);
		::Check(WB_Near(s.m_flSignedDist, -800.0f), "Box inside near east wall signed distance is -800");
		::Check(WB_Near(s.m_flNormalX, -1.0f) && WB_Near(s.m_flNormalY, 0.0f), "Box east wall normal points -X");
		::Check(WB_Near(s.m_flClampX, 31000.0f) && WB_Near(s.m_flClampY, 0.0f), "Box inside clamp is unchanged");
	}
	{
		const WorldBorderSample_t s = WorldBorder_Eval2D(32200.0f, 100.0f, boxCfg);
		::Check(WB_Near(s.m_flSignedDist, 400.0f), "Box outside east wall signed distance is +400");
		::Check(WB_Near(s.m_flNormalX, -1.0f) && WB_Near(s.m_flNormalY, 0.0f), "Box outside east wall normal points -X");
		::Check(WB_Near(s.m_flClampX, 31800.0f) && WB_Near(s.m_flClampY, 100.0f), "Box outside east wall clamps X");
	}
	{
		const WorldBorderSample_t s = WorldBorder_Eval2D(32100.0f, 32200.0f, boxCfg);
		::Check(WB_Near(s.m_flSignedDist, 500.0f), "Box outside NE corner uses Euclidean distance (300,400 -> 500)");
		::Check(WB_Near(s.m_flNormalX, -0.6f) && WB_Near(s.m_flNormalY, -0.8f), "Box outside NE corner normal points SW");
		::Check(WB_Near(s.m_flClampX, 31800.0f) && WB_Near(s.m_flClampY, 31800.0f), "Box outside NE corner clamps both axes");
	}

	// Cylinder / arena ring evaluation
	WorldBorderConfig_t ringCfg{};
	ringCfg.m_bActive = true;
	ringCfg.m_Shape = EWorldBorderShape::CYLINDER;
	ringCfg.m_flCenterX = 2500.0f;
	ringCfg.m_flCenterY = -8500.0f;
	ringCfg.m_flRadius = 7000.0f;

	{
		const WorldBorderSample_t s = WorldBorder_Eval2D(2500.0f, -8500.0f, ringCfg);
		::Check(WB_Near(s.m_flSignedDist, -7000.0f), "Ring center signed distance is -radius");
	}
	{
		const WorldBorderSample_t s = WorldBorder_Eval2D(2500.0f + 7500.0f, -8500.0f, ringCfg);
		::Check(WB_Near(s.m_flSignedDist, 500.0f), "Ring outside +X signed distance is +500");
		::Check(WB_Near(s.m_flNormalX, -1.0f) && WB_Near(s.m_flNormalY, 0.0f), "Ring outside +X normal points -X");
		::Check(WB_Near(s.m_flClampX, 9500.0f) && WB_Near(s.m_flClampY, -8500.0f), "Ring outside +X clamps to circumference");
	}
}
