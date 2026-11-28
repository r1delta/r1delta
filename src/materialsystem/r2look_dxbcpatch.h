//=============================================================================//
//
// Purpose: DXBC pixel shader rewriter (r2port_sso, r2port_lm_bicubic).
//          Origin: R1Delta engine/r2port/ao/dxbc_patch.h, vendored unchanged.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"
#include <string>
#include <vector>

namespace dxbc {

struct PatchOptions {
    uint32 aoSlot = 31;
    float aoWeight = 0.5f;
    bool occlusionInput = false;   // t31 holds occlusion (1 - AO): so = 1 - aoWeight * t31
    float constantFactor = -1.0f;  // >= 0: test aid, every patched env term is multiplied by this constant instead of reading t31
};

struct PatchReport {
    uint32 cubeSamples = 0;
    uint32 maxDeclaredTextureSlot = 0;
    uint32 positionRegister = 0;
    uint32 oldTempCount = 0;
    uint32 coordinateTemp = 0;
    uint32 aoTemp = 0;
    uint32 addedInstructionCount = 0;
    bool addedPositionSignature = false;
    bool addedPositionDeclaration = false;
    std::string error;
};

bool PatchDxbc(const std::vector<uint8>& input,
               std::vector<uint8>& output,
               PatchReport& report,
               const PatchOptions& options = PatchOptions{});

// r2port_lm_bicubic: stock LightmappedGeneric pixel shaders sample lightmapTexture_0 (t9/s9) and lightmapTexture_1
// (t10/s10) with one implicit-LOD `sample` each at the same coordinate (a centroid input). PatchLightmapBicubic replaces
// each of the two samples with the SDK 2013 / Godot bicubic B-spline filter (four weighted bilinear taps, explicit LOD 0
// since both textures have a single mip) and keeps sampler and resource bindings. The texture size comes from `resinfo`
// on t9. No resource, signature or reflection changes are needed.
struct LightmapBicubicReport {
    uint32 texturesPatched = 0;      // 1 or 2 (t9 and t10)
    uint32 oldTempCount = 0;
    uint32 addedTemps = 0;
    int32 addedInstructionCount = 0; // net, after removing the original samples
    std::string error;
};

bool PatchLightmapBicubic(const std::vector<uint8>& input,
                          std::vector<uint8>& output,
                          LightmapBicubicReport& report);

bool RecomputeChecksum(std::vector<uint8>& dxbc, std::string& error);
bool VerifyChecksum(const std::vector<uint8>& dxbc);

} // namespace dxbc
