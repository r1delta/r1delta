//========= Copyright Valve Corporation, All rights reserved. ============//
// Purpose: World-light probe availability and the renderer's neutral fallback.
#ifndef ENGINE_GL_RMAIN_H
#define ENGINE_GL_RMAIN_H

#include "tier0/platform.h"
#include <cstring>

namespace WorldLight
{
// Mod_LoadLightProbes +0xE1431 writes this pointer; R_LightForPoint
// +0x19A8DF dereferences it. Kept engine-free for hostile-state tests.
constexpr size_t kBrushProbeTableOffset = 0x178;

inline bool WorldLightProbesUnavailable(const void* const pWorldBrush) noexcept
{
	if (!pWorldBrush)
		return true;
	const void* pProbes = nullptr;
	memcpy(&pProbes, static_cast<const uint8*>(pWorldBrush) + kBrushProbeTableOffset, sizeof(pProbes));
	return pProbes == nullptr;
}

inline float* WriteDefaultWhite(float* const pOut) noexcept
{
	if (pOut)
	{
		pOut[0] = 1.0f;
		pOut[1] = 1.0f;
		pOut[2] = 1.0f;
	}
	return pOut;
}
}

#endif // ENGINE_GL_RMAIN_H
