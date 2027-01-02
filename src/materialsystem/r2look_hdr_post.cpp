//=============================================================================//
//
// Purpose: Apex-faithful HDR Engine_Post pixel shader override for converted
//          R2/R5 maps.
//
// Hooks materialsystem_dx11.dll's Engine_Post::Draw (RVA 0x784D0) to replace
// the pixel shader with an HLSL ps_5_0 shader that operates directly on TFO's
// linear FP16 framebuffer (_rt_FullFrameFB at t1) and bloom (_rt_SmallFB0 at t0):
//   1. Dual-layer bloom (tight bloom + wide 4-tap radial bloom matching Apex
//      engine_post_ps50.vcs offsets +/-4.5 / +/-3.5 texels).
//   2. Optional native 33^3 R10G10B10A2 ST.2084 PQ HDR 3D LUT loaded from
//      `materials/correction/<map>.raw_hdr` (maxPqValue = 100.0, verified in
//      Apex CHDRColorCorrectionSystem::ColorFromIndex / PQDecode / PQEncode /
//      engine_post_ps50.vcs), bound at PS t12/s12.
//   3. Apex Frostbite filmic tonemapper (mode 4 simple, mode 5 full ICtCp,
//      mode 6 blended — default fb_blend = 0.5, linear_segment_end = 0.5).
//   4. Clean sRGB encode (no stacked display curve).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "engine/modelloader.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/r5provider.h"
#include "materialsystem/r2look_hdr_post.h"
#include "materialsystem/r2look_shadercompiler.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "game/client/r2look_dof.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
// TFO materialsystem_dx11.dll Engine_Post & shader-state constants.
constexpr uint32 RAW_HDR_VERSION = 2u;
constexpr UINT RAW_HDR_DIM = 33u;
constexpr size_t RAW_HDR_TEXELS = static_cast<size_t>(RAW_HDR_DIM) * RAW_HDR_DIM * RAW_HDR_DIM;
constexpr size_t RAW_HDR_FILE_BYTES = 4u + 4u * RAW_HDR_TEXELS;
constexpr UINT RAW_HDR_ROW_PITCH = RAW_HDR_DIM * 4u;
constexpr UINT RAW_HDR_SLICE_PITCH = RAW_HDR_DIM * RAW_HDR_ROW_PITCH;

// Engine_Post dynamic state flags (a4 + 4).
constexpr uint32 ENGINEPOST_FLAG_CC_MASK = 0xFu;
constexpr uint32 ENGINEPOST_FLAG_NOISE = 0x10u;
constexpr uint32 ENGINEPOST_FLAG_VIGNETTE = 0x20u;
constexpr uint32 ENGINEPOST_FLAG_VOMIT = 0x40u;
constexpr uint32 ENGINEPOST_FLAG_DESAT = 0x80u;
constexpr uint32 ENGINEPOST_FLAG_CLOAK = 0x200u;

// PS SRV / Sampler staging slots in TFO's FlushPS (sub_1800613C0).
constexpr UINT PS_STAGE_MAX_SLOTS = 16u;
constexpr UINT PS_HDR_LUT_SLOT = 12u;
// Slot b4 is unused by all native TFO shaders. Never use b2 (CBufCommonPerCamera)
// or b3 (CBufModelInstance): materialsystem_dx11.dll binds b2/b3 once at device
// init (0x615D0) and never rebinds them before draw calls, so clobbering b3
// zeroes out CBufModelInstance (diffMod/SH/skyDirSunVis) for every non-instanced model.
constexpr UINT PS_HDR_CB_SLOT = 4u;
constexpr UINT PS_ENGINEPOST_BASE_SLOTS = 10u;

constexpr int TONEMAP_MODE_SIMPLE = 4;
constexpr int TONEMAP_MODE_FULL = 5;
constexpr int TONEMAP_MODE_BLENDED = 6;

// HLSL cbuffer bound at b4 for the Apex HDR Engine_Post shader.
struct alignas(16) HdrPostConstants_t
{
	float flLinearEnd;
	float flFbBlend;
	float flWideBloomScale;
	float flBloomGain;

	float flLutWeight;
	float flExposureScale;
	float flTonemapMode;
	float flLegacyCcCount;

	float flSrgbWrite;
	float flFlags;
	float flPad[2];
};
static_assert(sizeof(HdrPostConstants_t) == 48);

// Native pointers resolved via Module_CheckedRVA on materialsystem_dx11.dll load.
ID3D11PixelShader** s_ppCurrentPixelShader = nullptr;
ID3D11ShaderResourceView** s_ppStagedPsSrvs = nullptr;
ID3D11SamplerState** s_ppStagedPsSamplers = nullptr;
uint32* s_pnStagedPsCount = nullptr;

// ConVars for Apex HDR post-processing (active only when a converted-map shader pack is active).
ConVar r2port_hdr_post("r2port_hdr_post", "1", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Apex-faithful HDR Engine_Post (ST.2084 PQ 3D LUT + Frostbite tonemap + dual-layer wide bloom): 0 = off, 1 = auto (Apex/R5 maps or maps with .raw_hdr), 2 = force on all converted maps.",
	true, 0.0f, true, 2.0f);
ConVar r2port_hdr_tonemap("r2port_hdr_tonemap", "6", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Apex Frostbite tonemap mode: 4 = Frostbite Simple, 5 = Frostbite Full (ICtCp), 6 = Frostbite Blended (Apex default).",
	true, 4.0f, true, 6.0f);
ConVar r2port_hdr_fb_blend("r2port_hdr_fb_blend", "0.5", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Blend factor between Frostbite Simple (0) and Full ICtCp (1) when r2port_hdr_tonemap is 6 (Apex default 0.5).",
	true, 0.0f, true, 1.0f);
ConVar r2port_hdr_linear_end("r2port_hdr_linear_end", "0.5", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Linear segment end for Apex Frostbite shoulder compression (Apex default 0.5).",
	true, 0.05f, true, 0.95f);
ConVar r2port_hdr_wide_bloom("r2port_hdr_wide_bloom", "0.18", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Wide-radius 4-tap bloom layer weight relative to tight bloom.",
	true, 0.0f, true, 4.0f);
ConVar r2port_hdr_bloom_gain("r2port_hdr_bloom_gain", "0.65", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Global multiplier on Engine_Post bloom contribution in linear HDR.",
	true, 0.0f, true, 4.0f);
ConVar r2port_hdr_lut("r2port_hdr_lut", "1", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Use native 33^3 ST.2084 PQ .raw_hdr LUT in linear HDR when present for the current converted map.",
	true, 0.0f, true, 1.0f);
ConVar r2port_hdr_exposure("r2port_hdr_exposure", "1.05", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Additional linear exposure multiplier applied before PQ LUT and Frostbite tonemapping (keeps outdoor shadows inside the PQ LUT filmic S-curve toe).",
	true, 0.1f, true, 4.0f);

//-----------------------------------------------------------------------------
// Apex-faithful HDR Engine_Post HLSL (ps_5_0).
// Matches TFO's Engine_Post resource bindings:
//   t0/s0 = BaseTexture (_rt_SmallFB0, tight bloom)
//   t1/s1 = FBTexture (_rt_FullFrameFB, linear FP16 scene HDR)
//   t3..t5/s3..s5 = TFO legacy 32^3 display .raw LUTs (fallback when no .raw_hdr)
//   t7/s7 = NoiseSampler (film grain)
//   t9/s9 = WorldSceneTexture (cloak refraction)
//   t12/s12 = Native 33^3 R10G10B10A2 ST.2084 PQ .raw_hdr LUT (maxPqValue = 100.0)
//   cb1 = TFO CBufEnginePost (11 float4s, exact layout from engine_post_ps50.vcs)
//   cb4 = HdrPostConstants_t
//-----------------------------------------------------------------------------
constexpr const char s_szHdrPostHlsl[] = R"HLSL(
cbuffer CBufEnginePost : register(b1)
{
    float4 c_viewportTransform;
    float4 c_invViewportTransform;
    float  c_vomitRefractStrength;
    float3 c_vomitColor0;
    float3 c_vomitColor1;
    float  c_localContrastVignetteStart;
    float  c_localContrastVignetteEnd;
    float  c_localContrastStrength;
    float  c_localContrastEdgeStrength;
    float  c_blurredVignetteStrength;
    float  c_bloomAmount;
    float3 c_viewFadeScale;
    float3 c_viewFadeBias;
    float  c_fadeToBlackFactor;
    float  c_ccDefaultWeightOrDesat;
    float3 c_ccVolumeWeights;
    float  c_toolTime;
    float  c_noiseScalar;
    float2 c_unused;
    float2 c_cloakAberrationScale;
    float  c_cloakBrightenScale;
    float  c_cloakBrightenBias;
    float3 c_cloakChromaTints;
    float  c_cloakDesaturate;
};

cbuffer CBufR2HdrPost : register(b4)
{
    float c_linearEnd;
    float c_fbBlend;
    float c_wideBloomScale;
    float c_bloomGain;

    float c_hdrLutWeight;
    float c_exposureScale;
    float c_tonemapMode;
    float c_legacyCcCount;

    float c_srgbWrite;
    float c_postFlags;
    float2 c_pad;
};

SamplerState BaseSampler       : register(s0);
SamplerState FbSampler         : register(s1);
SamplerState LegacyCcSampler0  : register(s3);
SamplerState LegacyCcSampler1  : register(s4);
SamplerState LegacyCcSampler2  : register(s5);
SamplerState NoiseSamplerState : register(s7);
SamplerState WorldSampler      : register(s9);
SamplerState HdrLutSampler     : register(s12);

Texture2D<float4> BaseTexture      : register(t0);
Texture2D<float4> FBTexture        : register(t1);
Texture3D<float4> LegacyCcTex0     : register(t3);
Texture3D<float4> LegacyCcTex1     : register(t4);
Texture3D<float4> LegacyCcTex2     : register(t5);
Texture2D<float4> NoiseTexture     : register(t7);
Texture2D<float4> WorldSceneTex    : register(t9);
Texture3D<float4> HdrPqLutTexture  : register(t12);

// Verified ST.2084 PQ constants (Apex PQEncode / PQDecode / engine_post_ps50.vcs).
static const float kPqM1 = 0.1593017578125;
static const float kPqM2 = 78.84375;
static const float kPqInvM1 = 6.277394636015326;
static const float kPqInvM2 = 0.012683313515655966;
static const float kPqC1 = 0.8359375;
static const float kPqC2 = 18.8515625;
static const float kPqC3 = 18.6875;
static const float kPqMaxValue = 100.0;

float3 PQEncode100(float3 linearCol)
{
    float3 c = max(linearCol, 0.0);
    float peak = max(max(c.r, max(c.g, c.b)), kPqMaxValue);
    float3 y = (c * (kPqMaxValue / peak)) * (1.0 / kPqMaxValue);
    float3 p = pow(max(y, 0.0), kPqM1);
    return pow(max((kPqC1 + kPqC2 * p) / (1.0 + kPqC3 * p), 0.0), kPqM2);
}

float3 PQDecode100(float3 pq)
{
    float3 p = pow(saturate(pq), kPqInvM2);
    float3 num = max(p - kPqC1, 0.0);
    float3 den = max(kPqC2 - kPqC3 * p, 1e-6);
    return pow(max(num / den, 0.0), kPqInvM1) * kPqMaxValue;
}

// Verified sRGB <-> ICtCp matrices from Apex engine_post_ps50.vcs lines 1116-1227.
float3 LinearSrgbToICtCp(float3 rgb)
{
    float3 lms;
    lms.x = dot(rgb, float3(0.295753, 0.623106, 0.081174));
    lms.y = dot(rgb, float3(0.156139, 0.727275, 0.116520));
    lms.z = dot(rgb, float3(0.035088, 0.156605, 0.808323));
    float3 lmsPq = PQEncode100(max(lms, 0.0));
    float3 ictcp;
    ictcp.x = dot(lmsPq.xy, float2(0.500000, 0.500000));
    ictcp.y = dot(lmsPq, float3(1.613700, -3.323400,  1.709700));
    ictcp.z = dot(lmsPq, float3(4.378100, -4.245500, -0.132500));
    return ictcp;
}

float3 ICtCpToLinearSrgb(float3 ictcp)
{
    float3 lmsPq;
    lmsPq.x = dot(ictcp, float3(1.000000,  0.009000,  0.111000));
    lmsPq.y = dot(ictcp, float3(1.000000, -0.009000, -0.111000));
    lmsPq.z = dot(ictcp, float3(1.000000,  0.560000, -0.321000));
    float3 lms = PQDecode100(max(lmsPq, 0.0));
    float3 rgb;
    rgb.x = dot(lms, float3( 6.172294, -5.319889,  0.147047));
    rgb.y = dot(lms, float3(-1.323211,  2.559574, -0.236091));
    rgb.z = dot(lms, float3(-0.011571, -0.264937,  1.276486));
    return clamp(rgb, 0.0, kPqMaxValue);
}

float RangeCompressScalar(float x, float linearEnd)
{
    float span = max(1.0 - linearEnd, 1e-4);
    float compressed = 1.0 - span * exp(-max(x - linearEnd, 0.0) / span);
    return (x < linearEnd) ? x : compressed;
}

float3 RangeCompressVec(float3 x, float linearEnd)
{
    float span = max(1.0 - linearEnd, 1e-4);
    float3 compressed = 1.0 - span * exp(-max(x - linearEnd, 0.0) / span);
    return (x < linearEnd) ? x : compressed;
}

float3 FrostbiteSimple(float3 col, float linearEnd)
{
    float peak = max(col.r, max(col.g, col.b));
    if (peak <= 1e-6)
        return float3(0.0, 0.0, 0.0);
    float tm = RangeCompressScalar(peak, linearEnd);
    return col * (tm / peak);
}

float3 FrostbiteFull(float3 col, float linearEnd)
{
    float3 ictcp = LinearSrgbToICtCp(col);
    float I = ictcp.x;

    // Highlight desaturation & chroma restore weights in PQ100 ICtCp space:
    // keep midtones below SDR white (linear 1.0 -> PQ100 I = 0.508) fully saturated,
    // and smoothly desaturate only bright HDR highlights above 1.0 toward white.
    float t1 = saturate((1.0 - I) * 2.032);
    t1 = t1 * t1 * (3.0 - 2.0 * t1);
    float t2 = saturate((1.0 - I) * 2.032);
    t2 = t2 * t2 * (3.0 - 2.0 * t2);

    float sat = pow(max(t1, 0.0), 1.3);
    float3 desat = ICtCpToLinearSrgb(float3(I, ictcp.yz * sat));

    float3 tmHue = FrostbiteSimple(desat, linearEnd);
    float3 tmChan = RangeCompressVec(desat, linearEnd);
    float3 blended = lerp(tmChan, tmHue, 0.6);

    float3 ictcpOut = LinearSrgbToICtCp(blended);
    float2 origChroma = ictcp.yz * (ictcpOut.x / max(I, 0.001));
    float2 finalChroma = lerp(ictcpOut.yz, origChroma, 0.3 * t2);
    return saturate(ICtCpToLinearSrgb(float3(ictcpOut.x, finalChroma)));
}

float3 ApplyApexFrostbiteTonemap(float3 col)
{
    float linearEnd = clamp(c_linearEnd, 0.05, 0.95);
    int mode = int(c_tonemapMode + 0.5);
    if (mode <= 4)
        return FrostbiteSimple(col, linearEnd);
    if (mode == 5)
        return FrostbiteFull(col, linearEnd);
    return lerp(FrostbiteSimple(col, linearEnd), FrostbiteFull(col, linearEnd), saturate(c_fbBlend));
}

float3 LinearToSrgb(float3 c)
{
    c = saturate(c);
    float3 hi = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
    float3 lo = c * 12.92;
    return (c <= 0.0031308) ? lo : hi;
}

float3 SampleDualLayerBloom(float2 uv)
{
    float3 tight = BaseTexture.Sample(BaseSampler, uv).rgb;
    if (c_wideBloomScale <= 0.0)
        return tight;

    uint bw, bh;
    BaseTexture.GetDimensions(bw, bh);
    float2 invSz = float2(1.0 / max(float(bw), 1.0), 1.0 / max(float(bh), 1.0));

    // Wide 4-tap radial footprint matching Apex engine_post_ps50.vcs (-4.5/+3.5 texel corners).
    float3 w0 = BaseTexture.Sample(BaseSampler, saturate(uv + invSz * float2(-4.5, -4.5))).rgb;
    float3 w1 = BaseTexture.Sample(BaseSampler, saturate(uv + invSz * float2( 3.5,  3.5))).rgb;
    float3 w2 = BaseTexture.Sample(BaseSampler, saturate(uv + invSz * float2(-4.5,  3.5))).rgb;
    float3 w3 = BaseTexture.Sample(BaseSampler, saturate(uv + invSz * float2( 3.5, -4.5))).rgb;
    float3 wide = 0.25 * (w0 + w1 + w2 + w3);
    return tight + c_wideBloomScale * wide;
}

float4 PSMain(float2 uv : TEXCOORD0) : SV_Target
{
    const uint flags = uint(c_postFlags + 0.5);

    // 1. Sample linear HDR scene (_rt_FullFrameFB) and dual-layer bloom (_rt_SmallFB0).
    float4 fb = FBTexture.Sample(FbSampler, uv);
    float3 scene = fb.rgb;

    // Preserve pilot cloak refraction when static cloak combo is active.
    if ((flags & 0x200u) != 0u)
    {
        float cloakAlpha = 1.0 - fb.a;
        if (cloakAlpha > 0.0)
        {
            float2 d = cloakAlpha * c_cloakAberrationScale;
            float3 c0 = WorldSceneTex.SampleLevel(WorldSampler, uv + d * float2( 1.0,  0.0), 0.0).rgb;
            float3 c1 = WorldSceneTex.SampleLevel(WorldSampler, uv + d * float2(-0.5, -0.86603), 0.0).rgb;
            float3 c2 = WorldSceneTex.SampleLevel(WorldSampler, uv + d * float2(-0.5,  0.86603), 0.0).rgb;
            float3 cloak = c0 * c_cloakChromaTints.x + c1 * c_cloakChromaTints.y + c2 * c_cloakChromaTints.z;
            cloak = cloak * c_cloakBrightenScale + c_cloakBrightenBias;
            float cloakLum = dot(cloak, float3(0.299, 0.587, 0.114));
            cloak = lerp(cloak, cloakLum.xxx, c_cloakDesaturate);
            scene = lerp(scene, cloak, cloakAlpha);
        }
    }

    float3 bloom = SampleDualLayerBloom(uv) * (c_bloomAmount * 0.5 * c_bloomGain);
    float3 hdr = max(scene + bloom, 0.0) * c_exposureScale;

    // 2. Native 33^3 ST.2084 PQ HDR 3D LUT in linear HDR (before tonemapping).
    if (c_hdrLutWeight > 0.0)
    {
        float3 pqIn = PQEncode100(hdr);
        float3 uvw = pqIn * (32.0 / 33.0) + (0.5 / 33.0);
        float3 pqOut = HdrPqLutTexture.SampleLevel(HdrLutSampler, uvw, 0.0).rgb;
        float3 graded = PQDecode100(pqOut);
        hdr = lerp(hdr, graded, saturate(c_hdrLutWeight));
    }

    // 3. Apex Frostbite filmic tonemapping (mode 4/5/6) in linear space.
    float3 tonemapped = ApplyApexFrostbiteTonemap(hdr);

    // 4. View fade (flash/damage tint) in linear space, then sRGB display encoding.
    tonemapped = tonemapped * c_viewFadeScale + c_viewFadeBias;

    // Optional desaturation (e.g., health/death desat when dynamic bit 0x80 is set).
    if ((flags & 0x80u) != 0u)
    {
        float lum = saturate(dot(tonemapped, float3(0.30, 0.59, 0.11)));
        tonemapped = lerp(saturate(tonemapped), lum.xxx, saturate(c_ccDefaultWeightOrDesat));
    }

    float3 displayCol = LinearToSrgb(tonemapped);

    // Fallback: if no .raw_hdr was found on disk, honour TFO's display-space .raw 3D LUTs.
    // LegacyCcTex0..2 are DXGI_FORMAT_R8G8B8A8_UNORM_SRGB SRVs: lookup coordinates are
    // sRGB (displayCol), while hardware sampling returns linear RGB. Blend in linear
    // space and re-encode to sRGB so vignette/grain/fade and the c_srgbWrite path
    // always see a single, consistent sRGB displayCol.
    const int legacyCc = int(c_legacyCcCount + 0.5);
    if (c_hdrLutWeight <= 0.0 && legacyCc > 0 && (flags & 0x80u) == 0u)
    {
        float3 uvw32 = displayCol * (31.0 / 32.0) + (0.5 / 32.0);
        float3 acc = saturate(tonemapped) * c_ccDefaultWeightOrDesat;
        acc += LegacyCcTex0.Sample(LegacyCcSampler0, uvw32).rgb * c_ccVolumeWeights.x;
        if (legacyCc >= 2)
            acc += LegacyCcTex1.Sample(LegacyCcSampler1, uvw32).rgb * c_ccVolumeWeights.y;
        if (legacyCc >= 3)
            acc += LegacyCcTex2.Sample(LegacyCcSampler2, uvw32).rgb * c_ccVolumeWeights.z;
        displayCol = LinearToSrgb(saturate(acc));
    }

    // Preserve engine vignette and film grain when dynamic flags request them.
    if ((flags & 0x20u) != 0u)
    {
        float2 p = uv * 2.0 - 1.0;
        float2 p2 = p * p;
        float2 edge = 1.0 - (p2 * p2) * p2;
        float topMask = saturate(1.0 - uv.y * 1.428571);
        float vig = 1.0 - (1.0 - edge.x * edge.y) * topMask;
        displayCol *= vig;
    }
    if ((flags & 0x10u) != 0u)
    {
        float n0 = NoiseTexture.Sample(NoiseSamplerState, uv * 10.0 + c_toolTime).g;
        float n1 = NoiseTexture.Sample(NoiseSamplerState, float2(uv.y * 0.0, uv.x * 20.0) - c_toolTime).r;
        float grain = NoiseTexture.Sample(NoiseSamplerState, float2(n0, n1)).b;
        float darkMask = pow(1.0 - saturate(dot(displayCol, float3(0.2125, 0.7154, 0.0721))), 12.0) * 0.8 + 0.2;
        displayCol += (grain * 0.30 - 0.15) * c_noiseScalar * darkMask;
    }

    displayCol = saturate(displayCol * c_fadeToBlackFactor);

    // If the bound RTV is an *_SRGB view, convert back to linear so hardware sRGB write is exact.
    if (c_srgbWrite > 0.5)
    {
        float3 lo = displayCol * (1.0 / 12.92);
        float3 hi = pow(max((displayCol + 0.055) / 1.055, 0.0), 2.4);
        displayCol = (displayCol <= 0.04045) ? lo : hi;
    }

    return float4(displayCol, 1.0);
}
)HLSL";

struct HdrPostGpuState_t
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11Buffer> cb;
	ComPtr<ID3D11SamplerState> lutSampler;
	ComPtr<ID3D11Texture3D> lutTex;
	ComPtr<ID3D11ShaderResourceView> lutSrv;
	std::string svLutMap;
	std::string svLutPath;
	bool bShaderFailed = false;
	bool bLutAttempted = false;
	bool bLutValid = false;
};

HdrPostGpuState_t s_Gpu;
std::atomic<bool> s_bActiveLastFrame{ false };
std::atomic<uint64> s_nDraws{ 0 };
bool s_bLoggedFirst = false;

void HdrPost_ReleaseLut()
{
	s_Gpu.lutSrv.Reset();
	s_Gpu.lutTex.Reset();
	s_Gpu.svLutMap.clear();
	s_Gpu.svLutPath.clear();
	s_Gpu.bLutAttempted = false;
	s_Gpu.bLutValid = false;
}

void HdrPost_ResetAll()
{
	HdrPost_ReleaseLut();
	s_Gpu.lutSampler.Reset();
	s_Gpu.cb.Reset();
	s_Gpu.ps.Reset();
	s_Gpu.device.Reset();
	s_Gpu.bShaderFailed = false;
	s_bLoggedFirst = false;
	s_bActiveLastFrame.store(false, std::memory_order_release);
}

bool HdrPost_EnsureDeviceObjects(ID3D11Device* const pDevice)
{
	if (s_Gpu.device.Get() != pDevice)
		HdrPost_ResetAll();
	if (s_Gpu.bShaderFailed)
		return false;
	if (s_Gpu.ps && s_Gpu.cb && s_Gpu.lutSampler)
		return true;

	s_Gpu.device = pDevice;

	R2LookCompileRequest req;
	req.svSourceName = "r2look_hdr_post.hlsl";
	req.svSource = s_szHdrPostHlsl;
	req.pszEntry = "PSMain";
	req.pszProfile = "ps_5_0";
	const R2LookCompileResult compiled = R2Look_CompileHlsl(req);
	if (!compiled.bOk || compiled.dxbc.empty())
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: pixel shader compile failed (%s); falling back to native Engine_Post\n",
			compiled.svMessages.c_str());
		s_Gpu.bShaderFailed = true;
		return false;
	}

	if (FAILED(pDevice->CreatePixelShader(compiled.dxbc.data(), compiled.dxbc.size(), nullptr, &s_Gpu.ps)))
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: CreatePixelShader failed; falling back to native Engine_Post\n");
		s_Gpu.bShaderFailed = true;
		return false;
	}

	D3D11_BUFFER_DESC cbDesc = {};
	cbDesc.ByteWidth = sizeof(HdrPostConstants_t);
	cbDesc.Usage = D3D11_USAGE_DEFAULT;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Gpu.cb)))
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: CreateBuffer(cb4) failed; falling back to native Engine_Post\n");
		s_Gpu.bShaderFailed = true;
		return false;
	}

	D3D11_SAMPLER_DESC sampDesc = {};
	sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(pDevice->CreateSamplerState(&sampDesc, &s_Gpu.lutSampler)))
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: CreateSamplerState failed; falling back to native Engine_Post\n");
		s_Gpu.bShaderFailed = true;
		return false;
	}

	return true;
}

bool HdrPost_ReadFileBytes(const char* const pszPath, std::vector<uint8>& outBytes)
{
	outBytes.clear();
	if (!g_pFullFileSystem || !pszPath || !pszPath[0])
		return false;

	IFileHandle* const pHandle = g_pFullFileSystem->OpenEx(pszPath, "rb", 0, "GAME", nullptr);
	if (!pHandle)
		return false;

	const int64 nSize = pHandle->Size();
	if (nSize != static_cast<int64>(RAW_HDR_FILE_BYTES))
	{
		g_pFullFileSystem->Close(pHandle);
		return false;
	}

	outBytes.resize(RAW_HDR_FILE_BYTES);
	const int64 nRead = pHandle->Read(outBytes.data(), static_cast<int64>(outBytes.size()), static_cast<int64>(outBytes.size()));
	g_pFullFileSystem->Close(pHandle);
	return nRead == static_cast<int64>(RAW_HDR_FILE_BYTES);
}

void HdrPost_EnsureMapLut(ID3D11Device* const pDevice)
{
	char szLevel[CModelLoader::LEVEL_NAME_SIZE];
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));
	const std::string svMap = szLevel;

	if (svMap != s_Gpu.svLutMap)
	{
		HdrPost_ReleaseLut();
		s_Gpu.svLutMap = svMap;
	}
	if (s_Gpu.bLutAttempted || svMap.empty())
		return;

	s_Gpu.bLutAttempted = true;

	// Strip optional leading "maps/" and trailing ".bsp" if present.
	std::string svBase = svMap;
	const size_t nSlash = svBase.find_last_of("/\\");
	if (nSlash != std::string::npos)
		svBase.erase(0, nSlash + 1);
	if (svBase.size() > 4 && _stricmp(svBase.c_str() + svBase.size() - 4, ".bsp") == 0)
		svBase.resize(svBase.size() - 4);

	const std::string candidates[] =
	{
		"materials/correction/" + svBase + ".raw_hdr",
		"materials/correction/" + svBase + "_hdr.raw_hdr",
	};

	std::vector<uint8> rawBytes;
	std::string svFoundPath;
	for (const std::string& svCandidate : candidates)
	{
		if (HdrPost_ReadFileBytes(svCandidate.c_str(), rawBytes))
		{
			svFoundPath = svCandidate;
			break;
		}
	}

	if (svFoundPath.empty())
		return;

	uint32 nVersion = 0;
	memcpy(&nVersion, rawBytes.data(), sizeof(nVersion));
	if (nVersion != RAW_HDR_VERSION)
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: '%s' has unsupported version %u (expected %u)\n",
			svFoundPath.c_str(), nVersion, RAW_HDR_VERSION);
		return;
	}

	D3D11_TEXTURE3D_DESC texDesc = {};
	texDesc.Width = RAW_HDR_DIM;
	texDesc.Height = RAW_HDR_DIM;
	texDesc.Depth = RAW_HDR_DIM;
	texDesc.MipLevels = 1;
	texDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
	texDesc.Usage = D3D11_USAGE_IMMUTABLE;
	texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = rawBytes.data() + 4;
	initData.SysMemPitch = RAW_HDR_ROW_PITCH;
	initData.SysMemSlicePitch = RAW_HDR_SLICE_PITCH;

	ComPtr<ID3D11Texture3D> pTex;
	if (FAILED(pDevice->CreateTexture3D(&texDesc, &initData, &pTex)))
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: CreateTexture3D failed for '%s'\n", svFoundPath.c_str());
		return;
	}

	ComPtr<ID3D11ShaderResourceView> pSrv;
	if (FAILED(pDevice->CreateShaderResourceView(pTex.Get(), nullptr, &pSrv)))
	{
		Warning(eDLL_T::MS, "r2port_hdr_post: CreateShaderResourceView failed for '%s'\n", svFoundPath.c_str());
		return;
	}

	s_Gpu.lutTex = std::move(pTex);
	s_Gpu.lutSrv = std::move(pSrv);
	s_Gpu.svLutPath = std::move(svFoundPath);
	s_Gpu.bLutValid = true;
	Msg(eDLL_T::MS, "r2port_hdr_post: loaded 33^3 ST.2084 PQ HDR LUT '%s'\n", s_Gpu.svLutPath.c_str());
}

bool HdrPost_IsBoundRtvSrgb(ID3D11DeviceContext* const pContext)
{
	ID3D11RenderTargetView* pRtv = nullptr;
	pContext->OMGetRenderTargets(1, &pRtv, nullptr);
	if (!pRtv)
		return false;

	D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
	pRtv->GetDesc(&rtvDesc);
	pRtv->Release();

	switch (rtvDesc.Format)
	{
	case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
	case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
	case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
		return true;
	default:
		return false;
	}
}

void HdrPost_Status_f(const CCommand&)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	Msg(eDLL_T::MS,
		"r2port_hdr_post: pack=%s enabled=%d active=%d draws=%llu mode=%d fb_blend=%.2f linear_end=%.2f "
		"wide_bloom=%.2f bloom_gain=%.2f exposure=%.2f pq_lut=%s (%s) shader_failed=%d\n",
		pPack ? pPack->svId.c_str() : "native",
		r2port_hdr_post.GetBool() ? 1 : 0,
		s_bActiveLastFrame.load(std::memory_order_relaxed) ? 1 : 0,
		static_cast<unsigned long long>(s_nDraws.load(std::memory_order_relaxed)),
		r2port_hdr_tonemap.GetInt(),
		r2port_hdr_fb_blend.GetFloat(),
		r2port_hdr_linear_end.GetFloat(),
		r2port_hdr_wide_bloom.GetFloat(),
		r2port_hdr_bloom_gain.GetFloat(),
		r2port_hdr_exposure.GetFloat(),
		s_Gpu.bLutValid ? "loaded" : "none",
		s_Gpu.svLutPath.empty() ? "-" : s_Gpu.svLutPath.c_str(),
		s_Gpu.bShaderFailed ? 1 : 0);
}

ConCommand r2port_hdr_post_status("r2port_hdr_post_status", &HdrPost_Status_f,
	"Print r2port_hdr_post status (Apex Frostbite tonemap, ST.2084 PQ LUT, dual-layer bloom).", FCVAR_RELEASE);

} // namespace

bool R2LookHdrPost_IsActive()
{
	return s_bActiveLastFrame.load(std::memory_order_acquire);
}

//-----------------------------------------------------------------------------
// Purpose: Engine_Post::Draw detour (materialsystem_dx11.dll + 0x784D0).
//          Runs the native setup (so CBufEnginePost at b1, VS, and t0..t9
//          staging remain exact), then swaps the PS to our Apex HDR shader
//          and stages our 33^3 PQ LUT at t12 + constants at b4 when a
//          converted-map shader pack is active.
//-----------------------------------------------------------------------------
DECLARE_HOOK(R2LookHdrPost_EnginePostDraw,
	"materialsystem_dx11.dll + 0x784D0 : 48 8B C4 53 57 41 54 41 56 41 57 48 81 EC 90 00 00 00",
	[](auto& hook, void* pShader, void* pPass, void* pRenderState, void* pDynState) -> uint32
{
	const uint32 nFlags = hook.Original(pShader, pPass, pRenderState, pDynState);

	// Optional depth-of-field pass (#32): runs on the render thread for both
	// stock Titanfall 1 maps and converted maps before Engine_Post tonemaps
	// _rt_FullFrameFB (staged PS slot 1).
	if (g_ppD3DDevice && g_ppD3DImmediateContext && s_ppStagedPsSrvs && s_pnStagedPsCount)
	{
		R2LookDof_ApplyToStagedFramebuffer(
			*g_ppD3DDevice, *g_ppD3DImmediateContext, s_ppStagedPsSrvs, *s_pnStagedPsCount);
	}

	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	const int nHdrPostMode = r2port_hdr_post.GetInt();
	if (!pPack || nHdrPostMode <= 0 || !g_ppD3DDevice || !g_ppD3DImmediateContext || !s_ppCurrentPixelShader)
	{
		s_bActiveLastFrame.store(false, std::memory_order_release);
		return nFlags;
	}

	// Avoid overriding specialized vomit/refract screen-effect combos so native effects keep working.
	if ((nFlags & ENGINEPOST_FLAG_VOMIT) != 0u)
	{
		s_bActiveLastFrame.store(false, std::memory_order_release);
		return nFlags;
	}

	ID3D11Device* const pDevice = *g_ppD3DDevice;
	ID3D11DeviceContext* const pContext = *g_ppD3DImmediateContext;
	if (!pDevice || !pContext)
	{
		s_bActiveLastFrame.store(false, std::memory_order_release);
		return nFlags;
	}

	char szLevel[CModelLoader::LEVEL_NAME_SIZE]{};
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));
	const bool bIsApexMap = szLevel[0] != '\0' && R5Provider_IsApexMap(szLevel);

	if (r2port_hdr_lut.GetBool())
		HdrPost_EnsureMapLut(pDevice);

	const bool bUsePqLut = r2port_hdr_lut.GetBool() && s_Gpu.bLutValid && s_Gpu.lutSrv != nullptr;

	// Scope HDR Engine_Post to Apex/R5 maps or maps with a .raw_hdr PQ LUT unless
	// explicitly forced (r2port_hdr_post 2). Titanfall 2 (R2) maps use TFO's native
	// Engine_Post + legacy r2look_postfx display curve by default.
	if (nHdrPostMode < 2 && !bIsApexMap && !bUsePqLut)
	{
		s_bActiveLastFrame.store(false, std::memory_order_release);
		return nFlags;
	}

	if (!HdrPost_EnsureDeviceObjects(pDevice))
	{
		s_bActiveLastFrame.store(false, std::memory_order_release);
		return nFlags;
	}
	// Stage the 33^3 ST.2084 PQ LUT at t12 / s12 through TFO's PS staging arrays
	// (flushed by FlushPS immediately before DrawIndexed).
	if (bUsePqLut && s_ppStagedPsSrvs && s_ppStagedPsSamplers && s_pnStagedPsCount)
	{
		const uint32 nPrevCount = *s_pnStagedPsCount;
		for (uint32 i = nPrevCount; i < PS_HDR_LUT_SLOT; ++i)
		{
			s_ppStagedPsSrvs[i] = nullptr;
			s_ppStagedPsSamplers[i] = nullptr;
		}
		s_ppStagedPsSrvs[PS_HDR_LUT_SLOT] = s_Gpu.lutSrv.Get();
		s_ppStagedPsSamplers[PS_HDR_LUT_SLOT] = s_Gpu.lutSampler.Get();
		if (*s_pnStagedPsCount <= PS_HDR_LUT_SLOT)
			*s_pnStagedPsCount = PS_HDR_LUT_SLOT + 1u;
	}

	// Count active legacy 32^3 CC volumes in case no .raw_hdr is present on disk.
	uint32 nLegacyCc = 0u;
	if (!bUsePqLut && s_ppStagedPsSrvs)
	{
		for (uint32 i = 0u; i < 3u; ++i)
		{
			if (s_ppStagedPsSrvs[3u + i] != nullptr)
				nLegacyCc = i + 1u;
		}
	}

	HdrPostConstants_t cb = {};
	cb.flLinearEnd = std::clamp(r2port_hdr_linear_end.GetFloat(), 0.05f, 0.95f);
	cb.flFbBlend = std::clamp(r2port_hdr_fb_blend.GetFloat(), 0.0f, 1.0f);
	cb.flWideBloomScale = std::max(0.0f, r2port_hdr_wide_bloom.GetFloat());
	cb.flBloomGain = std::max(0.0f, r2port_hdr_bloom_gain.GetFloat());
	cb.flLutWeight = bUsePqLut ? 1.0f : 0.0f;
	cb.flExposureScale = std::clamp(r2port_hdr_exposure.GetFloat(), 0.1f, 4.0f);
	cb.flTonemapMode = static_cast<float>(std::clamp(r2port_hdr_tonemap.GetInt(), TONEMAP_MODE_SIMPLE, TONEMAP_MODE_BLENDED));
	cb.flLegacyCcCount = static_cast<float>(nLegacyCc);
	cb.flSrgbWrite = HdrPost_IsBoundRtvSrgb(pContext) ? 1.0f : 0.0f;
	cb.flFlags = static_cast<float>(nFlags);

	pContext->UpdateSubresource(s_Gpu.cb.Get(), 0, nullptr, &cb, 0, 0);
	ID3D11Buffer* const pCb = s_Gpu.cb.Get();
	pContext->PSSetConstantBuffers(PS_HDR_CB_SLOT, 1, &pCb);

	// Swap pixel shader and invalidate TFO's PS cache so the next non-Engine_Post
	// draw call always rebinds its own stock pixel shader cleanly.
	pContext->PSSetShader(s_Gpu.ps.Get(), nullptr, 0);
	*s_ppCurrentPixelShader = s_Gpu.ps.Get();

	s_bActiveLastFrame.store(true, std::memory_order_release);
	s_nDraws.fetch_add(1, std::memory_order_relaxed);

	if (!s_bLoggedFirst)
	{
		s_bLoggedFirst = true;
		Msg(eDLL_T::MS, "r2port_hdr_post: active on '%s' (mode=%d fb_blend=%.2f linear_end=%.2f pq_lut=%s srgb_rtv=%d)\n",
			s_Gpu.svLutMap.c_str(), r2port_hdr_tonemap.GetInt(), cb.flFbBlend, cb.flLinearEnd,
			bUsePqLut ? s_Gpu.svLutPath.c_str() : "none", cb.flSrgbWrite > 0.5f ? 1 : 0);
	}

	return nFlags;
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VR2LookHdrPostPatches, [](CModule& module)
{
	// Verified RIP-relative globals in materialsystem_dx11.dll:
	//   0x788FF: mov rdx, cs:qword_1802A2240 (cached active ID3D11PixelShader*)
	//   0x613C6: mov ecx, cs:dword_1801C4040 (staged PS SRV/Sampler count)
	//   0x613E6: lea r9,  qword_1801C3F80    (staged PS SRV array, 16 slots)
	//   0x613FF: lea r9,  qword_1801C3F00    (staged PS Sampler array, 16 slots)
	s_ppCurrentPixelShader = Module_CheckedRVA(module, 0x788FF,
		"48 8B 15 3A 99 22 00 45 33 C0 48 8B 01 FF 50 48").ResolveRelativeAddress(3, 7).RCast<ID3D11PixelShader**>();
	s_pnStagedPsCount = Module_CheckedRVA(module, 0x613C6,
		"8B 0D 74 2C 16 00 39 0D 72 2C 16 00").ResolveRelativeAddress(2, 6).RCast<uint32*>();
	s_ppStagedPsSrvs = Module_CheckedRVA(module, 0x613E6,
		"4C 8D 0D 93 2B 16 00 44 8B C3 33 D2 48 8B").ResolveRelativeAddress(3, 7).RCast<ID3D11ShaderResourceView**>();
	s_ppStagedPsSamplers = Module_CheckedRVA(module, 0x613FF,
		"4C 8D 0D FA 2A 16 00 44 8B C3 33 D2 48 8B").ResolveRelativeAddress(3, 7).RCast<ID3D11SamplerState**>();

	ShaderDevice_AddShutdownCallback([]
	{
		HdrPost_ResetAll();
	});

	CModelLoader::AddLevelCallback([](const char* /*pszMapName*/, bool /*bConverted*/)
	{
		// Level transitions happen on the loading/main thread before the next frame;
		// force re-probe of the new map's .raw_hdr on the render thread.
		s_bActiveLastFrame.store(false, std::memory_order_release);
		s_bLoggedFirst = false;
	});
});
