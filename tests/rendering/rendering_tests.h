#ifndef RENDERING_TESTS_H
#define RENDERING_TESTS_H

// Differential test of the region-cull core against the oracle reconstruction.
// Prints one line per check; returns 0 when everything matched.
int RunRegionCullTests();

// Native register preservation across the production HUD vertex bridge.
int RunHudwarpVertexAbiTests();

// CEntGlowEffect fallback material classification and replacement policy.
int RunEntGlowPolicyTests();

// Static prop draw request bounds guard. Returns 0 on success.
int RunR2LookPropDrawTests();

// Network sequence IDs and local lookup aliases across included models.
int RunModelSequenceOrderTests();

// Native sRGB format conversion and the following 64-bit texture-pool load.
int RunGfxTextureFormatTests();

// 32-bit-wide static prop binary parser, culling, gather and solid BVH tests.
int RunWideStaticPropsTests();

#endif // RENDERING_TESTS_H
