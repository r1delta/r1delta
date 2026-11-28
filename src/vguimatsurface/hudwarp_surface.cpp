//=============================================================================//
//
// Purpose: Main-thread side of the HUD warp in the VGUI surface.
//
// Ported from TFORevive by Barnaby.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

#include <algorithm>

#include "tier1/convar.h"
#include "materialsystem/hudwarp_render.h"
#include "vguimatsurface/hudwarp_surface.h"

// Used by the HUD settings menu; the surface owns both settings and processing.
static ConVar hudwarp_use_gpu("hudwarp_use_gpu", "1", FCVAR_ARCHIVE, "Use GPU processing for HUD warp");
static ConVar hudwarp_disable("hudwarp_disable", "0", FCVAR_ARCHIVE, "Disable HUD warp");

// Settings block indices HudwarpTransformVertex reads.
constexpr size_t HUDWARP_SETTINGS_SCREEN_WIDTH = 2;
constexpr size_t HUDWARP_SETTINGS_SCREEN_HEIGHT = 3;
constexpr size_t HUDWARP_SETTINGS_X_SCALE = 7;
constexpr size_t HUDWARP_SETTINGS_Y_SCALE = 9;

// hudwarp_chopsize used while the CPU warp does not distort (GPU warp or
// hudwarp_disable): one primitive per screen-sized area, clamped so the
// material system does not allocate huge meshes.
constexpr unsigned int HUDWARP_COARSE_CHOP_MIN = 64;
constexpr unsigned int HUDWARP_COARSE_CHOP_MAX = 512;

// Sampled when the outermost warped panel starts painting; main thread.
// s_bGpuWarpActive holds from there until that panel finished painting.
static bool s_bGpuWarpActive = false;
static bool s_bWarpDisabled = false;

using HudwarpVertexFn = uint32(*)(const float*, const float*, float*);
static HudwarpVertexFn s_pHudwarpTransformVertex = nullptr;

extern "C"
{
	HudwarpVertexFn g_pHudwarpVertexBody = nullptr;
	uint32 HudwarpVertexBridge(const float* pSettings, const float* pIn, float* pOut);
}

// The native leaf preserves every GPR except RAX. Its tessellation callers
// keep their output cursor, loop counter and source pointers in R8-R11.
static HudwarpVertexFn HudwarpVertexHook(HudwarpVertexFn body)
{
	g_pHudwarpVertexBody = body;
	return &HudwarpVertexBridge;
}


//-----------------------------------------------------------------------------
// Purpose: samples the settings and queues the GPU warp begin marker when the
//          outermost warped panel starts painting
//-----------------------------------------------------------------------------
void CMatSystemSurface::EnableWarped(CMatSystemSurface* surface)
{
	if (surface->GetHudwarpDepth() == 0)
	{
		s_bWarpDisabled = hudwarp_disable.GetInt() == 1;
		s_bGpuWarpActive = hudwarp_use_gpu.GetInt() == 1 && HudwarpRender_IsAvailable();

		if (s_bGpuWarpActive)
			HudwarpRender_QueueBegin();
	}

	CMatSystemSurface__PushHudwarp(surface);
}

//-----------------------------------------------------------------------------
// Purpose: queues the GPU warp end marker when the outermost warped panel
//          finished painting
//-----------------------------------------------------------------------------
void CMatSystemSurface::DisableWarped(CMatSystemSurface* surface)
{
	const int nDepth = surface->GetHudwarpDepth();

	CMatSystemSurface__PopHudwarp(surface);

	if (nDepth == 1 && s_bGpuWarpActive)
	{
		HudwarpRender_QueueEnd();
		s_bGpuWarpActive = false;
	}
}

//-----------------------------------------------------------------------------
// Purpose: applies hudwarp_disable, makes the CPU tessellation coarse when it
//          does not distort, and hands the effective settings to the shader
//-----------------------------------------------------------------------------
void CMatSystemSurface::SetWarpSettings(CMatSystemSurface* surface, const HudwarpSettings_t* pSettings, int nScreenWidth, int nScreenHeight)
{
	const bool bDisabled = hudwarp_disable.GetInt() == 1;
	HudwarpSettings_t settings = *pSettings;

	if (bDisabled)
	{
		// No curvature, and no magnification beyond the screen.
		settings.m_flXWarp = 0.0f;
		settings.m_flYWarp = 0.0f;

		if (settings.m_flXScale > 1.0f)
			settings.m_flXScale = 1.0f;
		if (settings.m_flYScale > 1.0f)
			settings.m_flYScale = 1.0f;
	}

	// The engine reads the chop size from the convar inside this call.
	ConVar::CVValue_t& chopValue = g_pHudwarpChopSize->m_pParent->m_Value;
	const float flSavedChop = chopValue.m_fValue;
	const int nSavedChop = chopValue.m_nValue;

	if (hudwarp_use_gpu.GetInt() == 1 || bDisabled)
	{
		const unsigned int nLargest = static_cast<unsigned int>(std::max(nScreenWidth, nScreenHeight));
		const unsigned int nChop = std::clamp(nLargest, HUDWARP_COARSE_CHOP_MIN, HUDWARP_COARSE_CHOP_MAX);

		chopValue.m_fValue = static_cast<float>(nChop);
		chopValue.m_nValue = static_cast<int>(nChop);
	}

	CMatSystemSurface__ApplyHudwarpSettings(surface, &settings, nScreenWidth, nScreenHeight);

	chopValue.m_fValue = flSavedChop;
	chopValue.m_nValue = nSavedChop;

	// What the engine applied, with hudwarp_override taken into account.
	HudwarpRender_SetSettings(g_pHudwarpEngineSettings->m_Settings);
}

//-----------------------------------------------------------------------------
// Purpose: GPU warp: passes panel vertices through unwarped while the render
//          thread redirects into the overscanned warp target and applies the
//          projection scale and pixel-shader distortion. CPU warp with
//          hudwarp_disable: scaling only.
//
// The engine warps some primitives on the main thread while the panel paints
// (it passes the main-thread settings block) and the others when the queued
// draw executes, after the panel finished painting (it passes the render-side
// copy). Each case asks the state of its own thread; a vertex warped here
// and again by the shader would be warped twice.
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(HudwarpTransformVertex, "vguimatsurface.dll + 0x76F0 : 48 83 EC 48 F3 0F 10 51 18 0F 57 DB F3 0F 10 2D ?? ?? ?? ??",
	&s_pHudwarpTransformVertex, HudwarpVertexHook([](const float* pSettings, const float* pIn, float* pOut) -> uint32
{
	const bool bMainThreadBlock = pSettings == reinterpret_cast<const float*>(g_pHudwarpEngineSettings);
	const bool bToWarpTarget = bMainThreadBlock ? s_bGpuWarpActive : HudwarpRender_IsRedirecting();

	if (bToWarpTarget)
	{
		pOut[0] = pIn[0];
		pOut[1] = pIn[1];
		pOut[2] = pIn[2];
	}
	else if (s_bWarpDisabled)
	{
		const float flViewWidth = pSettings[HUDWARP_SETTINGS_SCREEN_WIDTH];
		const float flViewHeight = pSettings[HUDWARP_SETTINGS_SCREEN_HEIGHT];
		const float flXScale = pSettings[HUDWARP_SETTINGS_X_SCALE];
		const float flYScale = pSettings[HUDWARP_SETTINGS_Y_SCALE];

		pOut[0] = (pIn[0] - 0.5f * flViewWidth) * flXScale + 0.5f * flViewWidth;
		pOut[1] = (pIn[1] - 0.5f * flViewHeight) * flYScale + 0.5f * flViewHeight;
		pOut[2] = pIn[2];
	}
	else
	{
		return s_pHudwarpTransformVertex(pSettings, pIn, pOut);
	}

	uint32 nBits;
	memcpy(&nBits, &pIn[2], sizeof(nBits));
	return nBits;
	}), [] { return !IsDedicated(); });

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("vguimatsurface.dll", VHudwarpSurfaceBindings, [](CModule&)
{
	g_pHudwarpChopSize = g_VGuiMatSurfaceDll.Offset(0x155810).RCast<ConVar*>();
	g_pHudwarpEngineSettings = g_VGuiMatSurfaceDll.Offset(0x18CE90).RCast<const HudwarpEngineSettings_t*>();
	LogVarAdr("g_pHudwarpChopSize", g_pHudwarpChopSize);
	LogVarAdr("g_pHudwarpEngineSettings", g_pHudwarpEngineSettings);
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VHudwarpSurface_CMatSystemSurface__ApplyHudwarpSettings_Hook, "vguimatsurface.dll + 0xE210 : 48 83 EC 38 48 8B 05 ?? ?? ?? ?? 66 41 0F 6E C0 0F 5B C0", &CMatSystemSurface__ApplyHudwarpSettings, static_cast<void (*)(CMatSystemSurface*, const HudwarpSettings_t*, int, int)>(&CMatSystemSurface::SetWarpSettings), [] { return !IsDedicated(); });

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VHudwarpSurface_CMatSystemSurface__PushHudwarp_Hook, "vguimatsurface.dll + 0xE420 : FF 81 94 00 00 00 C3 CC CC CC CC CC CC CC CC CC", &CMatSystemSurface__PushHudwarp, static_cast<void (*)(CMatSystemSurface*)>(&CMatSystemSurface::EnableWarped), [] { return !IsDedicated(); });

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VHudwarpSurface_CMatSystemSurface__PopHudwarp_Hook, "vguimatsurface.dll + 0xE430 : 8B 81 94 00 00 00 85 C0 7E 08 FF C8 89 81 94 00 00 00 C3", &CMatSystemSurface__PopHudwarp, static_cast<void (*)(CMatSystemSurface*)>(&CMatSystemSurface::DisableWarped), [] { return !IsDedicated(); });

