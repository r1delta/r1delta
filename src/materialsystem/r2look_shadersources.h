//=============================================================================//
//
// Purpose: Built-in HLSL sources for the R2/R5 converted-map shader pack
//          (shaderpacks.cpp). Compiled on demand to content-addressed VCS v6
//          files in <r1delta>/shadercache and selected only on converted R2/R5
//          maps (CModelLoader::IsConvertedMap). Stock Titanfall 1 maps and the
//          menu retain native shaders unless overridden by an external addon.
//
// Keep every individual raw string literal below 16 KB (MSVC C2026 limit).
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_SHADERSOURCES_H
#define MATERIALSYSTEM_R2LOOK_SHADERSOURCES_H

#include "materialsystem/r2look_shadersource_lmg.h"
#include "materialsystem/r2look_shadersource_vlg.h"
#include "materialsystem/r2look_shadersource_postfx.h"
#include "materialsystem/r2look_xegtao_hlsl.inl"

inline constexpr const char s_szCommonInclude[] = R"HLSL(
// r2_common.hlsli
cbuffer CBufScreenspaceGeneral : register(b0)
{
    float4 g_c0;
    float4 g_c1;
    float4 g_c2;
    float4 g_c3;
    float4 g_c4;
};

cbuffer CBufCommonPerCamera : register(b2)
{
    float3 c_cameraOrigin;
    float c_zNear;
    row_major float4x4 c_cameraRelativeToClip;
    float4 c_clipPlane;
    float4 c_fogK0;
    float4 c_fogK1;
    float4 c_fogK2;
    float4 c_fogK3;
    float4 c_fogK4;
    float3 c_skyColor;
    float c_shadowBleedFudge;
    float c_envMapLightScale;
    float3 c_sunColor;
    float3 c_sunDir;
    float c_gameTime;
};

cbuffer CBufModelInstance : register(b3)
{
    row_major float3x4 c_objectToCameraRelative;
    float4 c_diffuseModulation;
};

#ifndef R2_VCOLOR
#define R2_VCOLOR 0
#endif
#ifndef R2_XFORM
#define R2_XFORM 0
#endif
#ifndef R2_VNORMAL
#define R2_VNORMAL 0
#endif

struct R2VSIn
{
    float3 pos : POSITION;
#if R2_VCOLOR
    float4 color : COLOR0;
#endif
    float2 uv : TEXCOORD0;
#if R2_VNORMAL
    uint4 normal : NORMAL;
#endif
};

struct R2VSOut
{
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    float4 camRel : TEXCOORD2;   // xyz: camera-relative position, w: game time
    float3 objRel : TEXCOORD3;   // camera-relative object origin
    float4 pos : SV_POSITION;
};

R2VSOut R2StandardVS(R2VSIn i)
{
    R2VSOut o;
    o.uv = i.uv;
    float3 normalBias = float3(0.0, 0.0, 0.0);
#if R2_VNORMAL
    normalBias = float3(i.normal.xyz & 255) * 1e-9;   // keeps every component "used" so the loader requests the vertex normal
#endif
#if R2_VCOLOR
    o.color = i.color;
#else
    o.color = float4(1.0, 1.0, 1.0, 1.0);
#endif
#if R2_XFORM
    const float4 p4 = float4(i.pos, 1.0);
    const float3 cr = float3(
        dot(p4, c_objectToCameraRelative[0]),
        dot(p4, c_objectToCameraRelative[1]),
        dot(p4, c_objectToCameraRelative[2]));
    o.pos = mul(c_cameraRelativeToClip, float4(cr, 1.0));
    o.objRel = float3(c_objectToCameraRelative[0].w, c_objectToCameraRelative[1].w, c_objectToCameraRelative[2].w);
    o.camRel = float4(cr, c_gameTime);
#else
    o.pos = float4(i.pos, 1.0);
    o.objRel = float3(0.0, 0.0, 0.0);
    o.camRel = float4(i.pos, 0.0);
#endif
    o.objRel += normalBias;
    return o;
}

#define R2_STANDARD_VS R2VSOut VSMain(R2VSIn i) { return R2StandardVS(i); }
)HLSL";

// Lab shader: one VMT per mode, selected by $c0_x. Answers "what does this draw path give a custom shader".
inline constexpr const char s_szProbeSource[] = R"HLSL(
#include "r2_common.hlsli"

Texture2D<float4> BaseTex : register(t0);
SamplerState BaseSmp : register(s0);
TextureCube<float4> CubeTex : register(t2);
SamplerState CubeSmp : register(s2);

R2_STANDARD_VS

// mode ($c0_x): 0 flat magenta, 1 view direction as colour, 2 $basetexture times UV gradient,
// 3 cube map ($texture2) along the view direction, 4 game time (flashes white once a second),
// 5 camera-relative object origin (length / 4096), 6 vertex colour, 7 approximate dome normal.
float4 PSMain(R2VSOut i) : SV_Target
{
    const float mode = g_c0.x;
    const float3 v = normalize(i.camRel.xyz);
    if (mode < 0.5)
        return float4(1.0, 0.0, 1.0, 1.0);
    if (mode < 1.5)
        return float4(abs(v), 1.0);
    if (mode < 2.5)
        return float4(BaseTex.Sample(BaseSmp, i.uv).rgb * float3(saturate(i.uv.x), saturate(i.uv.y), 1.0 - saturate(i.uv.x)), 1.0);
    if (mode < 3.5)
        return float4(CubeTex.Sample(CubeSmp, v).rgb, 1.0);
    if (mode < 4.5)
        return float4(frac(i.camRel.w).xxx, 1.0);
    if (mode < 5.5)
        return float4((length(i.objRel) / 4096.0).xxx, 1.0);
    if (mode < 6.5)
        return float4(i.color.rgb, 1.0);
    return float4(abs(normalize(i.camRel.xyz - i.objRel)), 1.0);
}
)HLSL";

// Screenspace/brush dome shader (horizon sky cube + Fresnel scan-lines).
inline constexpr const char s_szDomeSource[] = R"HLSL(
#include "r2_common.hlsli"

Texture2D<float4> ScanTex : register(t0);
SamplerState ScanSmp : register(s0);
TextureCube<float4> SkyCube : register(t2);
SamplerState SkySmp : register(s2);

R2_STANDARD_VS

float Fresnel(float inner, float outer, float exponent, float nv)
{
    return lerp(inner, outer, pow(saturate(1.0 - nv), max(exponent, 0.01)));
}

float4 PSMain(R2VSOut i) : SV_Target
{
    const float3 v = normalize(i.camRel.xyz);
    const float3 n = normalize(i.camRel.xyz - i.objRel);
    const float nv = abs(dot(n, v));

    const float2 uv = i.uv * g_c1.w + float2(0.0, g_c3.w * i.camRel.w);
    const float3 scan = ScanTex.Sample(ScanSmp, uv).rgb * g_c0.rgb * g_c0.a;
    const float3 sky = SkyCube.SampleBias(SkySmp, v, g_c2.w).rgb * g_c2.rgb;

    const float3 color = scan * Fresnel(g_c1.x, g_c1.y, g_c1.z, nv)
                       + sky * Fresnel(g_c3.x, g_c3.y, g_c3.z, nv);
    return float4(color * g_c4.x, 1.0);
}
)HLSL";

// Pixel-shader replacement for R1 UnlitTwoTexture static combo 0x110 (fresnel + $addlayers, opaque, no fog;
// selected through r2look_shaderoverride.cpp id 1). Layer 2 is a TextureCube at t1 sampled along camera-relative
// position (TEXCOORD7) instead of a 2D texture at layer-2 UV.
inline constexpr const char s_szUtDomeSource[] = R"HLSL(
cbuffer CBufUnlitTwoTexture : register(b0)
{
    float4 u[9];   // [3].x colorUpperBound, [4] layerColor1, [5] layerColor2, [7] fresnel bias/scale 1,2, [8].xy sharpness
};
cbuffer CBufModelInstance : register(b3)
{
    float4 m[4];   // [3] diffuseModulation
};
struct TonemapElement { float c_lightScale; uint c_historyPos; float c_hist[10]; };
StructuredBuffer<TonemapElement> tonemapGlobals : register(t16);
Texture2D<float4> BaseTexture : register(t0);
SamplerState BaseTextureSampler : register(s0);
TextureCube<float4> SkyCube : register(t1);
SamplerState SkySampler : register(s1);

struct PSIn
{
    float2 uv1 : TEXCOORD0;
    float2 uv2 : TEXCOORD1;
    float3 normal : TEXCOORD3;
    float3 pos : TEXCOORD7;
    float4 color : COLOR0;
};

float4 PSMain(PSIn i) : SV_Target
{
    const float3 view = normalize(i.pos);
    float f = saturate(1.0 - dot(i.normal, -view));
    f *= f;
    const float2 sharp = float2(u[8].x, u[8].y);
    const float2 curve = (float2(1.0, 1.0) - sharp + sharp * f) * f;
    const float2 strength = float2(u[7].y, u[7].w) * curve + float2(u[7].x, u[7].z);

    float4 l2 = SkyCube.Sample(SkySampler, view) * u[5] * strength.y;
    // The scan-line layer is sampled at its average (mip bias 12): R2 shows no stripes at gameplay distance (mp_lf_* glass
    // dome, close up), R1 drew them as moire.
    float4 l1 = BaseTexture.SampleBias(BaseTextureSampler, i.uv1, 12.0) * u[4] * strength.x;
    float3 rgb = l1.rgb * l1.a + l2.rgb * l2.a;
    rgb *= min(m[3].xyz, u[3].xxx);
    rgb *= i.color.rgb;
    return float4(rgb * tonemapGlobals[0].c_lightScale, 1.0);
}
)HLSL";

// HBAO+/XeGTAO composite pass and R8 occlusion output sampled at PS t31 by SSO shader twins.
inline constexpr const char s_szAoCompositeSource[] = R"HLSL(
Texture2D<float4> Scene : register(t0);
Texture2D<float>  Ao    : register(t1);
cbuffer Params : register(b0) { float4 g_p; float4 g_q; };   // g_p: x luma strength, y luma low, z luma high, w occlusion strength; g_q.x: occlusion debug (1 = full occlusion everywhere)

float4 VSMain(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

struct Out
{
    float4 color : SV_Target0;   // scene target (the stock path multiplies it by the AO)
    float  occ   : SV_Target1;   // occlusion texture read by the r2port_sso patched stock shaders
};

// Luma composite: scene = copy(scene) * lerp(ao, 1, lit weight). The blend state replaces the destination.
Out PSMain(float4 sv : SV_Position)
{
    int3 p = int3(sv.xy, 0);
    float4 c = Scene.Load(p);
    float ao = Ao.Load(p);
    float luma = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    float lit = saturate((luma - g_p.y) / max(g_p.z - g_p.y, 1e-4));
    float a = lerp(ao, 1.0, lit * g_p.x);
    Out o;
    o.color = float4(c.rgb * a, c.a);
    o.occ = lerp(saturate(1.0 - ao), 1.0, g_q.x) * g_p.w;
    return o;
}

// Stock multiply: the blend state (ZERO, SRC_COLOR) multiplies the scene by the AO, as the HBAO+ DLL does.
Out PSMul(float4 sv : SV_Position)
{
    float ao = Ao.Load(int3(sv.xy, 0));
    Out o;
    o.color = float4(ao, ao, ao, 1.0);
    o.occ = lerp(saturate(1.0 - ao), 1.0, g_q.x) * g_p.w;
    return o;
}
)HLSL";

#endif // MATERIALSYSTEM_R2LOOK_SHADERSOURCES_H
