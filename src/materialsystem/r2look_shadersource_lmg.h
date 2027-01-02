//=============================================================================//
//
// Purpose: LightmappedGeneric pixel shader replica ("uber"): reproduces the
//          stock lightmappedgeneric_ps50 records of the Titanfall 1 shader
//          file (VPK CRC32 0x58BA47A2, which TFO loads unchanged) in neutral
//          mode and adds the Titanfall 2 lighting terms behind R2_T_* macros.
//          See r2look_shaderoverride.cpp and docs/re/r2look.md.
//
// Origin: R1Delta engine/r2port/shaders/r2_shader_source_lmg.h (generated from
// shaderlab/uber/hlsl by tools/hlsl2hdr.py); the R2_DETAIL path (per-layer detail colours, statics 5 / 6) is new, see docs/re/r2look.md.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_SHADERSOURCE_LMG_H
#define MATERIALSYSTEM_R2LOOK_SHADERSOURCE_LMG_H

inline constexpr const char s_szUberLmgSource[] =
    R"HLSL(
// R2_PS_DYNAMIC 12 8
// R2 port, R1 LightmappedGeneric pixel-shader replacement ("uber"). One source, feature macros chosen per material by the
// draw-state hook. Everything marked "stock" was reconstructed from the behaviour of the stock ps50 records (resource
// bindings and constants read through reflection) and is proven against the stock records by tools/uberdiff (all 12
// dynamic variants, relative difference below 2e-4). R2 terms exist only behind the R2_T_* macros and are absent in
// neutral mode.
// Dynamic index = R2_LIGHTS + 2 * (R2_SHADOW + 3 * R2_FOGB) like the stock file (hardware lights, shadow mode 0/1/2
// = baked only / one cascade / blended cascades, fog flavour).
//
// Material inputs (VMT): $basetexture t0, $bumpmap t1, $reflectionTint t2 (rgb F0, a gloss: the stock shader reads a for
// its mip / lobe exponent / fresnel weight too), $envmap t5 (R2_ENV), AO (g) and cavity (r) packed in $detailColor t4
// (single layer) or AO (a) and cavity (b) in $blendModulateTexture t15 (layers) when R2_T_PACK. Two-layer materials add $baseTexture2 t11,
// $bumpmap2 t12, $reflectionTint2 t13, $blendModulateTexture t15 (r, g = stock blend range).
#ifndef R2_SPEC_SRGB
#define R2_SPEC_SRGB 0   // 0: F0 = the sampled (sRGB-decoded) _spc like R2, which reads the sRGB flagged texture through an sRGB view; 1 re-encodes to the stored byte
#endif
#ifndef R2_STATIC
#define R2_STATIC 0
#endif
// static combos: 0 single layer, 1 single layer + TEXCOORD1.xy (detail UV), 2 two layers (TEXCOORD3.w = vertex blend),
// 3 two layers + TEXCOORD1.xy (detail UV), 4 two layers + TEXCOORD1.xy + detail normals (t3 / t4 at the detail UV),
// 5 / 6 two layers + detail colours + a $blendLayer2Transform (TEXCOORD1 is a float4: xy detail UV, zw layer-2 UV; stock statics
// v30 = 1 / 2: 6 samples the blend mask at the layer-2 UV, 5 at the base UV; R2_DETAIL only),
// 7 two layers + $blendLayer2Transform WITHOUT detail colours (LMG VS static 62: TEXCOORD1 is a float2 = layer-2 UV).
#if R2_STATIC == 1
#define R2_TC1 1
#define R2_L2 0
#define R2_DN 0
#define R2_L2UV 0
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#elif R2_STATIC == 2
#define R2_TC1 0
#define R2_L2 1
#define R2_DN 0
#define R2_L2UV 0
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#elif R2_STATIC == 3
#define R2_TC1 1
#define R2_L2 1
#define R2_DN 0
#define R2_L2UV 0
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#elif R2_STATIC == 4
#define R2_TC1 1
#define R2_L2 1
#define R2_DN 1
#define R2_L2UV 0
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#elif R2_STATIC == 5
#define R2_TC1 1
#define R2_L2 1
#define R2_DN 0
#define R2_L2UV 1
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#elif R2_STATIC == 6
#define R2_TC1 1
#define R2_L2 1
#define R2_DN 0
#define R2_L2UV 1
#define R2_L2UV_XY 0
#define R2_MASK_L2 1
#elif R2_STATIC == 7
#define R2_TC1 1
#define R2_L2 1
#define R2_DN 0
#define R2_L2UV 0
#define R2_L2UV_XY 1
#define R2_MASK_L2 0
#else
#define R2_TC1 0
#define R2_L2 0
#define R2_DN 0
#define R2_L2UV 0
#define R2_L2UV_XY 0
#define R2_MASK_L2 0
#endif
// r2look_shaderoverride.cpp): the VMT's $detailColor (t4, R1 base layer) and $detailColor2 (t3, layer 2) are blended per layer at that
// layer's own UV times $detailScale x (base) / y (layer 2): R2_DETAIL_A / R2_DETAIL_B = 0 none, 1 mod2x (albedo * 2 * detail), 2 the
// Apex terrain overlay in sqrt(albedo) space. The stock detail path (one UV, one scale, 2^2.2 * detail) is not used.
#ifndef R2_DETAIL
#define R2_DETAIL 0
#endif
#ifndef R2_DETAIL_A
#define R2_DETAIL_A 0
#endif
#ifndef R2_DETAIL_B
#define R2_DETAIL_B 0
#endif
#ifndef R2_BUMP
#define R2_BUMP 1          // $bumpmap bound (0 = geometric normal only, no tan/bin vertex inputs)
#endif
#ifndef R2_SPEC
#define R2_SPEC 1          // $reflectionTint bound (0 = dielectric diffuse-only)
#endif
#ifndef R2_DETAIL_SINGLE
#define R2_DETAIL_SINGLE 0 // single-layer $detailColor (t4) mod2x at i.uvDetail
#endif
#ifndef R2_EMISSIVE
#define R2_EMISSIVE 0      // world emissive packed in $detailColor (t4) with HDR scale in cb0[1].z ($detailScale.x)
#endif
#ifndef R2_WATER
#define R2_WATER 0         // 0 none, 1 opaque/reflective water, 2 translucent depth-blend water (reads scene depth t30)
#endif
#ifndef R2_MASK_L2_S7
#define R2_MASK_L2_S7 0    // for static 7: 1 when $blendModulateUseLayer2 is set
#endif
// statics that no material of this variant selects are compiled as a stub:
// 5 / 6 exist with R2_DETAIL or R2_EMISSIVE (two-layer b2t with $detailColor emissive + $blendLayer2Transform);
// !R2_BUMP only uses static 0 / 1; R2_DETAIL_SINGLE only uses static 1.
#if R2_DETAIL
#define R2_STUB (R2_STATIC != 3 && R2_STATIC != 5 && R2_STATIC != 6)
#elif !R2_BUMP
#define R2_STUB (R2_STATIC >= 2)
#elif R2_DETAIL_SINGLE
#define R2_STUB (R2_STATIC != 1)
#elif R2_EMISSIVE
#define R2_STUB (R2_STATIC == 4)
#else
#define R2_STUB (R2_STATIC == 5 || R2_STATIC == 6)
#endif
#if R2_STUB
float4 PSMain() : SV_Target { return float4(1.0, 0.0, 1.0, 1.0); }
#else
#ifndef R2_ENV
#define R2_ENV 0   // 0 none, 1 $envmap, 2 $envmap with $envmapLightScale > 0 (the stock combo env bits)
#endif
#ifndef R2_ARR
#define R2_ARR 0   // stock shadow-array statics (render flags & 0x2000000): real-time lights read a variance shadow map array at t7
#endif
#ifndef R2_ATEST
#define R2_ATEST 0  // $alphatest (flags & 0x10): discard against cb0[6].w, alpha 1
#endif
// R2 terms (all off in neutral mode, which reproduces the stock shader):
//   R2_T_LOD   cube mip from roughness (rough * 6 + R2_CUBE_LOD_BIAS) instead of the stock shininess-derived mip
//   R2_T_FENV  analytic environment BRDF lerp(F0, max(F0, (1-rough)^2), (1-NdotV)^5) instead of the stock fresnel mix
//   R2_T_SO    R2 specular occlusion of the env term: env *= lerp(1, k, scale), k = saturate(luma(baked lightmap) + |baked dir| * luma(sky))
//   R2_T_GGX   GGX lobes for sun, real-time and hardware lights and the baked-direction highlight
//   R2_T_PACK  AO and cavity from the packed carrier (single layer: $detailColor t4 .g = AO, .r = cavity; layers: blend texture .a = AO, .b = cavity)
#ifndef R2_NEUTRAL
#define R2_NEUTRAL 0
#endif
#if R2_NEUTRAL
#undef R2_T_LOD
#undef R2_T_FENV
#undef R2_T_SO
#undef R2_T_GGX
#undef R2_T_PACK
#endif
#ifndef R2_CUBE_LOD_BIAS
#define R2_CUBE_LOD_BIAS -2.0   // our probes are 64x64 (R2 256x256): R2 mip m is our mip m - 2
#endif
#ifndef R2_ENV_GAIN
#define R2_ENV_GAIN 0.25        // R2_T_FENV: gain on the R2 environment BRDF (0.25 is an empirical pick at the SUBSTATION wall: gain 1 / 0.5 / 0.2 / 0.08 give wall/crates 0.578 / 0.508 / 0.456 / 0.432, stock 0.474, R2 0.339; the remaining gap to R2 is diffuse, not env) (the VMT $envmapTint is the converter's calibration of the stock term and is not used)
#endif
#ifndef R2_GLOSS_POW
#define R2_GLOSS_POW 2          // t2.a carries gloss^R2_GLOSS_POW (2: the packer stores gloss^2 because the stock fresnel weight is t2.a * f(NV); 1 = linear gloss)
#endif
#ifndef R2_SO_SCALE
#define R2_SO_SCALE 1.0         // R2_T_SO strength when the material has no $envmapLightScale
#endif
// R2_ROUGH_FORCE <value>: test aid, defining it replaces the roughness of every pixel
#ifndef R2_LIGHTS
#define R2_LIGHTS 0
#endif
#ifndef R2_SHADOW
#define R2_SHADOW 0
#endif
#ifndef R2_FOGB
#define R2_FOGB 0
#endif
#ifndef R2_MARK
#define R2_MARK 0
#endif
#ifndef R2_DEBUG
#define R2_DEBUG 0
#endif

cbuffer CBufLightmappedStatic : register(b0) { float4 cb0[21]; };
cbuffer CBufCommonPerCamera : register(b2) { float4 cb2[28]; };
cbuffer CBufModelInstance : register(b3) { float4 cb3[9]; };
cbuffer CBufR2StaticSunShadow : register(b5)
{
    float4 c_staticShadowRow0;
    float4 c_staticShadowRow1;
    float4 c_staticShadowRow2;
    float4 c_staticShadowParams; // x = invRes, y = normalBias (world units), z = zBias, w = enabled (0/1)
};

struct Light { float3 color; int shadowIndex; float4 pos; float4 spot; float4 att; float4 axisX; float4 axisY; };
struct TonemapElement { float c_lightScale; uint c_historyPos; float c_hist[10]; };
StructuredBuffer<TonemapElement> tonemapGlobals : register(t16);
StructuredBuffer<Light> g_lights : register(t18);
Texture2D<uint4> g_rtl : register(t20);

Texture2D<float4> baseTexture : register(t0);
#if R2_BUMP
Texture2D<float4> bumpTexture : register(t1);
#endif
#if R2_SPEC
Texture2D<float4> reflectionTintTexture : register(t2);
#endif
#if (R2_T_PACK && !R2_DN && !R2_L2) || R2_DETAIL_SINGLE || R2_EMISSIVE
Texture2D<float4> detailSlot4Texture : register(t4);
#endif
#if R2_L2
Texture2D<float4> baseTexture2 : register(t11);
#if R2_BUMP
Texture2D<float4> bumpTexture2 : register(t12);
#endif
#if R2_SPEC
Texture2D<float4> reflectionTintTexture2 : register(t13);
#endif
Texture2D<float4> blendTexture : register(t15);
#endif
#if R2_DN
Texture2D<float4> detailNormalTexture : register(t3);
Texture2D<float4> detailNormalTexture2 : register(t4);
#endif
#if R2_DETAIL && R2_L2
Texture2D<float4> detailColorTexture : register(t4);    // $detailColor: the R1 base layer's detail
Texture2D<float4> detailColorTexture2 : register(t3);   // $detailColor2: layer 2's detail
#endif
Texture2D<float> staticSunShadow : register(t29);
#if R2_WATER == 2
Texture2D<float> waterSceneDepth : register(t30);
#endif
#if R2_ENV
TextureCube<float4> envTexture : register(t5);
SamplerState envSampler : register(s5);
#endif
#if R2_ARR
Texture2DArray<float4> lightShadowMaps : register(t7);
SamplerState lightShadowSampler : register(s7);
#endif
Texture2D<float4> csmAtlas : register(t6);
Texture2D<float4> cloudMask : register(t8);
Texture2D<float4> lightmap0 : register(t9);
Texture2D<float4> lightmap1 : register(t10);
SamplerState baseSampler : register(s0);
#if R2_BUMP
SamplerState bumpSampler : register(s1);
#endif
#if R2_SPEC
SamplerState reflectionTintSampler : register(s2);
#endif
#if (R2_T_PACK && !R2_DN && !R2_L2) || R2_DETAIL_SINGLE || R2_EMISSIVE
SamplerState detailSlot4Sampler : register(s4);
#endif
#if R2_L2
SamplerState baseSampler2 : register(s11);
#if R2_BUMP
SamplerState bumpSampler2 : register(s12);
#endif
#if R2_SPEC
SamplerState reflectionTintSampler2 : register(s13);
#endif
SamplerState blendSampler : register(s15);
#endif
#if R2_DN
SamplerState detailSampler : register(s3);
SamplerState detailSampler2 : register(s4);
#endif
#if R2_DETAIL && R2_L2
SamplerState detailSampler : register(s4);
SamplerState detailSampler2 : register(s3);
#endif
SamplerComparisonState csmSampler : register(s6);
SamplerState cloudSampler : register(s8);
SamplerState lightmap0Sampler : register(s9);
SamplerState lightmap1Sampler : register(s10);

struct PSIn
{
    centroid float4 uv : TEXCOORD0;      // xy base, zw lightmap
#if R2_L2UV
    centroid float4 uvDetail : TEXCOORD1; // xy detail UV (stock: base UV * $detailScale, not used), zw layer-2 UV ($blendLayer2Transform of the mesh UV)
#elif R2_TC1
    centroid float2 uvDetail : TEXCOORD1; // detail UV (statics 1/3/4) or layer-2 UV (static 7)
#endif
    centroid float3 pos : TEXCOORD2;     // camera-relative position
#if R2_L2
    centroid float4 nrm : TEXCOORD3;     // w = vertex blend
#else
    centroid float3 nrm : TEXCOORD3;
#endif
#if R2_BUMP
    centroid float3 tan : TEXCOORD4;
    centroid float3 bin : TEXCOORD5;
#endif
    float4 color : COLOR0;
};

float StaticSunShadow(float3 worldPos, float3 geoN)
{
    if (c_staticShadowParams.w < 0.5)
        return 1.0;
    const float3 wp = worldPos + geoN * c_staticShadowParams.y;
    const float u = dot(wp, c_staticShadowRow0.xyz) + c_staticShadowRow0.w;
    const float v = dot(wp, c_staticShadowRow1.xyz) + c_staticShadowRow1.w;
    const float z = dot(wp, c_staticShadowRow2.xyz) + c_staticShadowRow2.w;
    if (u <= 0.002 || u >= 0.998 || v <= 0.002 || v >= 0.998 || z <= 0.0 || z >= 1.0)
        return 1.0;
    uint sw = 0u, sh = 0u;
    staticSunShadow.GetDimensions(sw, sh);
    if (sw == 0u || sh == 0u)
        return 1.0;
    const float2 tc = float2(u, v) * float2(float(sw), float(sh)) - 0.5;
    const int2 baseTc = int2(floor(tc));
    const float2 f = tc - float2(baseTc);
    const int2 maxTc = int2(int(sw) - 1, int(sh) - 1);
    const float zCmp = z - c_staticShadowParams.z;
    const float s00 = (zCmp < staticSunShadow.Load(int3(clamp(baseTc + int2(0, 0), int2(0, 0), maxTc), 0))) ? 1.0 : 0.0;
    const float s10 = (zCmp < staticSunShadow.Load(int3(clamp(baseTc + int2(1, 0), int2(0, 0), maxTc), 0))) ? 1.0 : 0.0;
    const float s01 = (zCmp < staticSunShadow.Load(int3(clamp(baseTc + int2(0, 1), int2(0, 0), maxTc), 0))) ? 1.0 : 0.0;
    const float s11 = (zCmp < staticSunShadow.Load(int3(clamp(baseTc + int2(1, 1), int2(0, 0), maxTc), 0))) ? 1.0 : 0.0;
    return lerp(lerp(s00, s10, f.x), lerp(s01, s11, f.x), f.y);
}

float Pcf(float2 uv, float z)
{
    float a = csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(1, 1)).x + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(-1, 1)).x
            + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(1, -1)).x + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(-1, -1)).x;
    float b = csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(1, 0)).x + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(-1, 0)).x
            + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(0, -1)).x + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(0, 1)).x;
    return a * 0.0625 + b * 0.125 + csmAtlas.SampleCmpLevelZero(csmSampler, uv, z, int2(0, 0)).x * 0.25;
}

float Shadow(float3 cam, float baked)
{
    float3 p = cam.x * cb2[15].xyz + cb2[14].xyz;
    p = cam.y * cb2[16].xyz + p;
    p = cam.z * cb2[17].xyz + p;
#if R2_SHADOW == 0
    return baked;
#elif R2_SHADOW == 1
    float2 e = saturate(abs(p.xy) * cb2[16].w + cb2[17].w);
    float w = e.y * e.x;
    if (w != 0.0) {
        float s = Pcf(p.xy * cb2[20].xy + cb2[20].zw, p.z);
        baked = baked + w * (s - baked);
    }
    return baked;
#else
    float4 q = p.xyxy * cb2[18] + cb2[19];
    float2 c0 = saturate(abs(p.xy) * cb2[16].w + cb2[17].w);
    float4 c1 = saturate(abs(q) * cb2[16].w + cb2[17].w);
    float3 m = float3(c0.y * c0.x, c1.y * c1.x, c1.w * c1.z);
    float3 f = (m > 0.0) ? 1.0 : 0.0;
    f.y = f.y - f.y * f.x;
    float s01 = f.y + f.x;
    f.z = f.z - f.z * s01;
    float wsel = dot(m, f);
    float2 uv0 = p.xy * cb2[20].xy + cb2[20].zw;
    float4 a12 = q * cb2[21] + cb2[22];
    float2 uv = uv0 * f.x + f.y * a12.xy + a12.zw * f.z;
    float shadowA = Pcf(uv, p.z);
    if (wsel < s01) {
        float2 uv2 = f.y * a12.zw + a12.xy * f.x;
        baked = Pcf(uv2, p.z);
    }
    return baked + wsel * (shadowA - baked);
#endif
}

float SpecLobe(float nh, float ndl, float ndv, float rough, float expo)
{
#if R2_T_GGX
    // GGX shape normalised to a peak of 1 (the stock lobe is a peak-1 pow), dimmed with roughness
    float a = rough * rough;
    float a2 = a * a;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    return (a2 * a2) / (d * d) * (1.0 - 0.75 * rough);
#else
    return pow(nh, expo);
#endif
}

void AddLight(uint index, bool shadowed, float3 N, float3 V, float3 worldPos, float rough, float expo, float ndv, inout float3 diff, inout float3 spec)
{
    Light L = g_lights[index];
    float w2 = L.pos.w * L.pos.w;
    float3 toL = L.pos.xyz - worldPos * L.pos.w;
    float d2 = min(max(w2, dot(toL, toL)), 1.0);
    float invd = rsqrt(d2);
    float den = 1.0 + d2 * (invd * L.att.y + L.att.z);
    float c = saturate(dot(L.spot.xyz, toL) * invd + L.spot.w);
    c = c + L.att.x * (c * c - c);
    float wgt = den * c;
    if (wgt != 0.0) {
#if R2_ARR
        if (shadowed && L.shadowIndex < 4096) {   // one-sided Chebyshev on the variance shadow map of this light
            const float rd = rcp(dot(L.spot.xyz, toL));
            const float2 uv = float2(dot(L.axisX.xyz, toL) * rd + 0.5, dot(L.axisY.xyz, toL) * rd + 0.5);
            const float2 m = lightShadowMaps.SampleLevel(lightShadowSampler, float3(uv, float(L.shadowIndex)), 0).xy;
            const float var = max(w2 * cb2[23].y, m.y - m.x * m.x);
            const float dd = max(d2 * invd - m.x, 0.0);
            wgt *= var / (dd * dd + var);
        }
#endif
        float ndl = saturate(invd * dot(N, toL));
        diff += wgt * ndl * L.color;
        float3 h = toL * invd - V;
        float nh = saturate(dot(N, h) * rsqrt(dot(h, h)));
        spec += wgt * ndl * SpecLobe(nh, ndl, ndv, rough, expo) * L.color;
    }
}

#if R2_DETAIL && R2_L2
// Apex detail on one layer's albedo (linear, sampled through the sRGB view). The engine reads $detailColor / $detailColor2 through
// an sRGB view whatever the VTF flags say (the stock detail statics multiply by 2^2.2, so a 128 grey texel is 1; measured on the
// converter's single-layer detail textures, docs/re/r2look.md "Detail layers"), while the converter stores the Apex bytes: the
// sampled value is encoded back to the stored byte, minus 1/255 like the Apex shaders. mode 1 = albedo * d * 2 (the rock model
// shaders), mode 2 = the terrain shaders' overlay of sqrt(albedo) with d, squared (both recovered from the Apex DXBC).
float3 DetailBlend(float3 albedo, float3 dLinear, int mode)
{
    const float3 d = saturate((dLinear <= 0.0031308 ? dLinear * 12.92 : 1.055 * pow(max(dLinear, 1e-6), 1.0 / 2.4) - 0.055) - 0.001961);
    if (mode == 1)
        return albedo * d * 2.0;
    if (mode == 2)
    {
        const float3 s = sqrt(albedo);
        const float3 r = (d < 0.5) ? 2.0 * d * s : 1.0 - 2.0 * (1.0 - d) * (1.0 - s);
        return r * r;
    }
    return albedo;
}
#endif

float4 PSMain(PSIn i
#if R2_DEBUG >= 6 || R2_WATER == 2
    , float4 sp : SV_Position
#endif
    ) : SV_Target
{
    float4 base = baseTexture.Sample(baseSampler, i.uv.xy);
#if R2_DETAIL_SINGLE && !R2_L2
    {
        // Stock R1 single-layer $detailColor (t4) is sampled through an sRGB view; 2^2.2 = 4.59479 makes sRGB 128 neutral.
        const float3 det = detailSlot4Texture.Sample(detailSlot4Sampler, i.uvDetail).rgb;
        base.rgb *= det * 4.594790;
    }
#endif
    float4 lm0 = lightmap0.Sample(lightmap0Sampler, i.uv.zw);
    const float4 lm1 = lightmap1.Sample(lightmap1Sampler, i.uv.zw);
    const float3 lmEnergy = lm0.rgb * (lm0.a * 3.984375 + 0.015625);
    const float3 lmDir = lm1.rgb * 2.007874 - 1.0;
    const float bakedSun = 1.0 - lm1.a;

#if R2_BUMP
#if R2_WATER && !R2_L2
    // Dual cross-scrolling water ripple normals driven by cb2[13].w (c_gameTime) so water shimmers organically.
    float3 nts;
    {
        const float wt = cb2[13].w;
        const float2 uvW1 = i.uv.xy + float2(0.014, -0.011) * wt;
        const float2 uvW2 = i.uv.xy * float2(0.67, 0.73) + float2(-0.009, 0.013) * wt + float2(0.37, 0.19);
        const float3 n1 = bumpTexture.Sample(bumpSampler, uvW1).xyz * cb0[9].yzw + cb0[10].xyz;
        const float3 n2 = bumpTexture.Sample(bumpSampler, uvW2).xyz * cb0[9].yzw + cb0[10].xyz;
        nts = float3((n1.xy + n2.xy) * 0.50, max(n1.z * n2.z, 0.55));
    }
#else
    float3 nts = bumpTexture.Sample(bumpSampler, i.uv.xy).xyz * cb0[9].yzw + cb0[10].xyz;
#endif
#else
    float3 nts = float3(0.0, 0.0, 1.0);
#endif
#if R2_SPEC
    float4 rt = reflectionTintTexture.Sample(reflectionTintSampler, i.uv.xy);
    float3 rtc = rt.x + cb0[3].w * (rt.xyz - rt.x);                       // stock: tint colour (lerp grey / colour)
    float3 f0 = rtc * cb0[2].xyz;
    float3 envTint = rtc * cb0[3].xyz;
    float envLambertian = cb0[8].w;
    float envLightScale = cb0[9].x;
    float specExp = cb0[2].w;
    float rtAlpha = rt.a;
    float fresnelAmount = cb0[10].w;
    float fresnelMax = cb0[11].x;
    float fresnelSharp = cb0[12].w;
#else
    float4 rt = float4(0.0, 0.0, 0.0, 0.0);
    float3 rtc = 0.0;
    float3 f0 = 0.0;
    float3 envTint = 0.0;
    float envLambertian = 0.0;
    float envLightScale = 0.0;
    float specExp = 1.0;
    float rtAlpha = 0.0;
    float fresnelAmount = 0.0;
    float fresnelMax = 0.0;
    float fresnelSharp = 0.0;
#endif
    float ao = 1.0, cav = 1.0;
#if R2_L2
    // layer blend: stock smoothstep over the range given by the blend texture's r / g and the vertex alpha (TEXCOORD3.w)
#if R2_L2UV
    const float2 uv2 = i.uvDetail.zw;   // $blendLayer2Transform applied by the vertex shader to the mesh UV
#elif R2_L2UV_XY
    const float2 uv2 = i.uvDetail.xy;   // static 7: $blendLayer2Transform without detail UV (LMG VS static 62)
#else
    const float2 uv2 = i.uv.xy;
#endif
#if R2_MASK_L2 || (R2_L2UV_XY && R2_MASK_L2_S7)
    const float4 bm = blendTexture.Sample(blendSampler, uv2);
#else
    const float4 bm = blendTexture.Sample(blendSampler, i.uv.xy);
#endif
    const float lo = max(bm.y - bm.x - 0.001, 0.0);
    const float hi = min(bm.x + bm.y + 0.001, 1.0);
)HLSL"
    R"HLSL(    const float sb = saturate(((1.0 - i.nrm.w) - lo) / (hi - lo));
    const float blend = sb * sb * (3.0 - 2.0 * sb);
#if R2_DETAIL
    {   // per layer: detail at the layer's own UV * $detailScale (x: R1 base layer, y: layer 2), then the layer blend
        float4 baseB = baseTexture2.Sample(baseSampler2, uv2);
        base.rgb = DetailBlend(base.rgb, detailColorTexture.Sample(detailSampler, i.uv.xy * cb0[1].z).rgb, R2_DETAIL_A);
        baseB.rgb = DetailBlend(baseB.rgb, detailColorTexture2.Sample(detailSampler2, uv2 * cb0[1].w).rgb, R2_DETAIL_B);
        base = lerp(base, baseB, blend);
    }
#else
    base = lerp(base, baseTexture2.Sample(baseSampler2, uv2), blend);
#endif
#if R2_BUMP
#if R2_WATER
    {
        // Dual cross-scrolling ripple normals on the water layer (layer 2 = R1 base2 = Apex layer 0)
        const float wt = cb2[13].w;
        const float2 uvW1 = uv2 + float2(0.012, -0.010) * wt;
        const float2 uvW2 = uv2 * float2(0.71, 0.67) + float2(-0.008, 0.011) * wt + float2(0.29, 0.43);
        const float3 n1 = bumpTexture2.Sample(bumpSampler2, uvW1).xyz * cb0[17].yzw + cb0[18].xyz;
        const float3 n2 = bumpTexture2.Sample(bumpSampler2, uvW2).xyz * cb0[17].yzw + cb0[18].xyz;
        const float3 nts2 = float3((n1.xy + n2.xy) * 0.50, max(n1.z * n2.z, 0.55));
        nts = lerp(nts, nts2, blend);
    }
#else
    nts = lerp(nts, bumpTexture2.Sample(bumpSampler2, uv2).xyz * cb0[17].yzw + cb0[18].xyz, blend);
#endif
#if R2_DN
    {   // detail normals (one per layer) at the detail UV, combined as in the stock shader
        float3 dn = detailNormalTexture.Sample(detailSampler, i.uvDetail).xyz * cb0[11].yzw + cb0[12].xyz;
        const float3 dn2 = detailNormalTexture2.Sample(detailSampler2, i.uvDetail).xyz * cb0[19].yzw + cb0[20].xyz;
        dn = lerp(dn, dn2, blend);
        nts = nts * dn.z + nts.z * dn;
        nts.z *= 0.5;   // stock: the combined normal's z is halved before the tangent basis (measured on static 9493)
    }
#endif
#endif
#if R2_SPEC
    const float4 rt2 = reflectionTintTexture2.Sample(reflectionTintSampler2, uv2);
    const float3 rtc2 = rt2.x + cb0[16].w * (rt2.xyz - rt2.x);
    rtc = lerp(rtc, rtc2, blend);
    f0 = lerp(f0, rtc2 * cb0[15].xyz, blend);
    envTint = lerp(envTint, rtc2 * cb0[16].xyz, blend);
    envLambertian = lerp(cb0[8].w, cb0[14].z, blend);
    envLightScale = lerp(cb0[9].x, cb0[17].x, blend);
    specExp = lerp(cb0[2].w, cb0[15].w, blend);
    rtAlpha = lerp(rt.a, rt2.a, blend);
    fresnelAmount = lerp(cb0[10].w, cb0[18].w, blend);
    fresnelMax = lerp(cb0[11].x, cb0[19].x, blend);
    fresnelSharp = lerp(cb0[12].w, cb0[20].w, blend);
#endif
#if R2_T_PACK
    ao = bm.w; cav = bm.z;   // DXT5 carrier: RGB = (mask, mask, cavity), A = AO
#endif
#elif R2_T_PACK
    {
        const float2 pkk = detailSlot4Texture.Sample(detailSlot4Sampler, i.uv.xy).rg;   // DXT1 (AO only: R = 255) or BC5 carrier: R = cavity, G = AO
        ao = pkk.y; cav = pkk.x;
    }
#endif
#if R2_SPEC
    const float expo = abs(min(1.0 / pow(cb0[4].z - cb0[4].w * rtAlpha, 2.0), -specExp));   // stock phong exponent
#else
    const float expo = 1.0;
#endif
    // R2 terms read gloss from the alpha of the reflection tint texture, F0 from its (stored, not sRGB-decoded) colour
#if R2_T_GGX || R2_T_LOD || R2_T_FENV || R2_WATER
    float3 f0R2 = rtc;
#if R2_SPEC_SRGB
    f0R2 = (f0R2 <= 0.0031308) ? f0R2 * 12.92 : 1.055 * pow(max(f0R2, 1e-6), 1.0 / 2.4) - 0.055;
#endif
    f0R2 *= cb0[2].xyz;
#ifdef R2_ROUGH_FORCE
    const float rough = max(R2_ROUGH_FORCE, 0.04);
#else
#if R2_GLOSS_POW == 2
    const float rough = max(1.0 - sqrt(rtAlpha), 0.04);
#else
    const float rough = max(1.0 - rtAlpha, 0.04);
#endif
#endif
#else
    const float rough = 0.5;
#endif
    const float3 pk = float3(rtAlpha, ao, cav);
#if R2_DEBUG == 6
    {   // 4 x 2 panels (1920 x 1080): pk, N, rt x 20, base / lightmap x 10, F0 x 100, expo / 1000, 1-dot(N,geo normal)
        const uint panel = uint(sp.x / 480.0) + 4u * uint(sp.y / 540.0);
#if R2_BUMP
        float3 nn = normalize(nts.x * i.tan + nts.y * i.bin + nts.z * i.nrm.xyz);
#else
        float3 nn = normalize(i.nrm.xyz);
#endif
        float3 v[8] = { pk, nn * 0.5 + 0.5, rt.rgb * 20.0, base.rgb, lmEnergy * 10.0, f0 * 100.0, expo.xxx / 1000.0, (1.0 - dot(nn, normalize(i.nrm.xyz))).xxx * 4.0 };
        return float4(v[min(panel, 7u)], 1.0);
    }
#endif
    float3 albedo = base.rgb * i.color.rgb;
    float alpha = base.a * i.color.a;
#if R2_ATEST
    clip(alpha - cb0[6].w);
    alpha = 1.0;
#endif

#if R2_BUMP
    float3 N = normalize(nts.x * i.tan + nts.y * i.bin + nts.z * i.nrm.xyz);
#else
    float3 N = normalize(i.nrm.xyz);
#endif
    float distSq = dot(i.pos, i.pos);
    float invDist = rsqrt(distSq);
    float3 V = i.pos * invDist;                 // camera -> pixel
    float3 worldPos = i.pos + cb2[0].xyz;
    const float ndvRaw = dot(N, -V);
    float ndv = saturate(ndvRaw);
    float fr = saturate(1.0 - 1.743447 * ndvRaw);
    fr *= fr;
    fr = fr * ((1.0 - fresnelSharp) + fresnelSharp * fr);

    // real-time light list (one texel of t20 per lightmap texel, up to four indices)
    uint2 rtlSize;
    g_rtl.GetDimensions(rtlSize.x, rtlSize.y);
    uint4 rtlIds = g_rtl.Load(int3(int2(float2(rtlSize) * i.uv.zw), 0));
    float3 diffRtl = 0.0, specRtl = 0.0;
    [loop] for (uint k = 0; k < 4; ++k) {
        uint idx = rtlIds[k];
        if (idx == 255)
            break;
        AddLight(idx + 32, true, N, V, worldPos, rough, expo, ndv, diffRtl, specRtl);
    }

    // sun with CSM + whole-map static sun shadow + cloud mask, lightmap, bumped sky weight
    const float staticVis = StaticSunShadow(worldPos, normalize(i.nrm.xyz));
    float shadow = Shadow(i.pos, min(bakedSun, staticVis));
    float2 cloudUv = i.pos.x * cb2[26].zw + cb2[26].xy;
    cloudUv = i.pos.y * cb2[27].xy + cloudUv;
    cloudUv = i.pos.z * cb2[27].zw + cloudUv;
    const float3 cloudVal = cloudMask.Sample(cloudSampler, cloudUv).xyz;
    float3 sunVis = shadow * cloudVal;
#if R2_WATER
    // Translucent water bypasses CSM and often has bakedSun=0 on its decal lightmap; use whole-map static sun visibility.
    const float3 waterSunVis = max(sunVis, StaticSunShadow(worldPos, float3(0.0, 0.0, 1.0)) * cloudVal);
#endif
    float ndg = dot(N, i.nrm.xyz);
    float ng2 = ndg * ndg;
    float lenSq = dot(lmDir, lmDir);
    float ndDir = dot(N, lmDir);
    float skyW = saturate((max(lenSq, ndDir) + ndDir) * 0.5 * sqrt(lenSq)) * (1.0 + lenSq * (ng2 - 1.0));
    float3 sun = sunVis * saturate(dot(N, cb2[13].xyz));
    float3 sunCol = sun * cb2[12].yzw;
    float3 hs = cb2[13].xyz - V;
    float sunNh = saturate(dot(N, hs) * rsqrt(dot(hs, hs)));
#if R2_T_GGX
    // Lift indoor bounce (where sky visibility skyW is low) and local-light energy to match Apex interiors,
    // while keeping sunlit outdoor crevices deep and punchy.
    const float indoorMask = 1.0 - smoothstep(0.15, 0.55, skyW);
    const float3 lmBounce = lmEnergy * lerp(1.10, 2.05, indoorMask);
    const float3 rtlDiff = diffRtl * 2.15;
    const float3 rtlSpec = specRtl * 1.85;
#else
    const float3 lmBounce = lmEnergy;
    const float3 rtlDiff = diffRtl;
    const float3 rtlSpec = specRtl;
#endif
    float3 specAcc = sunCol * SpecLobe(sunNh, saturate(dot(N, cb2[13].xyz)), ndv, rough, expo) + rtlSpec;

    float3 lmTerm = lmBounce * ng2 + skyW * cb2[11].xyz + sunCol;
    float3 diffAcc = cb0[7].xyz * lmTerm + rtlDiff;
#if R2_T_PACK
    // AO on the baked / sky / ambient part only (never on the sun or the real-time lights)
    diffAcc = cb0[7].xyz * (lmBounce * ng2 + skyW * cb2[11].xyz) * ao + cb0[7].xyz * sunCol + rtlDiff;
    diffAcc += cb0[8].xyz * ao;
#else
    diffAcc += cb0[8].xyz;
#endif
#if R2_T_GGX
    {   // highlight along the baked light direction (lightmap plane B)
        float lmLen = sqrt(lenSq);
        float3 ld = lmDir / max(lmLen, 1e-4);
        float3 hl = ld - V;
        float lmNh = saturate(dot(N, hl) * rsqrt(dot(hl, hl)));
        float lmNdl = saturate(dot(N, ld));
        specAcc += cb0[7].xyz * lmEnergy * saturate(lmLen) * lmNdl * SpecLobe(lmNh, lmNdl, ndv, rough, expo) * 0.5;
    }
#endif

#if R2_LIGHTS
    uint packed = asuint(cb3[8].w);
    [loop] while (packed != 0) {
        AddLight(packed & 127, false, N, V, worldPos, rough, expo, ndv, diffAcc, specAcc);
        packed >>= 8;
    }
#endif

    // specular: stock fresnel mix of the light-list specular
#if R2_WATER
    // Physical water Schlick Fresnel (F0 = max(f0R2, 0.02)): energy-conserved diffuse (1 - F) + crisp HdotV GGX sun sparkle.
    const float waterB = 1.0 - ndv;
    const float waterB2 = waterB * waterB;
    const float waterF5 = waterB2 * waterB2 * waterB;
    const float3 waterF0 = max(f0R2, float3(0.02, 0.02, 0.02));
    const float3 waterFresnel = waterF0 + (1.0 - waterF0) * waterF5;
    const float waterHdv = saturate(dot(normalize(hs), -V));
    const float waterHb = 1.0 - waterHdv;
    const float waterHb2 = waterHb * waterHb;
    const float3 waterSpecF = waterF0 + (1.0 - waterF0) * (waterHb2 * waterHb2 * waterHb);
    const float waterRough = min(max(rough * 0.45, 0.030), 0.050);
    const float waterA = waterRough * waterRough;
    const float waterA2 = waterA * waterA;
    const float waterD = sunNh * sunNh * (waterA2 - 1.0) + 1.0;
    const float waterSunSparkle = min(waterA2 / max(3.14159265 * waterD * waterD, 1e-4), 48.0) * saturate(dot(N, cb2[13].xyz));
#if R2_L2
    // On mud-to-water layered surfaces, apply water Fresnel/absorption only to the water fraction (blend).
    const float waterMask = blend;
#else
    const float waterMask = 1.0;
#endif
    float3 waterAlbedo = albedo;
#if R2_WATER == 2
    // Scene-depth edge blend and Beer-Lambert depth absorption (reads t30 snapshotted by R2LookWaterDepth).
    {
        uint dw = 0, dh = 0;
        waterSceneDepth.GetDimensions(dw, dh);
        if (dw > 0u && dh > 0u)
        {
            const float hwDepth = waterSceneDepth.Load(int3(int2(sp.xy), 0));
            const float pixelZ = dot(float4(i.pos, 1.0), cb2[4]);
            const float zScaleOverW = (abs(cb2[4].x) + abs(cb2[4].y) + abs(cb2[4].z)) > 1e-6
                ? dot(cb2[3].xyz, cb2[4].xyz) / max(dot(cb2[4].xyz, cb2[4].xyz), 1e-6)
                : 1.0;
            const float denom = hwDepth - zScaleOverW;
            if (abs(denom) > 1e-6 && pixelZ > 0.01)
            {
                const float sceneZ = cb2[3].w / denom;
                const float depthDiff = sceneZ - pixelZ;
                if (depthDiff >= -2.0)
                {
                    const float rayDepth = max(depthDiff, 0.0);
                    const float verticalDepth = rayDepth * abs(dot(-V, normalize(i.nrm.xyz)));
                    const float depthBlendScalar = (cb0[4].x <= -100.0) ? clamp((-cb0[4].x - 100.0) * 0.001, 0.02, 2.0) : 0.16;
                    const float edgeFade = saturate(verticalDepth * depthBlendScalar);
                    alpha *= edgeFade;
                    // Beer-Lambert optical darkening as water deepens (shallow = clearer, deep = richer/darker).
                    const float absorb = exp(-verticalDepth * 0.012);
                    waterAlbedo *= lerp(0.55, 1.0, absorb);
                }
            }
        }
    }
#endif
#if R2_T_GGX
    float fw = fr * fresnelAmount;
    float3 fresnel = f0R2 + fw * (fresnelMax - f0R2);
    float3 landColor = albedo * diffAcc + fresnel * specAcc * cav;
#else
    float fw = rtAlpha * fr * fresnelAmount;
    float3 fresnel = f0 + fw * (fresnelMax - f0);
    float3 landColor = albedo * diffAcc + fresnel * specAcc;
#endif
    const float3 waterDiff = waterAlbedo * diffAcc * (1.0 - waterFresnel);
    const float3 waterSunCol = waterSunVis * cb2[12].yzw;
    const float3 waterSpec = waterFresnel * (specAcc * 0.30) + waterSpecF * (waterSunCol * waterSunSparkle * 1.4);
    float3 waterEnvAcc = 0.0;
    float3 color = lerp(landColor, waterDiff + waterSpec, waterMask);
#elif !R2_SPEC
    float fw = 0.0;
    float3 fresnel = 0.0;
    float3 color = albedo * diffAcc;
#elif R2_T_GGX
    float fw = fr * fresnelAmount;
    float3 fresnel = f0R2 + fw * (fresnelMax - f0R2);
    float3 color = albedo * diffAcc + fresnel * specAcc * cav;
#else
    float fw = rtAlpha * fr * fresnelAmount;
    float3 fresnel = f0 + fw * (fresnelMax - f0);
    float3 color = albedo * diffAcc + fresnel * specAcc;
#endif
#if R2_EMISSIVE
    color += detailSlot4Texture.Sample(detailSlot4Sampler, i.uv.xy).rgb * max(cb0[1].z, 1.0);
#endif
#if R2_ENV
    {
#if R2_WATER
        // Clamp water reflection ray above the horizon so ripples reflect open sky, never underground orange/green dirt.
        const float3 reflRaw = V + 2.0 * ndvRaw * N;
        const float3 refl = lerp(reflRaw, normalize(float3(reflRaw.x, reflRaw.y, max(abs(reflRaw.z), 0.14))), waterMask);
#else
        const float3 refl = V + 2.0 * ndvRaw * N;
#endif
        float3 envFactor;
        float lod;
        float envW;
#if R2_T_LOD
        uint cw, ch, cmips;
        envTexture.GetDimensions(0, cw, ch, cmips);
#if R2_WATER
        lod = min(lerp(rough, min(rough, 0.14), waterMask) * 6.0 + R2_CUBE_LOD_BIAS, float(cmips - 1u));
#else
        lod = min(rough * 6.0 + R2_CUBE_LOD_BIAS, float(cmips - 1u));
#endif
#else
        lod = cb0[4].y * log2(max(expo * 0.25 - 2.0, 0.25)) + cb0[4].x;
#endif
        const float4 cube = envTexture.SampleLevel(envSampler, refl, lod);
#if R2_T_FENV || R2_WATER
        const float f0Peak = max(f0R2.r, max(f0R2.g, f0R2.b));
        const float metalness = saturate((f0Peak - 0.10) * 3.0);
        const float pbrEnvGain = lerp(R2_ENV_GAIN * 1.15, 1.55, metalness);
#else
        const float metalness = 0.0;
#endif
#if R2_WATER
        {
            const float h = (1.0 - rough) * (1.0 - rough);
            const float b = 1.0 - abs(ndvRaw);
            const float b2 = b * b;
            const float3 landEnvFactor = lerp(f0R2, max(f0R2, h.xxx), b2 * b2 * b) * pbrEnvGain;
            // Water uses true physical Schlick Fresnel (transparent looking down into shallow riverbed, glassy at grazing angles).
            envFactor = lerp(landEnvFactor, waterFresnel * 0.85, waterMask);
            envW = cb2[12].x;
        }
#elif R2_T_FENV
        {   // R2 analytic environment BRDF with metallic energy conservation (prevents 4x dark-metal crush).
            const float h = (1.0 - rough) * (1.0 - rough);
            const float b = 1.0 - abs(ndvRaw);
            const float b2 = b * b;
            const float envGain = (cb0[4].x <= -100.0) ? cb0[4].x * -0.01 : 1.0;
            envFactor = lerp(f0R2, max(f0R2, h.xxx), b2 * b2 * b) * (pbrEnvGain * envGain);
            envW = cb2[12].x;
        }
#else
        {
            const float envLambert = saturate(envLambertian - 0.5 * rtAlpha);
            envW = saturate(envLambert * (1.0 - ndvRaw) + ndvRaw) * cb2[12].x;
            envFactor = envTint + fw * (fresnelMax - envTint);
        }
#endif
        float3 env = (envW * (cube.a * 3.984375 + 0.015625)) * cube.rgb;
#if R2_WATER
        {
            // Desaturate local canyon cubemap bounce and blend neutral cool-silver sky sheen (matches Apex river reflections).
            const float envLum = dot(env, float3(0.299, 0.587, 0.114));
            const float3 coolEnv = lerp(envLum.xxx, env, 0.22) * float3(0.88, 0.94, 1.00);
            const float skyLum = dot(cb2[11].xyz, float3(0.299, 0.587, 0.114));
            const float3 skyRefl = lerp(skyLum.xxx, cb2[11].xyz, 0.25) * float3(0.42, 0.48, 0.52);
            env = lerp(env, lerp(coolEnv, skyRefl, 0.50), waterMask);
        }
#endif
#if R2_T_SO
        {   // Specular occlusion with local-light awareness and metallic floor (prevents double-occluding local interior cubemaps).
            const float3 lumaW = float3(0.299, 0.587, 0.114);
            const float k = saturate(dot(lmBounce + rtlDiff * 0.5, lumaW) + sqrt(lenSq) * dot(cb2[11].xyz, lumaW));
            const float soFloor = lerp(0.32, 0.70, metalness);
            const float soVis = max(sqrt(k), soFloor);
#if R2_WATER
            const float soScale = lerp(max(envLightScale, R2_SO_SCALE), 0.10, waterMask);
            env = env * lerp(1.0, soVis, soScale);
#else
            env = env * lerp(1.0, soVis, max(envLightScale, R2_SO_SCALE));
#endif
        }
#elif R2_ENV == 2
        env = env * lerp(1.0, saturate(diffAcc), envLightScale);
#endif
#if R2_T_PACK
        env *= cav;
#endif
#if R2_WATER
        waterEnvAcc = env * envFactor;
        color += waterEnvAcc;
#else
        color += env * envFactor;
#endif
    }
#endif
#if R2_WATER == 2 && !R2_L2
    {
        // Translucent optical water: Fresnel sky reflection & sun sparkles sit on the air-water surface and must not
        // be attenuated away by shallow body alpha under standard SRC_ALPHA / INV_SRC_ALPHA blending.
        const float3 waterSurface = waterSpec + waterEnvAcc;
        const float surfLuma = max(waterSurface.r, max(waterSurface.g, waterSurface.b));
        const float reflAlpha = saturate(waterFresnel.r * 0.55 + surfLuma * 0.14);
        const float outAlpha = saturate(alpha + reflAlpha * (1.0 - alpha));
        color = (waterDiff * alpha + waterSurface) / max(outAlpha, 1e-3);
        alpha = outAlpha;
    }
#endif
#if R2_DEBUG == 7
    {   // 4 x 2 panels: lit diffuse, lit specular, specular before F, diffuse light, N, gloss/ao/cav, sky/ng2/shadow, rough/expo/lightScale
        const float ls = tonemapGlobals[0].c_lightScale;
        const uint panel = uint(sp.x / 480.0) + 4u * uint(sp.y / 540.0);
        float3 v[8] = { albedo * diffAcc * ls, fresnel * specAcc * cav * ls, specAcc * ls, diffAcc * ls, N * 0.5 + 0.5,
                        pk, float3(skyW, ng2, shadow), float3(rough, expo / 100.0, ls * 10.0) };
        return float4(v[min(panel, 7u)], 1.0);
    }
#endif
    // fog
    const float3 colorPre = color;
    float3 fogDbg = 0.0;
#if !R2_FOGB
    float d = max(sqrt(distSq) + cb2[7].w, 1e-5);
    float zmax = max(worldPos.z, cb2[0].z);
    float zmin = min(worldPos.z, cb2[0].z);
    float dz = zmax - zmin;
    float inv = 1.0 / max(dz, 1e-5);
    float2 t = saturate(inv * (cb2[10].xy - zmin));
    float a1 = d * t.x;
    float a2 = d * t.y - a1;
    float a3 = d - d * t.y;
    float2 g = saturate(float2(dz, zmin - cb2[10].x) * cb2[10].z);
    float b1 = cb2[6].z * g.y + cb2[6].x;
    float b0 = g.x * cb2[6].z;
    float q = b0 / d;
    float b2 = cb2[6].x * a1 + a3 * cb2[6].y;
    float amount = (a2 * q) * 0.5 + b1;
    amount = amount * a2 + b2;
    amount = 1.0 - exp2(-amount);   // the stock bytecode uses the base-2 exp instruction
    float sunFog = saturate((-dot(cb2[9].xyz, -V) - cb2[8].w) * cb2[9].w);
    sunFog *= sunFog;
    float3 fogColor = cb2[8].xyz * sunFog + cb2[7].xyz;
    amount *= cb2[6].w;
    color = color + amount * (fogColor * cb0[7].w - color);
    fogDbg = float3(amount, sunFog, d * 0.001);
#else
    float hz = cb2[10].w - max(cb2[10].w, 0.0);
    float vz = min(i.pos.z, 0.0);
    float s = 1.0 - hz / vz;
    float dist = sqrt(distSq);
    float sd = s * dist;
    float len = -i.pos.z * s + sd;
    float3 trans = exp2(len * cb2[6].xyz);
    float scat = (sd * cb0[7].w) / max(len, 0.0);
    float3 inscatter = scat * cb2[7].xyz * max(1.0 - trans, 0.0);
    color = (color * trans + inscatter) * cb2[10].xyz;
    fogDbg = trans;
#endif
#if R2_DEBUG == 8
    {   // 4 x 2 panels: colour before fog, after fog (both x lightScale), fog values, k6, k7, k10, scat/len/dist
        const float ls = tonemapGlobals[0].c_lightScale;
        const uint panel = uint(sp.x / 480.0) + 4u * uint(sp.y / 540.0);
        float3 v[8] = { colorPre * ls, color * ls, fogDbg, cb2[6].xyz * 10.0 + 0.5, cb2[7].xyz, cb2[10].xyz, cb2[8].xyz, float3(cb2[6].w, cb2[10].w, cb0[7].w) };
        return float4(v[min(panel, 7u)], 1.0);
    }
#endif
#if R2_MARK
    color *= float3(1.0, 0.2, 0.2);   // test aid: tints every replaced pixel (r2_lmg_mark)
#endif
    return float4(color * tonemapGlobals[0].c_lightScale, alpha);
}
#endif // R2_STUB
)HLSL";

#endif // MATERIALSYSTEM_R2LOOK_SHADERSOURCE_LMG_H
