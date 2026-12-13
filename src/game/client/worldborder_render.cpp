//=============================================================================//
//
// Purpose: mp_wargames-style 3D diegetic holographic world border renderer
//          on the client (see docs/re/worldborder.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/modelloader.h"
#include "game/client/viewrender.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterialinternal.h"
#include "materialsystem/worldborder_glow.h"
#include "game/shared/worldborder.h"
#include "tier1/cmd.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

constexpr int WB_FIND_MATERIAL_CONTEXT = 10;
// TFO's compact render-context mode: the imported Source enum's model value
// follows eight texture modes and does not describe this native entry.
constexpr MaterialMatrixMode_t WB_MATRIX_MODEL = static_cast<MaterialMatrixMode_t>(2);
// CViewSetup matrix offsets (verified in client.dll+0x331EF4..0x331F18).
constexpr ptrdiff_t WB_VIEWSETUP_VIEW_MATRIX_OFFSET = 0x40;
constexpr ptrdiff_t WB_VIEWSETUP_PROJ_MATRIX_OFFSET = 0x80;

// Dynamic vertex format matching UnlitTwoTexture slot 9 (matsys+0x82779):
// POS3F (bit 9 clear -> R32G32B32_FLOAT) + COMPRESSED flag (0x400) + COLOR4UB
// (0x4) + TEXCOORD0 2F (0x20000), stride 24 bytes.
constexpr uint64 WB_VERTEX_FORMAT = 0x20405ULL;
constexpr uint32 WB_VERTEX_STRIDE = 0x18u;

// Drawn when r1d_border_material names a material this client does not have.
static constexpr const char WB_DEFAULT_MATERIAL_NAME[] = "r1d/worldborder_grid";

// World units per single grid texture repeat.
constexpr float WB_GRID_TILE_UNITS = 192.0f;
// Horizontal strip width for box wall subdivision (keeps alpha falloff smooth).
constexpr float WB_BOX_STRIP_WIDTH = 512.0f;
// Number of angular segments for cylinder/ring mode.
constexpr int WB_RING_SEGMENTS = 96;
// Distance from border where the color shifts from cyan toward warning amber/red.
constexpr float WB_WARN_PROXIMITY = 700.0f;
// Maximum vertices per single dynamic mesh batch (600 * 24 = 14.4 KiB, well under dynamic VB ring size).
constexpr size_t WB_MAX_VERTS_PER_BATCH = 600;
// A ring that moves or resizes by more than this in one step is a new ring: it is drawn where it is at once.
constexpr float WB_RING_SMOOTH_MAX_STEP = 2000.0f;
// Seconds a step of a moving ring takes: between changes of its convars this long apart. Changes closer together
// are one step (its convars need not arrive in one frame); after a longer pause the ring moves at the shortest.
constexpr double WB_RING_SMOOTH_MIN_STEP_TIME = 0.03;
constexpr double WB_RING_SMOOTH_MAX_STEP_TIME = 0.5;
// The drawn ring takes this much longer than a step took, so that it is still moving when the next step is late.
constexpr double WB_RING_SMOOTH_SLACK = 1.25;


namespace
{

	struct BorderVertex_t
	{
		float x, y, z;
		uint8 r, g, b, a;
		float u, v;
	};
	static_assert(sizeof(BorderVertex_t) == WB_VERTEX_STRIDE, "BorderVertex_t stride");
	static_assert(sizeof(BorderVertex_t) == WORLDBORDER_GLOW_VERTEX_STRIDE, "the glow pass draws the wall's vertices");

}

static ConVar r1d_border_glow("r1d_border_glow", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"1 = the world border wall glows where it meets the ground and other geometry, on servers that set r1d_border_glow_width; 0 = never.");

// The ring as it is drawn (center X, center Y, radius): on its way from where it was drawn when the convars last
// changed to where they put it.
struct WorldBorderRingMotion_t
{
	bool m_bValid = false;
	float m_From[3] = {};
	float m_To[3] = {};
	double m_flStartTime = 0.0;
	double m_flStepTime = 0.0;
};

static WorldBorderRingMotion_t s_RingMotion;
// For r1d_border_status: the ring as last drawn, the steps of its convars and the views it was drawn in a new place.
static float s_RingShown[3] = {};
static std::atomic<uint64> s_nRingSteps{ 0 };
static std::atomic<uint64> s_nRingMovedViews{ 0 };

static IMaterialInternal* s_pBorderMaterial = nullptr;
static bool s_bBorderMaterialAttempted = false;
// The r1d_border_material value s_pBorderMaterial was resolved for.
static char s_szBorderMaterialName[128] = "";
static std::vector<BorderVertex_t> s_vecVerts;

// Diagnostic counters for r1d_border_status.
static std::atomic<uint64> s_nSceneCalls{ 0 };
static std::atomic<uint64> s_nDrawCalls{ 0 };
static std::atomic<uint64> s_nAllocFailures{ 0 };
static std::atomic<size_t> s_nLastVerts{ 0 };
static std::atomic<bool> s_bLastActive{ false };
static std::atomic<int> s_nLastShape{ 0 };
static float s_flLastCam[3] = {};
static char s_szLastMap[MAX_PATH] = {};
static char s_szLastMatName[128] = "<none>";
static bool s_bLastMatError = false;
static bool s_bLastMatFinished = false;

//-----------------------------------------------------------------------------
// Purpose: extracts world camera position from the 4x4 rigid view matrix
//-----------------------------------------------------------------------------
static bool WorldBorder_CameraPosFromViewMatrix(const float* const m, float& outX, float& outY, float& outZ)
{
	// Row-major VMatrix has translation in column 3 (m[3], m[7], m[11]) and
	// bottom row [0, 0, 0, 1]; column-major has translation in row 3 (m[12..14]).
	const float flBottomSum = std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]);
	const float flRightSum = std::fabs(m[3]) + std::fabs(m[7]) + std::fabs(m[11]);

	if (flRightSum >= flBottomSum)
	{
		// Row-major: v_cam = R * v_world + t => cam_world = -R^T * t
		const float tx = m[3], ty = m[7], tz = m[11];
		outX = -(m[0] * tx + m[4] * ty + m[8] * tz);
		outY = -(m[1] * tx + m[5] * ty + m[9] * tz);
		outZ = -(m[2] * tx + m[6] * ty + m[10] * tz);
	}
	else
	{
		// Column-major: columns 0..2 are R^T rows, column 3 is t
		const float tx = m[12], ty = m[13], tz = m[14];
		outX = -(m[0] * tx + m[1] * ty + m[2] * tz);
		outY = -(m[4] * tx + m[5] * ty + m[6] * tz);
		outZ = -(m[8] * tx + m[9] * ty + m[10] * tz);
	}

	return std::isfinite(outX) && std::isfinite(outY) && std::isfinite(outZ);
}

//-----------------------------------------------------------------------------
// Purpose: finds a wall material by name; null when missing or the error material
//-----------------------------------------------------------------------------
static IMaterialInternal* WorldBorder_FindMaterial(IMaterialSystem* const pMaterials, const char* const pszName)
{
	IMaterialInternal* const pMat = static_cast<IMaterialInternal*>(pMaterials->FindMaterial(
		pszName, nullptr, WB_FIND_MATERIAL_CONTEXT, false, nullptr));

	if (!pMat)
	{
		Warning(eDLL_T::CLIENT, "WorldBorder: FindMaterial('%s') returned null\n", pszName);
		return nullptr;
	}

	const char* const pszActual = pMat->GetName();
	strncpy_s(s_szLastMatName, pszActual ? pszActual : "<null>", _TRUNCATE);
	s_bLastMatError = pMat->IsErrorMaterial();

	if (s_bLastMatError)
	{
		Warning(eDLL_T::CLIENT, "WorldBorder: material '%s' resolved to error material ('%s')\n",
			pszName, s_szLastMatName);
		return nullptr;
	}

	return pMat;
}

//-----------------------------------------------------------------------------
// Purpose: resolves and finishes the r1d_border_material wall material on main thread
//-----------------------------------------------------------------------------
static IMaterialInternal* WorldBorder_GetMaterial(IMaterialSystem* const pMaterials)
{
	const char* const pszWanted = r1d_border_material.GetString();
	if (strcmp(pszWanted, s_szBorderMaterialName) != 0)
	{
		if (s_pBorderMaterial)
			s_pBorderMaterial->ArtificialRelease();

		s_pBorderMaterial = nullptr;
		s_bBorderMaterialAttempted = false;
		strncpy_s(s_szBorderMaterialName, pszWanted, _TRUNCATE);
	}

	if (s_pBorderMaterial)
	{
		if (s_pBorderMaterial->IsPrecached())
			return s_pBorderMaterial;

		s_pBorderMaterial->Precache();
		return s_pBorderMaterial->IsPrecached() ? s_pBorderMaterial : nullptr;
	}

	if (s_bBorderMaterialAttempted)
		return nullptr;

	s_bBorderMaterialAttempted = true;
	IMaterialInternal* pMat = WorldBorder_FindMaterial(pMaterials, s_szBorderMaterialName);
	if (!pMat && strcmp(s_szBorderMaterialName, WB_DEFAULT_MATERIAL_NAME) != 0)
		pMat = WorldBorder_FindMaterial(pMaterials, WB_DEFAULT_MATERIAL_NAME);

	if (!pMat)
		return nullptr;

	pMat->ArtificialAddRef();
	pMat->Precache();
	s_pBorderMaterial = pMat;
	s_bLastMatFinished = s_pBorderMaterial->IsPrecached();

	return s_bLastMatFinished ? s_pBorderMaterial : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: a server moves a closing ring in steps, a few convar changes a
//          second. The wall is drawn moving from step to step instead: it
//          takes the time between the last two steps to get to the latest one.
//-----------------------------------------------------------------------------
static void WorldBorder_SmoothRing(WorldBorderConfig_t& cfg)
{
	WorldBorderRingMotion_t& motion = s_RingMotion;

	if (!cfg.m_bActive || cfg.m_Shape != EWorldBorderShape::CYLINDER)
	{
		motion.m_bValid = false;
		return;
	}

	const double flNow = Plat_FloatTime();
	const float target[3] = { cfg.m_flCenterX, cfg.m_flCenterY, cfg.m_flRadius };

	float shown[3];
	bool bChanged = false;
	bool bJumped = !motion.m_bValid;

	for (int i = 0; i < 3; ++i)
	{
		const float flFrac = (motion.m_bValid && motion.m_flStepTime > 0.0)
			? static_cast<float>(std::clamp((flNow - motion.m_flStartTime) / motion.m_flStepTime, 0.0, 1.0))
			: 1.0f;

		shown[i] = motion.m_From[i] + (motion.m_To[i] - motion.m_From[i]) * flFrac;
		bChanged = bChanged || target[i] != motion.m_To[i];
		bJumped = bJumped || std::fabs(target[i] - motion.m_To[i]) > WB_RING_SMOOTH_MAX_STEP;
	}

	if (bJumped)
	{
		motion.m_bValid = true;
		motion.m_flStepTime = 0.0;
		motion.m_flStartTime = flNow;
		memcpy(motion.m_From, target, sizeof(target));
		memcpy(motion.m_To, target, sizeof(target));
		return;
	}

	if (bChanged)
	{
		const double flSinceStep = flNow - motion.m_flStartTime;

		// The rest of a step whose convars come in over more than one frame.
		if (flSinceStep >= WB_RING_SMOOTH_MIN_STEP_TIME)
		{
			motion.m_flStepTime = flSinceStep > WB_RING_SMOOTH_MAX_STEP_TIME
				? WB_RING_SMOOTH_MIN_STEP_TIME
				: flSinceStep * WB_RING_SMOOTH_SLACK;
			motion.m_flStartTime = flNow;
			memcpy(motion.m_From, shown, sizeof(shown));
			s_nRingSteps.fetch_add(1, std::memory_order_relaxed);
		}

		memcpy(motion.m_To, target, sizeof(target));
	}

	if (memcmp(s_RingShown, shown, sizeof(shown)) != 0)
	{
		memcpy(s_RingShown, shown, sizeof(shown));
		s_nRingMovedViews.fetch_add(1, std::memory_order_relaxed);
	}

	cfg.m_flCenterX = shown[0];
	cfg.m_flCenterY = shown[1];
	cfg.m_flRadius = shown[2];
}

static void WorldBorder_PushQuad(std::vector<BorderVertex_t>& verts,
	const float x0, const float y0, const float z0, const float u0, const float v0,
	const float x1, const float y1, const float z1, const float u1, const float v1,
	const uint8 r, const uint8 g, const uint8 b, const uint8 aBottom, const uint8 aTop)
{
	if (aBottom == 0 && aTop == 0)
		return;

	const BorderVertex_t bl{ x0, y0, z0, r, g, b, aBottom, u0, v0 };
	const BorderVertex_t br{ x1, y1, z0, r, g, b, aBottom, u1, v0 };
	const BorderVertex_t tr{ x1, y1, z1, r, g, b, aTop,    u1, v1 };
	const BorderVertex_t tl{ x0, y0, z1, r, g, b, aTop,    u0, v1 };

	verts.push_back(bl);
	verts.push_back(br);
	verts.push_back(tr);
	verts.push_back(bl);
	verts.push_back(tr);
	verts.push_back(tl);
}

//-----------------------------------------------------------------------------
// Purpose: blends base holo color toward amber/orange-red when close to or outside border
//-----------------------------------------------------------------------------
static void WorldBorder_ComputeColor(const WorldBorderConfig_t& cfg, const float flDistToWall,
	const bool bOutside, const float flPulse, uint8& outR, uint8& outG, uint8& outB, float& outBoost)
{
	float flWarn = 0.0f;
	if (bOutside)
		flWarn = 1.0f;
	else if (flDistToWall < WB_WARN_PROXIMITY)
		flWarn = 1.0f - (flDistToWall / WB_WARN_PROXIMITY);

	// Base wargames cyan -> warning amber/crimson
	const float flTargetR = 255.0f;
	const float flTargetG = bOutside ? 48.0f : 120.0f;
	const float flTargetB = 24.0f;

	const float r = static_cast<float>(cfg.m_ColorR) + (flTargetR - static_cast<float>(cfg.m_ColorR)) * flWarn;
	const float g = static_cast<float>(cfg.m_ColorG) + (flTargetG - static_cast<float>(cfg.m_ColorG)) * flWarn;
	const float b = static_cast<float>(cfg.m_ColorB) + (flTargetB - static_cast<float>(cfg.m_ColorB)) * flWarn;

	outR = static_cast<uint8>(std::clamp(r, 0.0f, 255.0f));
	outG = static_cast<uint8>(std::clamp(g, 0.0f, 255.0f));
	outB = static_cast<uint8>(std::clamp(b, 0.0f, 255.0f));
	outBoost = 1.0f + flWarn * (0.55f + 0.25f * flPulse);
}

static void WorldBorder_BuildWallBand(std::vector<BorderVertex_t>& verts,
	const float x0, const float y0, const float x1, const float y1,
	const float u0, const float u1, const float flCamZ,
	const float flZMin, const float flZMax,
	const uint8 r, const uint8 g, const uint8 b, const float flAlphaScale)
{
	// Three vertical bands around camera altitude give an mp_wargames-style look:
	//  - Bright eye-level core band around [camZ - 900, camZ + 1200]
	//  - Soft fade toward zMin and zMax so the curtain dissolves cleanly into the sky.
	const float zMidLow  = std::clamp(flCamZ - 900.0f,  flZMin, flZMax);
	const float zMidHigh = std::clamp(flCamZ + 1200.0f, flZMin, flZMax);
	const float zTopFade = std::clamp(flCamZ + 3600.0f, flZMin, flZMax);
	const float zBotFade = std::clamp(flCamZ - 2600.0f, flZMin, flZMax);

	const auto toByte = [](const float v) -> uint8
	{
		return static_cast<uint8>(std::clamp(v * 255.0f, 0.0f, 255.0f));
	};

	const uint8 aCore = toByte(0.60f * flAlphaScale);
	const uint8 aEdge = toByte(0.16f * flAlphaScale);
	const uint8 aZero = 0;

	if (zMidHigh > zMidLow + 1.0f)
	{
		WorldBorder_PushQuad(verts, x0, y0, zMidLow, u0, zMidLow / WB_GRID_TILE_UNITS,
			x1, y1, zMidHigh, u1, zMidHigh / WB_GRID_TILE_UNITS, r, g, b, aCore, aCore);
	}
	if (zTopFade > zMidHigh + 1.0f)
	{
		WorldBorder_PushQuad(verts, x0, y0, zMidHigh, u0, zMidHigh / WB_GRID_TILE_UNITS,
			x1, y1, zTopFade, u1, zTopFade / WB_GRID_TILE_UNITS, r, g, b, aCore, aZero);
	}
	if (zMidLow > zBotFade + 1.0f)
	{
		WorldBorder_PushQuad(verts, x0, y0, zBotFade, u0, zBotFade / WB_GRID_TILE_UNITS,
			x1, y1, zMidLow, u1, zMidLow / WB_GRID_TILE_UNITS, r, g, b, aEdge, aCore);
	}
}

static void WorldBorder_BuildGeometry(const WorldBorderConfig_t& cfg,
	const float flCamX, const float flCamY, const float flCamZ, const float flPulse,
	std::vector<BorderVertex_t>& verts)
{
	verts.clear();

	const WorldBorderSample_t sample = WorldBorder_Eval2D(flCamX, flCamY, cfg);
	const bool bOutside = sample.m_flSignedDist > 0.0f;
	const float flZMin = (std::min)(cfg.m_flZMin, cfg.m_flZMax);
	const float flZMax = (std::max)(cfg.m_flZMin, cfg.m_flZMax);

	if (cfg.m_Shape == EWorldBorderShape::CYLINDER)
	{
		const float flVisMax = (cfg.m_flVisDist > 0.0f) ? (cfg.m_flVisDist * 4.0f) : 100000.0f;
		const float flDistToRing = std::fabs(sample.m_flSignedDist);
		if (flDistToRing > flVisMax)
			return;

		uint8 r, g, b;
		float flBoost;
		WorldBorder_ComputeColor(cfg, flDistToRing, bOutside, flPulse, r, g, b, flBoost);

		const float flRadius = cfg.m_flRadius;
		const float flCircum = 6.2831853f * flRadius;
		const float flStep = 6.2831853f / static_cast<float>(WB_RING_SEGMENTS);

		for (int i = 0; i < WB_RING_SEGMENTS; ++i)
		{
			const float a0 = flStep * static_cast<float>(i);
			const float a1 = flStep * static_cast<float>(i + 1);
			const float x0 = cfg.m_flCenterX + std::cos(a0) * flRadius;
			const float y0 = cfg.m_flCenterY + std::sin(a0) * flRadius;
			const float x1 = cfg.m_flCenterX + std::cos(a1) * flRadius;
			const float y1 = cfg.m_flCenterY + std::sin(a1) * flRadius;

			const float mx = 0.5f * (x0 + x1) - flCamX;
			const float my = 0.5f * (y0 + y1) - flCamY;
			const float segDist = std::sqrt(mx * mx + my * my);
			if (segDist > flVisMax)
				continue;

			const float flFade = (cfg.m_flVisDist > 0.0f)
				? std::clamp(1.0f - (segDist / flVisMax), 0.14f, 1.0f)
				: 1.0f;
			const float u0 = (flCircum * static_cast<float>(i) / static_cast<float>(WB_RING_SEGMENTS)) / WB_GRID_TILE_UNITS;
			const float u1 = (flCircum * static_cast<float>(i + 1) / static_cast<float>(WB_RING_SEGMENTS)) / WB_GRID_TILE_UNITS;

			WorldBorder_BuildWallBand(verts, x0, y0, x1, y1, u0, u1, flCamZ, flZMin, flZMax,
				r, g, b, (std::min)(1.0f, flFade * flBoost));
		}
		return;
	}

	// Box mode: emit subdivided wall strips near the camera for each of the 4 planes.
	const float flMinX = (std::min)(cfg.m_flMinX, cfg.m_flMaxX);
	const float flMaxX = (std::max)(cfg.m_flMinX, cfg.m_flMaxX);
	const float flMinY = (std::min)(cfg.m_flMinY, cfg.m_flMaxY);
	const float flMaxY = (std::max)(cfg.m_flMinY, cfg.m_flMaxY);
	const float flVisMax = (cfg.m_flVisDist > 0.0f) ? cfg.m_flVisDist : 20000.0f;

	const auto emitPlaneX = [&](const float flPlaneX)
	{
		const float flPerpDist = std::fabs(flCamX - flPlaneX);
		if (cfg.m_flVisDist > 0.0f && flPerpDist > flVisMax)
			return;

		const float flSpanStart = (std::max)(flMinY, flCamY - flVisMax);
		const float flSpanEnd = (std::min)(flMaxY, flCamY + flVisMax);
		if (flSpanEnd <= flSpanStart + 1.0f)
			return;

		uint8 r, g, b;
		float flBoost;
		WorldBorder_ComputeColor(cfg, flPerpDist, bOutside, flPulse, r, g, b, flBoost);

		for (float y0 = flSpanStart; y0 < flSpanEnd; y0 += WB_BOX_STRIP_WIDTH)
		{
			const float y1 = (std::min)(y0 + WB_BOX_STRIP_WIDTH, flSpanEnd);
			const float dy = 0.5f * (y0 + y1) - flCamY;
			const float d = std::sqrt(flPerpDist * flPerpDist + dy * dy);
			if (cfg.m_flVisDist > 0.0f && d > flVisMax)
				continue;

			const float flFade = (cfg.m_flVisDist > 0.0f)
				? std::clamp(1.0f - (d / flVisMax), 0.0f, 1.0f)
				: 1.0f;

			WorldBorder_BuildWallBand(verts, flPlaneX, y0, flPlaneX, y1,
				y0 / WB_GRID_TILE_UNITS, y1 / WB_GRID_TILE_UNITS,
				flCamZ, flZMin, flZMax, r, g, b, (std::min)(1.0f, flFade * flBoost));
		}
	};

	const auto emitPlaneY = [&](const float flPlaneY)
	{
		const float flPerpDist = std::fabs(flCamY - flPlaneY);
		if (cfg.m_flVisDist > 0.0f && flPerpDist > flVisMax)
			return;

		const float flSpanStart = (std::max)(flMinX, flCamX - flVisMax);
		const float flSpanEnd = (std::min)(flMaxX, flCamX + flVisMax);
		if (flSpanEnd <= flSpanStart + 1.0f)
			return;

		uint8 r, g, b;
		float flBoost;
		WorldBorder_ComputeColor(cfg, flPerpDist, bOutside, flPulse, r, g, b, flBoost);

		for (float x0 = flSpanStart; x0 < flSpanEnd; x0 += WB_BOX_STRIP_WIDTH)
		{
			const float x1 = (std::min)(x0 + WB_BOX_STRIP_WIDTH, flSpanEnd);
			const float dx = 0.5f * (x0 + x1) - flCamX;
			const float d = std::sqrt(flPerpDist * flPerpDist + dx * dx);
			if (cfg.m_flVisDist > 0.0f && d > flVisMax)
				continue;

			const float flFade = (cfg.m_flVisDist > 0.0f)
				? std::clamp(1.0f - (d / flVisMax), 0.0f, 1.0f)
				: 1.0f;

			WorldBorder_BuildWallBand(verts, x0, flPlaneY, x1, flPlaneY,
				x0 / WB_GRID_TILE_UNITS, x1 / WB_GRID_TILE_UNITS,
				flCamZ, flZMin, flZMax, r, g, b, (std::min)(1.0f, flFade * flBoost));
		}
	};

	emitPlaneX(flMinX);
	emitPlaneX(flMaxX);
	emitPlaneY(flMinY);
	emitPlaneY(flMaxY);
}

static void WorldBorder_SubmitVerts(IMaterialSystem* const pMaterials, IMaterial* const pMaterial,
	const float* const pViewMatrix, const float* const pProjMatrix,
	const std::vector<BorderVertex_t>& verts)
{
	if (verts.empty())
		return;

	IMatRenderContext* const pContext = pMaterials->GetRenderContext();
	if (!pContext)
		return;

	pContext->BeginRender();
	pContext->PushMatrix4x4(MATERIAL_PROJECTION, *reinterpret_cast<const VMatrix*>(pProjMatrix));
	pContext->PushMatrix4x4(MATERIAL_VIEW, *reinterpret_cast<const VMatrix*>(pViewMatrix));
	pContext->PushIdentity(WB_MATRIX_MODEL);
	pContext->Bind(pMaterial);

	size_t nOffset = 0;
	while (nOffset < verts.size())
	{
		size_t nBatch = (std::min)(verts.size() - nOffset, WB_MAX_VERTS_PER_BATCH);
		nBatch -= (nBatch % 3u);
		if (nBatch == 0)
			break;

		DynVtxRange_s desc{};
		desc.m_nFormat = WB_VERTEX_FORMAT;
		desc.m_nStride = WB_VERTEX_STRIDE;

		void* const pDst = pContext->MapDynamicVertices(static_cast<uint32>(nBatch), &desc);

		if (pDst)
		{
			memcpy(pDst, verts.data() + nOffset, nBatch * sizeof(BorderVertex_t));
			desc.m_nNumVerts = static_cast<uint32>(nBatch);
			pContext->UnmapDynamicVertices(static_cast<uint32>(nBatch));
			pContext->Bind(pMaterial);
			pContext->DrawDynamicTris(&desc, nullptr);
			s_nDrawCalls.fetch_add(1, std::memory_order_relaxed);
		}
		else
		{
			s_nAllocFailures.fetch_add(1, std::memory_order_relaxed);
		}

		nOffset += nBatch;
	}

	pContext->PopMatrix(WB_MATRIX_MODEL);
	pContext->PopMatrix(MATERIAL_VIEW);
	pContext->PopMatrix(MATERIAL_PROJECTION);
	pContext->EndRender();
	pContext->Release();
}

//-----------------------------------------------------------------------------
// Purpose: what the glow pass needs of this view: the transform to clip space
//          and the view depth of a hardware depth value
// Output : false when the projection is not a perspective one
//-----------------------------------------------------------------------------
static bool WorldBorder_BuildGlowFrame(const float* const pViewMatrix, const float* const pProjMatrix, WorldBorderGlowFrame_t& frame)
{
	// The matrices are row-major and multiply column vectors (the game's
	// projection has rows 2 and 3 of (0, 0, -1, -near) and (0, 0, -1, 0)).
	// clip.z = zScale * viewZ + zOffset and clip.w = wScale * viewZ, so that
	// depth = clip.z / clip.w = zScale / wScale + zOffset / clip.w.
	const float flZScale = pProjMatrix[10];
	const float flZOffset = pProjMatrix[11];
	const float flWScale = pProjMatrix[14];

	if (pProjMatrix[15] != 0.0f || std::fabs(flWScale) < 1e-6f || std::fabs(flZOffset) < 1e-6f)
		return false;

	for (int nRow = 0; nRow < 4; ++nRow)
	{
		for (int nCol = 0; nCol < 4; ++nCol)
		{
			float flSum = 0.0f;
			for (int k = 0; k < 4; ++k)
				flSum += pProjMatrix[nRow * 4 + k] * pViewMatrix[k * 4 + nCol];

			frame.m_ViewProj[nRow * 4 + nCol] = flSum;
		}
	}

	frame.m_flDepthOffset = flZScale / flWScale;
	frame.m_flDepthScale = flZOffset;
	frame.m_flWidth = r1d_border_glow_width.GetFloat();
	frame.m_flBrightness = r1d_border_glow_brightness.GetFloat();
	return true;
}

static void (*CViewRender__ViewDrawScene)(CViewRender*, const RenderViewSetup*, void*, void*, bool, void*, void*);

void CViewRender::ViewDrawScene(const RenderViewSetup* const pView, void* const pArg3, void* const pArg4,
	const bool bArg5, void* const pArg6, void* const pArg7)
{
	CViewRender__ViewDrawScene(this, pView, pArg3, pArg4, bArg5, pArg6, pArg7);
	s_nSceneCalls.fetch_add(1, std::memory_order_relaxed);

	if (!pView || !g_pMaterialSystem)
		return;

	char szMap[MAX_PATH] = {};
	CModelLoader::GetLevelName(szMap, sizeof(szMap));
	strncpy_s(s_szLastMap, szMap, _TRUNCATE);

	WorldBorderConfig_t cfg = WorldBorder_ReadConfig(szMap);
	WorldBorder_SmoothRing(cfg);
	s_bLastActive.store(cfg.m_bActive, std::memory_order_relaxed);
	s_nLastShape.store(static_cast<int>(cfg.m_Shape), std::memory_order_relaxed);
	if (!cfg.m_bActive)
		return;

	IMaterialSystem* const pMaterials = g_pMaterialSystem;
	IMaterialInternal* const pMaterial = WorldBorder_GetMaterial(pMaterials);
	s_bLastMatFinished = (pMaterial != nullptr);
	if (!pMaterial)
		return;

	const float* const pViewMatrix = reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(pView) + WB_VIEWSETUP_VIEW_MATRIX_OFFSET);
	const float* const pProjMatrix = reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(pView) + WB_VIEWSETUP_PROJ_MATRIX_OFFSET);

	float flCamX = 0.0f, flCamY = 0.0f, flCamZ = 0.0f;
	if (!WorldBorder_CameraPosFromViewMatrix(pViewMatrix, flCamX, flCamY, flCamZ))
		return;

	s_flLastCam[0] = flCamX;
	s_flLastCam[1] = flCamY;
	s_flLastCam[2] = flCamZ;

	const float flPulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTickCount64() & 0xFFFFu) * 0.008f);
	WorldBorder_BuildGeometry(cfg, flCamX, flCamY, flCamZ, flPulse, s_vecVerts);
	s_nLastVerts.store(s_vecVerts.size(), std::memory_order_relaxed);
	WorldBorder_SubmitVerts(pMaterials, pMaterial, pViewMatrix, pProjMatrix, s_vecVerts);

	WorldBorderGlowFrame_t glowFrame;
	if (!s_vecVerts.empty() && r1d_border_glow.GetBool() && r1d_border_glow_width.GetFloat() > 0.0f
		&& WorldBorder_BuildGlowFrame(pViewMatrix, pProjMatrix, glowFrame))
	{
		WorldBorderGlow_Queue(glowFrame, s_vecVerts.data(), static_cast<uint32>(s_vecVerts.size()));
	}
}

DECLARE_HOOK(CViewRender_ViewDrawScene,
	"client.dll + 0x3310F0 : 4C 89 4C 24 20 4C 89 44 24 18 48 89 54 24 10 48 89 4C 24 08",
	&CViewRender__ViewDrawScene, &CViewRender::ViewDrawScene, [] { return !IsDedicated(); });

static void WorldBorder_Status_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::CLIENT,
		"WorldBorder: scenes=%llu draws=%llu allocFail=%llu active=%d shape=%d map='%s' cam=(%.1f, %.1f, %.1f) verts=%zu mat='%s' err=%d fin=%d\n",
		static_cast<unsigned long long>(s_nSceneCalls.load()),
		static_cast<unsigned long long>(s_nDrawCalls.load()),
		static_cast<unsigned long long>(s_nAllocFailures.load()),
		s_bLastActive.load() ? 1 : 0,
		s_nLastShape.load(),
		s_szLastMap,
		s_flLastCam[0], s_flLastCam[1], s_flLastCam[2],
		s_nLastVerts.load(),
		s_szLastMatName,
		s_bLastMatError ? 1 : 0,
		s_bLastMatFinished ? 1 : 0);

	Msg(eDLL_T::CLIENT, "WorldBorder ring: drawn at (%.1f, %.1f) radius %.1f; %llu steps of its convars, drawn in a new place in %llu views\n",
		s_RingShown[0], s_RingShown[1], s_RingShown[2],
		static_cast<unsigned long long>(s_nRingSteps.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nRingMovedViews.load(std::memory_order_relaxed)));

	WorldBorderGlow_PrintStatus();
}

static ConCommand r1d_border_status("r1d_border_status", WorldBorder_Status_f,
	"Show client diegetic world border renderer state.", FCVAR_CLIENTDLL);

ON_DLL_UNLOAD_CLIENT("client.dll", WorldBorderRenderCleanup, [](CModule&)
{
	s_pBorderMaterial = nullptr;
	s_bBorderMaterialAttempted = false;
	s_szBorderMaterialName[0] = '\0';
});
