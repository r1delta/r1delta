//========= Copyright Valve Corporation, All rights reserved. ============//
// Purpose: Native renderer world-light lookup safety.
#include "core/stdafx.h"
#include "engine/gl_rmain.h"
#include <atomic>

// R_LightForPoint is a global renderer entry, not a C++ instance method.
// Its first argument is the sample origin, not an object receiver.
static const void* const* s_ppWorldLightBrush;

ON_DLL_LOAD("engine.dll", WorldLightBindings, [](CModule& module)
{
	s_ppWorldLightBrush = module.Offset(0x6D8C00).RCast<const void* const*>();
});

DECLARE_HOOK(R_LightForPoint, "engine.dll + 0x19A880 : 48 8B C4 48 89 58 08 48 89 70 10 57 48 81 EC B0 00 00 00",
	[](auto& hook, const float* pOrigin, int64 nPass, uint8 nFlag, float flScale,
		const float* pMultiplier, const float* pOverrideColor, char bByteFlag, float* pOut) -> float*
{
	const void* const pWorldBrush = s_ppWorldLightBrush ? *s_ppWorldLightBrush : nullptr;
	if (!WorldLight::WorldLightProbesUnavailable(pWorldBrush))
		return hook.Original(pOrigin, nPass, nFlag, flScale, pMultiplier, pOverrideColor, bByteFlag, pOut);

	static std::atomic<int> s_nBudget{ 8 };
	static std::atomic<unsigned> s_nHits{ 0 };
	const unsigned nHit = s_nHits.fetch_add(1, std::memory_order_relaxed) + 1;
	if (s_nBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
		DevWarning(eDLL_T::ENGINE,
			"R1Delta: R_LightForPoint called without world light probes (worldbrush=%p, hit #%u); returning white\n",
			pWorldBrush, nHit);
	return WorldLight::WriteDefaultWhite(pOut);
});
