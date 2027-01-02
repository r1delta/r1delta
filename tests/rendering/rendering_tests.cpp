//===========================================================================//
//
// Purpose: Engine-free region-cull and native HUD vertex ABI tests.
//          Exits nonzero when any check fails.
//
//===========================================================================//
#include "rendering_tests.h"

#include <cstdio>

int main()
{
	const int nRegionCull = RunRegionCullTests();
	const int nEntGlow = RunEntGlowPolicyTests();
	const int nPropDraw = RunR2LookPropDrawTests();
	const int nModelSequenceOrder = RunModelSequenceOrderTests();
	const int nHudwarpVertexAbi = RunHudwarpVertexAbiTests();
	const int nTextureFormat = RunGfxTextureFormatTests();
	const int nWideStaticProps = RunWideStaticPropsTests();

	if (nRegionCull != 0 || nEntGlow != 0 || nPropDraw != 0 || nModelSequenceOrder != 0 ||
		nHudwarpVertexAbi != 0 || nTextureFormat != 0 || nWideStaticProps != 0)
	{
		std::printf("rendering tests failed\n");
		return 1;
	}

	std::printf("All rendering tests passed\n");
	return 0;
}
