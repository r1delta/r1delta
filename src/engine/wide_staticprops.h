//=============================================================================//
//
// Purpose: R1Delta 32-bit-wide per-instance static prop renderer & collision
//          subsystem (loads maps/<map>.wprops sidecars for maps > 40,960 props).
//
//=============================================================================//
#ifndef WIDE_STATICPROPS_H
#define WIDE_STATICPROPS_H

#include "tier0/platform.h"

// Rescale fade distance squared on all loaded wide static props when
// r2port_prop_fade_scale changes live.
void WideStaticProps_RescaleFade(float flRatioSq);

// Returns true when the current level loaded a maps/<map>.wprops sidecar.
bool WideStaticProps_IsLoaded();

// Count of wide static props loaded for the current level (0 if none).
uint32 WideStaticProps_GetPropCount();

struct WideStaticShadowModelBatch_t
{
	const void* pStudioHdr;
	const void* pHwData;
	int nLod;
	uint8 nSkin;
	const float* pMatrices; // nInstanceCount * 12 floats (3x4 row-major modelToWorld)
	uint32 nInstanceCount;
};

using WideStaticShadowCallback_t = void(*)(void* pUser, void* pStudioRender, const WideStaticShadowModelBatch_t& batch);

// Enumerates all shadow-casting wide static props with bounding radius >= flMinRadius
// inside [clipMins, clipMaxs] (if non-null), grouped by (model, skin) for one-time
// whole-map static sun shadow baking.
bool WideStaticProps_EnumerateShadowCasters(
	float flMinRadius,
	const float* pClipMins,
	const float* pClipMaxs,
	WideStaticShadowCallback_t pfnCallback,
	void* pUser);

#endif // WIDE_STATICPROPS_H
