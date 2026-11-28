//===========================================================================//
//
// Purpose: Native HUD vertex callers retain registers outside the Windows ABI.
//          Exercise the actual production bridge, not a C++ approximation.
//
//===========================================================================//
#include "rendering_tests.h"

#include "tier0/platform.h"
#include <cstdio>
#include <cstring>

using HudwarpVertexFn = uint32(*)(const float*, const float*, float*);
extern "C"
{
	uint32 HudwarpVertexBridge(const float*, const float*, float*);
	uint32 HudwarpVertexAbiClobber(const float*, const float*, float*);
	uint32 HudwarpVertexAbiProbe(HudwarpVertexFn, const float*, const float*, float*, uint32*);
	HudwarpVertexFn g_pHudwarpVertexBody = &HudwarpVertexAbiClobber;
}

int RunHudwarpVertexAbiTests()
{
	constexpr uint32 ALL_PRESERVED_GPRS = (1u << 6) - 1;
	const float settings[11] = {};
	const float input[3] = { 123.5f, -32.25f, 0.75f };
	float output[3] = {};
	uint32 expectedBits;
	std::memcpy(&expectedBits, &input[2], sizeof(expectedBits));
	uint32 returnedBits = 0;

	// Prove the probe detects the exact contract violation that ran the native
	// tessellation cursor past its allocation before the bridge was installed.
	const uint32 directLost = HudwarpVertexAbiProbe(&HudwarpVertexAbiClobber, settings, input, output, &returnedBits);
	if (directLost != ALL_PRESERVED_GPRS)
	{
		std::printf("FAIL HUD ABI probe: expected all six registers lost, mask=0x%x\n", directLost);
		return 1;
	}

	std::memset(output, 0, sizeof(output));
	returnedBits = 0;

	const uint32 bridgeLost = HudwarpVertexAbiProbe(&HudwarpVertexBridge, settings, input, output, &returnedBits);
	if (bridgeLost != 0 || returnedBits != expectedBits || std::memcmp(output, input, sizeof(input)) != 0)
	{
		std::printf("FAIL HUD vertex bridge: lost=0x%x return=0x%x expected=0x%x output=(%g,%g,%g)\n",
			bridgeLost, returnedBits, expectedBits, output[0], output[1], output[2]);
		return 1;
	}

	std::printf("PASS HUD vertex ABI: direct lost=0x%x, bridge lost=0x%x; return bits and vertices preserved\n", directLost, bridgeLost);
	return 0;
}
