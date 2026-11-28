//=============================================================================//
//
// Purpose: Engine-free geometry and configuration math for the diegetic world
//          border (shared by runtime code and standalone game_tests).
//
//=============================================================================//
#ifndef GAME_SHARED_WORLDBORDER_LOGIC_H
#define GAME_SHARED_WORLDBORDER_LOGIC_H

#include <algorithm>
#include <cmath>
#include "tier0/platform.h"
#include <cstdio>
#include <cstring>

constexpr const char* WORLDBORDER_KC_MAP_NAME = "mp_rr_canyonlands_64k_x_64k";

enum class EWorldBorderShape : int
{
	BOX = 0,
	CYLINDER = 1,
};

struct WorldBorderConfig_t
{
	bool m_bActive = false;
	EWorldBorderShape m_Shape = EWorldBorderShape::BOX;
	float m_flMinX = -31800.0f;
	float m_flMaxX = 31800.0f;
	float m_flMinY = -31800.0f;
	float m_flMaxY = 31800.0f;
	float m_flCenterX = 0.0f;
	float m_flCenterY = 0.0f;
	float m_flRadius = 12000.0f;
	float m_flZMin = -4096.0f;
	float m_flZMax = 8192.0f;
	float m_flVisDist = 4800.0f;
	uint8 m_ColorR = 0;
	uint8 m_ColorG = 200;
	uint8 m_ColorB = 255;
};

struct WorldBorderSample_t
{
	float m_flSignedDist = 0.0f; // < 0 inside playable area, > 0 outside
	float m_flNormalX = 0.0f;    // inward unit normal
	float m_flNormalY = 0.0f;
	float m_flClampX = 0.0f;     // nearest point inside/on border
	float m_flClampY = 0.0f;
};

inline bool WorldBorder_IsActiveForMap(const int nEnableMode, const char* const pszMapName)
{
	if (nEnableMode == 0)
		return false;
	if (nEnableMode > 0)
		return true;
	if (!pszMapName || !pszMapName[0])
		return false;
	return _stricmp(pszMapName, WORLDBORDER_KC_MAP_NAME) == 0;
}

inline void WorldBorder_ParseColor(const char* const pszColor, uint8& r, uint8& g, uint8& b)
{
	r = 0;
	g = 200;
	b = 255;

	if (!pszColor || !pszColor[0])
		return;

	int nr = 0, ng = 200, nb = 255;
	if (sscanf_s(pszColor, "%d %d %d", &nr, &ng, &nb) == 3)
	{
		r = static_cast<uint8>((std::min)((std::max)(nr, 0), 255));
		g = static_cast<uint8>((std::min)((std::max)(ng, 0), 255));
		b = static_cast<uint8>((std::min)((std::max)(nb, 0), 255));
	}
}

inline WorldBorderSample_t WorldBorder_Eval2D(const float flX, const float flY, const WorldBorderConfig_t& cfg)
{
	WorldBorderSample_t out{};

	if (cfg.m_Shape == EWorldBorderShape::CYLINDER)
	{
		const float flRadius = (std::max)(cfg.m_flRadius, 128.0f);
		const float flDx = flX - cfg.m_flCenterX;
		const float flDy = flY - cfg.m_flCenterY;
		const float flLen = std::sqrt(flDx * flDx + flDy * flDy);
		out.m_flSignedDist = flLen - flRadius;

		if (flLen > 1.0e-3f)
		{
			const float flInvLen = 1.0f / flLen;
			out.m_flNormalX = -flDx * flInvLen;
			out.m_flNormalY = -flDy * flInvLen;
			if (out.m_flSignedDist > 0.0f)
			{
				out.m_flClampX = cfg.m_flCenterX + flDx * flInvLen * flRadius;
				out.m_flClampY = cfg.m_flCenterY + flDy * flInvLen * flRadius;
			}
			else
			{
				out.m_flClampX = flX;
				out.m_flClampY = flY;
			}
		}
		else
		{
			out.m_flNormalX = 1.0f;
			out.m_flNormalY = 0.0f;
			out.m_flClampX = flX;
			out.m_flClampY = flY;
		}
		return out;
	}

	const float flMinX = (std::min)(cfg.m_flMinX, cfg.m_flMaxX);
	const float flMaxX = (std::max)(cfg.m_flMinX, cfg.m_flMaxX);
	const float flMinY = (std::min)(cfg.m_flMinY, cfg.m_flMaxY);
	const float flMaxY = (std::max)(cfg.m_flMinY, cfg.m_flMaxY);

	out.m_flClampX = (std::min)((std::max)(flX, flMinX), flMaxX);
	out.m_flClampY = (std::min)((std::max)(flY, flMinY), flMaxY);

	const float flDxMin = flMinX - flX;
	const float flDxMax = flX - flMaxX;
	const float flDyMin = flMinY - flY;
	const float flDyMax = flY - flMaxY;

	if (flDxMin > 0.0f || flDxMax > 0.0f || flDyMin > 0.0f || flDyMax > 0.0f)
	{
		float flOx = 0.0f;
		float flOy = 0.0f;
		if (flDxMin > 0.0f) flOx = -flDxMin;
		else if (flDxMax > 0.0f) flOx = flDxMax;
		if (flDyMin > 0.0f) flOy = -flDyMin;
		else if (flDyMax > 0.0f) flOy = flDyMax;

		const float flDist = std::sqrt(flOx * flOx + flOy * flOy);
		out.m_flSignedDist = flDist;
		if (flDist > 1.0e-3f)
		{
			out.m_flNormalX = -flOx / flDist;
			out.m_flNormalY = -flOy / flDist;
		}
		return out;
	}

	const float flLeft = flX - flMinX;
	const float flRight = flMaxX - flX;
	const float flBottom = flY - flMinY;
	const float flTop = flMaxY - flY;

	float flBest = flLeft;
	out.m_flNormalX = 1.0f;
	out.m_flNormalY = 0.0f;

	if (flRight < flBest)  { flBest = flRight;  out.m_flNormalX = -1.0f; out.m_flNormalY = 0.0f; }
	if (flBottom < flBest) { flBest = flBottom; out.m_flNormalX = 0.0f;  out.m_flNormalY = 1.0f; }
	if (flTop < flBest)    { flBest = flTop;    out.m_flNormalX = 0.0f;  out.m_flNormalY = -1.0f; }

	out.m_flSignedDist = -flBest;
	return out;
}

#endif // GAME_SHARED_WORLDBORDER_LOGIC_H
