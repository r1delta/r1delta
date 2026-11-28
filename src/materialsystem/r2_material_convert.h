// Origin: C:\Users\r3muxd\tmp\r2port\r2tex. R2 texture conversion library bundled with r1delta under GPL-3.0.
// Materialsystem-owned R2-to-Source conversion; package API: rtech/pakfile.h.
#pragma once

#include "tier0/platform.h"
#include <string>
#include <string_view>
#include <vector>

namespace r2tex {

enum class TextureTransform : uint8 {
    none,
    maskRg,
    maskRgInv,
    // Albedo of an opaque material with its alpha forced to 255 (R2 stores non-opacity data in albedo alpha).
    opaqueAlpha,
    // Albedo (guid) with its alpha multiplied by the R2 opacity map (slot 13, second guid in the synthetic name
    // r2tex/opamerge/<albedo guid>_<opacity guid>); RGBA8 output.
    opacityMerge,
    // Normal map (slots 1/24) re-encoded from R2 slopes to R1 unit-normal DXT1 (synthetic name r2tex/nrm/<texture name>).
    normalRgb,
    // Emitter glow weight ramp (RGBA8 256x4, RGB white, alpha = glow weight c(a) = clamp((160 - a) / 109) for the texel a, a = R2 vertex alpha;
    // synthetic name r2tex/glow/<emissive mask texture name>). bspdown rule 24 writes a vertex's texture coordinate as ((a + 0.5) / 256, 0.5)
    // so the interpolated coordinate reproduces R2's per-pixel function of the interpolated vertex alpha. The source texture is not decoded.
    glowRamp,
    // Specular F0 (slot 3 / 26, RGB) with the gloss of the same material (slot 2 / 25) in alpha: DXT5, synthetic name
    // r2tex/specgloss/<spc guid>_<gls guid> (opt-in env token R2TEX_ENV=gloss, see r2_material_convert.cpp EnvTokens).
    specGloss,
    // Albedo with its alpha cleared, DXT5 (synthetic name r2tex/clear/<texture name>): the transparent layer of a blend-to-transparent
    // layer overlay drawn as an R1 two-layer material (r2_material_convert.cpp, layerFade).
    clearAlpha,
    // Uber AO/cavity carrier (opt-in, MaterialOptions::uberPack): linear BGRA8888, synthetic names r2tex/pbr/<ao>_<cavity> (single layer:
    // R 255, G AO, B cavity, A 255) and r2tex/pbrl/<mask>_<ao>_<cavity>_k<ramp> (layered: R, G = layer blend range, B cavity, A AO); see r2_material_convert.cpp.
    uberPack
};

enum class LayerMode : uint8 {
    current,      // default: same output as maskRg (layer mask -> R1 blend range of the R2 layer blend ramp)
    layersOff,
    maskRg,
    maskRgInv,
    redOnly       // legacy mapping: slot 22 passed through unexpanded (red only)
};

struct TextureRef {
    uint64 guid = 0;
    std::string name;
    uint32 slot = 0;
    TextureTransform transform = TextureTransform::none;
};

struct Material {
    std::string name;
    std::string vmt;
    std::vector<TextureRef> textures;
    bool usesLayers = false;
    // Blend-to-transparent overlay (r2_material_convert.cpp, fadeOverlay): its layer mask (slot 22) and c_layerBlendRamp * 1000; guid 0 = not an
    // overlay. A converted model draws it with VertexLitGeneric and $vertexalpha, so the model converter writes the opacity
    // 1 - saturate((k + 1) a - k (1 - m)) into the vertex alpha (m = mask red at the vertex UV, DecodeMaskPlane).
    uint64 fadeMaskGuid = 0;
    uint32 fadeRampMilli = 0;
};

// Texture header facts of every R2 texture in the index (analysis).
struct TextureInfo {
    std::string name;
    uint32 width = 0, height = 0, format = 0, mips = 0;
};
bool ListTextureInfo(std::vector<TextureInfo>& out, std::string* error = nullptr);

struct MaterialOptions {
    LayerMode layerMode = LayerMode::current;
    // The caller serves this material to a converted model (r2m/ prefix) and re-labels its shader VertexLitGeneric.
    bool forModel = false;
    // AO (slot 11) and cavity (slot 12) may be packed into synthetic r2tex/pbr
    // or r2tex/pbrl textures, named by $detailColor/$blendModulateTexture with
    // the $treesway 7701 marker. Only a selected shader pack that understands
    // those carriers may request them; native shaders must not receive them.
    bool uberPack = false;
};
struct TextureOptions {
    // Preserve source BC7 blocks in VTF 7.5 format 67. Disabled by default;
    // R1 texture creation and sampling still require runtime validation.
    bool bc7Passthrough = false;
    // Preserve source BC6H blocks in VTF 7.5 format 66. Disabled by default;
    // R1 texture creation and sampling still require runtime validation.
    bool bc6hPassthrough = false;
};


bool ConvertTexture(uint64 guid, std::vector<uint8>& vtf,
                    std::string* error = nullptr);
bool ConvertTexture(std::string_view name, std::vector<uint8>& vtf,
                    std::string* error = nullptr);
bool ConvertTexture(uint64 guid, std::vector<uint8>& vtf,
                    const TextureOptions& options, std::string* error = nullptr);
bool ConvertTexture(std::string_view name, std::vector<uint8>& vtf,
                    const TextureOptions& options, std::string* error = nullptr);
bool ConvertTexture(const TextureRef& texture, std::vector<uint8>& vtf,
                    std::string* error = nullptr);
bool ConvertTexture(const TextureRef& texture, std::vector<uint8>& vtf,
                    const TextureOptions& options, std::string* error = nullptr);

// Red channel of an R2 texture (an overlay's layer mask), decoded at the largest mip whose sides do not exceed maxSize.
bool DecodeMaskPlane(uint64 guid, uint32 maxSize, std::vector<uint8>& plane, uint32& width,
                     uint32& height, std::string* error = nullptr);

// Existing materials use current layer mapping unless a mode is explicitly selected.
// maskRg/maskRgInv change slot 22 to a uniquely named RGBA8 mask texture (maskRg: r2tex/layer_masks/<guid>_k<ramp * 1000>, R = G - low =
// high - G of the R2 layer blend ramp, see r2_material_convert.cpp layerBlendHalfWidth; maskRgInv: R = G = 255 - mask).
bool ConvertMaterial(std::string_view name, Material& material,
                    const MaterialOptions& options, std::string* error = nullptr);

// Resolves a world material first, then model/UI variants (_fix, _skn, _gen).
bool ConvertMaterial(std::string_view name, Material& material,
                     std::string* error = nullptr);

// RTech package family holding the asset a conversion request resolves to. False when the name does not
// resolve; the request then misses or is cheap. Safe from any thread after rtech::Open.
bool FamilyOfMaterial(std::string_view name, uint32& family);
// Accepts the synthetic names ConvertMaterial emits (r2tex/opaque/, r2tex/opamerge/, r2tex/layer_masks/, r2tex/nrm/, r2tex/glow/).
bool FamilyOfTexture(std::string_view name, uint32& family);
// Textures converted from their permanent mips only because the starpak holding their streamed mips is not on disk (a smaller
// but valid texture: width, height and mip count shrink with the dropped levels). Distinct textures so far and the distinct
// starpak file names that were not found; `textures` is 0 for a complete install.
void GetLowResTextureStats(uint64& textures, std::vector<std::string>& missingStarpaks);
// Low-res conversions the calling thread has made so far (a converted VMT/VTF whose count grew used a low-res texture).
uint64 ThreadLowResConversions();
// Env tokens (R2TEX_ENV) change converted VMTs and textures: the suffix the provider appends to its converted-cache directory name
// ("" while R2TEX_ENV is unset, so existing caches stay valid; otherwise "-env1-<tokens>").
const char* EnvCacheTag();


} // namespace r2tex
