//=============================================================================//
//
// Purpose: Screen-space CSM volumetric sun-shaft lighting for converted maps
//          (Apex `VolumetricLighting_Draw` equivalent).
//
// Hooks materialsystem_dx11.dll+0x6C7A0 (the post-scene pre-postprocess pass
// invoked from CViewRender::ViewDrawScene via CMatRenderContext vtable+456 on
// the D3D11 render thread). On converted maps with an active shader pack and
// CSM enabled, runs:
//   1. Half-res Bayer-dithered raymarch along the view ray up to distFalloff,
//      sampling TFO's live CSM shadow atlas via SampleCmpLevelZero with the
//      exact 3-cascade transform from cb2[14..22] and Henyey-Greenstein phase.
//   2. Two separable depth-aware bilateral blur passes at half resolution.
//   3. Fullscreen additive HDR composite into the scene render target (scaled
//      by TFO's live auto-exposure buffer at t16 when bound).
//
// Zero work on menu or stock R1 maps; full D3D11 state save/restore; MSAA-safe
// depth read; clean release on level change and device shutdown.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cmd.h"
#include "engine/modelloader.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_volumetric.h"
#include "materialsystem/r2look_static_shadow.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace
{
// Verified materialsystem_dx11.dll RVAs (TFO 2017 build):
// - 0x6C7A0: post-scene pre-postprocess pass (CMatRenderContext vtable+456)
// - 0x68E00: standard/handle texture table lookup (used by HBAO+ 0x6CD50)
// - 0x1C1DB0: active scene color ID3D11RenderTargetView*
// - 0x1D2938: CSM enabled / cascade info dword + 0x1D2940..0x1D29CF (9 float4s)
// - 0x1D29D0: active CSM ITexture* (vtable+360 returns uint16 texture handle)
// - 0x29B8B4: matrix stack indices (low u32 = view idx, high u32 = proj idx)
// - 0x29B8C0: view matrix stack (4x4 float, row-major VMatrix)
// - 0x29BAC0: projection matrix stack (4x4 float, row-major VMatrix)
// - 0x29BFAC: cb2 CPU shadow (cb2[0] camPos, cb2[12].yzw sunColor, cb2[13].xyz sunDir)
// - 0x2B14B8: texture slot table pointer
constexpr QWORD MATSYS_ACTIVE_RTV_RVA = 0x1C1DB0;
constexpr QWORD MATSYS_CSM_CONSTANTS_RVA = 0x1D2940;
constexpr QWORD MATSYS_CSM_TEXTURE_RVA = 0x1D29D0;
constexpr QWORD MATSYS_MATRIX_IDX_RVA = 0x29B8B4;
constexpr QWORD MATSYS_VIEW_STACK_RVA = 0x29B8C0;
constexpr QWORD MATSYS_PROJ_STACK_RVA = 0x29BAC0;
constexpr QWORD MATSYS_CB2_SHADOW_RVA = 0x29BFAC;
constexpr QWORD MATSYS_TEX_TABLE_RVA = 0x2B14B8;
constexpr uint16 MATSYS_DEPTH_TEX_HANDLE = 23; // TEXTURE_FRAME_BUFFER_FULL_DEPTH
constexpr ptrdiff_t MATSYS_ITEXTURE_GETHANDLE_VTABLE_OFFSET = 360;

constexpr UINT VOL_MIN_DIM = 64;
constexpr UINT VOL_MAX_DIM = 8192;
constexpr float VOL_DEFAULT_DIST_FALLOFF = 1500.0f;
constexpr float VOL_DEFAULT_SCATTER = 0.78f;
constexpr float VOL_DEFAULT_IN_SHADOW_SCATTER = 0.0f;
constexpr UINT VOL_CB_SLOT = 0;
constexpr UINT VOL_TONEMAP_SRV_SLOT = 16;

static ConVar r2port_volumetric_lighting("r2port_volumetric_lighting", "1",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Screen-space CSM volumetric sun shafts on converted maps: 1 = enabled, 0 = off.",
	true, 0.0f, true, 1.0f);
static ConVar r2port_volumetric_intensity("r2port_volumetric_intensity", "0.08",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Intensity of CSM volumetric sun shafts on converted maps (default 0.08 with 1/(4*pi) HG normalization).",
	true, 0.0f, true, 2.0f);
static ConVar r2port_volumetric_steps("r2port_volumetric_steps", "10",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Raymarch step count for CSM volumetric sun shafts (4..32, default 10).",
	true, 4.0f, true, 32.0f);
static ConVar r2port_volumetric_dist("r2port_volumetric_dist", "1500",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Maximum volumetric raymarch distance in world units (Apex default 1500).",
	true, 200.0f, true, 8000.0f);
static ConVar r2port_volumetric_scatter("r2port_volumetric_scatter", "0.78",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Henyey-Greenstein forward scattering anisotropy g (-0.5..0.95).",
	true, -0.5f, true, 0.95f);

struct alignas(16) VolumetricCB_t
{
	float invViewProj[16];     // clip -> camera-relative world position (row-major)
	float csm[9][4];           // exact cb2[14..22] CSM cascade constants
	float sunDir[4];           // xyz = direction toward sun (unit), w = distFalloff
	float sunColor[4];         // rgb = volumetric tint * intensity, w = invSteps
	float scatterParams[4];    // x = g, y = inShadowScatter, z = steps, w = frameIndex
	float screenParams[4];     // xy = fullSize, zw = halfSize
	float invHalfAndBlur[4];   // xy = 1/halfSize, zw = blurDir
	float depthParams[4];      // x = proj[2][2], y = proj[2][3], z = tonemapBound (0/1), w = 0
};
static_assert(sizeof(VolumetricCB_t) % 16 == 0);

static const char s_szVolumetricHLSL[] = R"HLSL(
cbuffer VolCB : register(b0)
{
	row_major float4x4 g_InvViewProj;
	float4 g_Csm[9];
	float4 g_SunDirAndDist;     // xyz = sunDir, w = distFalloff
	float4 g_SunColorAndInvN;   // rgb = color * intensity, w = 1/steps
	float4 g_ScatterParams;     // x = g, y = inShadowScatter, z = steps, w = frameIdx
	float4 g_ScreenParams;      // xy = fullSize, zw = halfSize
	float4 g_InvHalfAndBlur;    // xy = 1/halfSize, zw = blurDir
	float4 g_DepthParams;       // x = proj22, y = proj23, z = tonemapBound
};

#if VOL_MSAA
Texture2DMS<float, VOL_MSAA> g_DepthTex : register(t0);
#else
Texture2D<float> g_DepthTex : register(t0);
#endif
Texture2D<float> g_CsmAtlas : register(t1);
Texture2D<float4> g_VolSrc : register(t2);

#if VOL_TONEMAP
struct TonemapElement { float c_lightScale; uint c_historyPos; float c_hist[10]; };
StructuredBuffer<TonemapElement> g_Tonemap : register(t16);
#endif

SamplerState g_LinearClamp : register(s0);
SamplerComparisonState g_CsmCmp : register(s1);

struct VSOut
{
	float4 pos : SV_Position;
	float2 uv : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
	float2 p = float2((id << 1) & 2, id & 2);
	VSOut o;
	o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0);
	o.uv = float2(p.x, 1.0 - p.y);
	return o;
}

float LoadSceneDepth(int2 fullCoord)
{
	fullCoord = clamp(fullCoord, int2(0, 0), int2(g_ScreenParams.xy) - int2(1, 1));
#if VOL_MSAA
	return g_DepthTex.Load(fullCoord, 0);
#else
	return g_DepthTex.Load(int3(fullCoord, 0));
#endif
}

float SampleCsmVisibility(float3 camRelPos)
{
	// Matches TFO LightmappedGeneric CSM transform (cb2[14..22] -> g_Csm[0..8]).
	float3 p = camRelPos.x * g_Csm[1].xyz + g_Csm[0].xyz;
	p = camRelPos.y * g_Csm[2].xyz + p;
	p = camRelPos.z * g_Csm[3].xyz + p;

	float4 q = p.xyxy * g_Csm[4] + g_Csm[5];
	float2 c0 = saturate(abs(p.xy) * g_Csm[2].w + g_Csm[3].w);
	float4 c1 = saturate(abs(q) * g_Csm[2].w + g_Csm[3].w);
	float3 m = float3(c0.y * c0.x, c1.y * c1.x, c1.w * c1.z);

	float3 f = (m > 0.0) ? 1.0 : 0.0;
	f.y = f.y - f.y * f.x;
	float s01 = f.y + f.x;
	f.z = f.z - f.z * s01;
	float wsel = dot(m, f);

	if (wsel <= 0.0001)
		return 1.0;

	float2 uv0 = p.xy * g_Csm[6].xy + g_Csm[6].zw;
	float4 a12 = q * g_Csm[7] + g_Csm[8];
	float2 uv = f.x * uv0 + f.y * a12.xy + f.z * a12.zw;
	float lit = g_CsmAtlas.SampleCmpLevelZero(g_CsmCmp, uv, p.z).x;
	return lerp(1.0, lit, wsel);
}

// 4x4 Bayer matrix normalized to [0, 1), matching Apex VolumetricLighting_Draw dither pattern.
float Bayer4x4(int2 p, float frameIdx)
{
	static const float kBayer[16] = {
		 0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
		12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
		 3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
		15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
	};
	int idx = ((p.x & 3) + ((p.y & 3) << 2) + int(frameIdx)) & 15;
	return kBayer[idx];
}

// Physically normalized Henyey-Greenstein phase function (integral over 4*pi steradians = 1).
float PhaseHG(float cosTheta, float g)
{
	float g2 = g * g;
	float denom = max(1.0 + g2 - 2.0 * g * cosTheta, 0.02);
	return (1.0 - g2) / (12.5663706 * pow(denom, 1.5));
}

float4 PSRaymarch(VSOut i) : SV_Target
{
	int2 halfCoord = int2(i.pos.xy);
	int2 fullCoord = min(halfCoord * 2 + int2(1, 1), int2(g_ScreenParams.xy) - int2(1, 1));
	float hwDepth = LoadSceneDepth(fullCoord);

	float2 ndc = float2(i.uv.x * 2.0 - 1.0, (1.0 - i.uv.y) * 2.0 - 1.0);
	float4 worldH = mul(g_InvViewProj, float4(ndc, hwDepth, 1.0));
	float wSign = (worldH.w >= 0.0) ? 1.0 : -1.0;
	float3 camToSurf = worldH.xyz / max(abs(worldH.w), 1e-5) * wSign;

	float surfDist = length(camToSurf);
	float3 rayDir = camToSurf / max(surfDist, 1e-4);

	float maxDist = g_SunDirAndDist.w;
	float marchDist = min(surfDist, maxDist);
	// Suppress viewmodel depth (0..0.1 -> very close to camera) and distant sky washout cleanly.
	if (marchDist < 12.0 || hwDepth < 0.0001)
		return float4(0.0, 0.0, 0.0, hwDepth);

	float cosTheta = dot(rayDir, g_SunDirAndDist.xyz);
	// Physically normalized HG peaks around ~1.0 in strong forward scatter without bleaching midground silhouettes.
	float phase = min(PhaseHG(cosTheta, g_ScatterParams.x), 1.0);

	int steps = int(g_ScatterParams.z + 0.5);
	float invSteps = g_SunColorAndInvN.w;
	float jitter = Bayer4x4(halfCoord, g_ScatterParams.w);
	float inShadow = g_ScatterParams.y;

	float accum = 0.0;
	[loop]
	for (int s = 0; s < steps; ++s)
	{
		float frac = (float(s) + jitter) * invSteps;
		float t = frac * marchDist;
		float3 samplePos = rayDir * t;
		float vis = SampleCsmVisibility(samplePos);
		float scatter = lerp(inShadow, 1.0, vis);
		// Distance attenuation matching Apex distFalloff envelope.
		float atten = 1.0 - saturate(t / maxDist);
		accum += scatter * (0.35 + 0.65 * atten);
	}

	float distFrac = saturate(marchDist / maxDist);
	float density = (accum * invSteps) * distFrac * phase;
	// Subtle angular halo bias so shafts stay crisp across canyons and hangars.
	float3 shaft = g_SunColorAndInvN.rgb * density;
	return float4(shaft, hwDepth);
}

float4 PSBlur(VSOut i) : SV_Target
{
	// 5-tap bilateral depth-aware separable blur at half resolution.
	static const float kWeights[5] = { 0.0625, 0.25, 0.375, 0.25, 0.0625 };
	float4 center = g_VolSrc.SampleLevel(g_LinearClamp, i.uv, 0);
	float centerDepth = center.a;
	float2 stepUv = g_InvHalfAndBlur.xy * g_InvHalfAndBlur.zw;

	float3 sumColor = center.rgb * kWeights[2];
	float sumW = kWeights[2];

	[unroll]
	for (int k = -2; k <= 2; ++k)
	{
		if (k == 0) continue;
		float2 uv = clamp(i.uv + stepUv * float(k), g_InvHalfAndBlur.xy * 0.5, 1.0 - g_InvHalfAndBlur.xy * 0.5);
		float4 s = g_VolSrc.SampleLevel(g_LinearClamp, uv, 0);
		float dDiff = abs(s.a - centerDepth);
		float depthW = exp(-dDiff * 400.0);
		float w = kWeights[k + 2] * depthW;
		sumColor += s.rgb * w;
		sumW += w;
	}

	return float4(sumColor / max(sumW, 1e-5), centerDepth);
}

float4 PSComposite(VSOut i) : SV_Target
{
	float3 vol = g_VolSrc.SampleLevel(g_LinearClamp, i.uv, 0).rgb;
#if VOL_TONEMAP
	// Match TFO's pre-postprocess HDR exposure scaling (tonemapGlobals[0].c_lightScale at t16).
	float lightScale = (g_DepthParams.z > 0.5) ? clamp(g_Tonemap[0].c_lightScale, 0.05, 16.0) : 1.0;
#else
	float lightScale = 1.0;
#endif
	return float4(vol * lightScale, 0.0);
}
)HLSL";

struct VolumetricDevice_t
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> psRaymarch;
	ComPtr<ID3D11PixelShader> psRaymarchMsaa;
	ComPtr<ID3D11PixelShader> psBlur;
	ComPtr<ID3D11PixelShader> psComposite;
	ComPtr<ID3D11Buffer> cb;
	ComPtr<ID3D11SamplerState> linearSampler;
	ComPtr<ID3D11SamplerState> csmCmpSampler;
	ComPtr<ID3D11BlendState> blendReplace;
	ComPtr<ID3D11BlendState> blendAdditive;
	ComPtr<ID3D11DepthStencilState> depthOff;
	ComPtr<ID3D11RasterizerState> rasterNoCull;

	ComPtr<ID3D11Texture2D> halfTexA;
	ComPtr<ID3D11RenderTargetView> halfRtvA;
	ComPtr<ID3D11ShaderResourceView> halfSrvA;
	ComPtr<ID3D11Texture2D> halfTexB;
	ComPtr<ID3D11RenderTargetView> halfRtvB;
	ComPtr<ID3D11ShaderResourceView> halfSrvB;
	UINT halfW = 0;
	UINT halfH = 0;
	UINT msaaCompiledSamples = 0;

	ID3D11Texture2D* cachedDepthTex = nullptr;
	ComPtr<ID3D11ShaderResourceView> cachedDepthSrv;
	UINT depthSamples = 1;

	uint32 frameCounter = 0;
	bool valid = false;
	bool failed = false;
};

static VolumetricDevice_t s_Vol;
static const ShaderPackSettings_t* s_pVolPack = nullptr;
static std::atomic<uint64> s_nVolDraws{ 0 };
static std::atomic<const char*> s_pszVolState{ "idle" };

static void Vol_SetState(const char* pszState, const bool bWarn)
{
	if (s_pszVolState.exchange(pszState, std::memory_order_relaxed) != pszState && bWarn)
		Warning(eDLL_T::MS, "r2port_volumetric: %s\n", pszState);
}

static pD3DCompile Vol_GetCompiler()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hMod = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return hMod ? reinterpret_cast<pD3DCompile>(GetProcAddress(hMod, "D3DCompile")) : nullptr;
	}();
	return s_pfnCompile;
}

static ComPtr<ID3DBlob> Vol_Compile(const char* pszEntry, const char* pszProfile, const UINT nMsaaSamples, const bool bTonemap = false)
{
	const pD3DCompile pfnCompile = Vol_GetCompiler();
	if (!pfnCompile)
	{
		Vol_SetState("d3dcompiler_47.dll unavailable", true);
		return nullptr;
	}

	char szMsaa[16];
	std::snprintf(szMsaa, sizeof(szMsaa), "%u", nMsaaSamples);
	const D3D_SHADER_MACRO macros[] = {
		{ "VOL_MSAA", szMsaa },
		{ "VOL_TONEMAP", bTonemap ? "1" : "0" },
		{ nullptr, nullptr }
	};

	ComPtr<ID3DBlob> code;
	ComPtr<ID3DBlob> errors;
	const HRESULT hr = pfnCompile(s_szVolumetricHLSL, sizeof(s_szVolumetricHLSL) - 1, "r2look_volumetric",
		macros, nullptr, pszEntry, pszProfile,
		D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
	if (FAILED(hr) || !code)
	{
		const char* pszErr = errors ? static_cast<const char*>(errors->GetBufferPointer()) : "";
		Warning(eDLL_T::MS, "r2port_volumetric: %s (%s) compile failed (0x%08lX): %s\n",
			pszEntry, pszProfile, static_cast<unsigned long>(hr), pszErr);
		return nullptr;
	}
	return code;
}

static bool Vol_EnsureDevice(ID3D11Device* pDevice)
{
	if (s_Vol.failed)
		return false;
	if (s_Vol.valid && s_Vol.device.Get() == pDevice)
		return true;

	R2LookVolumetric_Release();
	s_Vol.device = pDevice;

	const bool bFl11 = pDevice->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0;
	const ComPtr<ID3DBlob> vsBlob = Vol_Compile("VSMain", "vs_4_0", 0);
	const ComPtr<ID3DBlob> psRayBlob = Vol_Compile("PSRaymarch", "ps_4_0", 0);
	const ComPtr<ID3DBlob> psBlurBlob = Vol_Compile("PSBlur", "ps_4_0", 0);
	const ComPtr<ID3DBlob> psCompBlob = Vol_Compile("PSComposite", bFl11 ? "ps_5_0" : "ps_4_0", 0, bFl11);
	if (!vsBlob || !psRayBlob || !psBlurBlob || !psCompBlob)
	{
		s_Vol.failed = true;
		return false;
	}

	if (FAILED(pDevice->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &s_Vol.vs))
		|| FAILED(pDevice->CreatePixelShader(psRayBlob->GetBufferPointer(), psRayBlob->GetBufferSize(), nullptr, &s_Vol.psRaymarch))
		|| FAILED(pDevice->CreatePixelShader(psBlurBlob->GetBufferPointer(), psBlurBlob->GetBufferSize(), nullptr, &s_Vol.psBlur))
		|| FAILED(pDevice->CreatePixelShader(psCompBlob->GetBufferPointer(), psCompBlob->GetBufferSize(), nullptr, &s_Vol.psComposite)))
	{
		s_Vol.failed = true;
		Vol_SetState("failed to create D3D11 shaders", true);
		return false;
	}

	D3D11_BUFFER_DESC cbDesc{};
	cbDesc.ByteWidth = sizeof(VolumetricCB_t);
	cbDesc.Usage = D3D11_USAGE_DEFAULT;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	D3D11_SAMPLER_DESC linDesc{};
	linDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	linDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	linDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	linDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	linDesc.MaxLOD = D3D11_FLOAT32_MAX;

	D3D11_SAMPLER_DESC cmpDesc{};
	cmpDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
	cmpDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	cmpDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	cmpDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	cmpDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
	cmpDesc.MaxLOD = D3D11_FLOAT32_MAX;

	D3D11_BLEND_DESC repDesc{};
	repDesc.RenderTarget[0].BlendEnable = FALSE;
	repDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	D3D11_BLEND_DESC addDesc{};
	addDesc.RenderTarget[0].BlendEnable = TRUE;
	addDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	addDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	addDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	addDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	addDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	addDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	addDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED
		| D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;

	D3D11_DEPTH_STENCIL_DESC dsDesc{};
	dsDesc.DepthEnable = FALSE;
	dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;

	D3D11_RASTERIZER_DESC rsDesc{};
	rsDesc.FillMode = D3D11_FILL_SOLID;
	rsDesc.CullMode = D3D11_CULL_NONE;
	rsDesc.DepthClipEnable = FALSE;

	if (FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Vol.cb))
		|| FAILED(pDevice->CreateSamplerState(&linDesc, &s_Vol.linearSampler))
		|| FAILED(pDevice->CreateSamplerState(&cmpDesc, &s_Vol.csmCmpSampler))
		|| FAILED(pDevice->CreateBlendState(&repDesc, &s_Vol.blendReplace))
		|| FAILED(pDevice->CreateBlendState(&addDesc, &s_Vol.blendAdditive))
		|| FAILED(pDevice->CreateDepthStencilState(&dsDesc, &s_Vol.depthOff))
		|| FAILED(pDevice->CreateRasterizerState(&rsDesc, &s_Vol.rasterNoCull)))
	{
		s_Vol.failed = true;
		Vol_SetState("failed to create D3D11 pipeline states", true);
		return false;
	}

	s_Vol.valid = true;
	return true;
}

static bool Vol_EnsureHalfTargets(ID3D11Device* pDevice, const UINT fullW, const UINT fullH)
{
	const UINT halfW = std::max(1u, fullW / 2);
	const UINT halfH = std::max(1u, fullH / 2);
	if (s_Vol.halfTexA && s_Vol.halfTexB && s_Vol.halfW == halfW && s_Vol.halfH == halfH)
		return true;

	s_Vol.halfTexA.Reset();
	s_Vol.halfRtvA.Reset();
	s_Vol.halfSrvA.Reset();
	s_Vol.halfTexB.Reset();
	s_Vol.halfRtvB.Reset();
	s_Vol.halfSrvB.Reset();

	D3D11_TEXTURE2D_DESC td{};
	td.Width = halfW;
	td.Height = halfH;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	if (FAILED(pDevice->CreateTexture2D(&td, nullptr, &s_Vol.halfTexA))
		|| FAILED(pDevice->CreateRenderTargetView(s_Vol.halfTexA.Get(), nullptr, &s_Vol.halfRtvA))
		|| FAILED(pDevice->CreateShaderResourceView(s_Vol.halfTexA.Get(), nullptr, &s_Vol.halfSrvA))
		|| FAILED(pDevice->CreateTexture2D(&td, nullptr, &s_Vol.halfTexB))
		|| FAILED(pDevice->CreateRenderTargetView(s_Vol.halfTexB.Get(), nullptr, &s_Vol.halfRtvB))
		|| FAILED(pDevice->CreateShaderResourceView(s_Vol.halfTexB.Get(), nullptr, &s_Vol.halfSrvB)))
	{
		Vol_SetState("failed to allocate half-res volumetric render targets", true);
		return false;
	}

	s_Vol.halfW = halfW;
	s_Vol.halfH = halfH;
	return true;
}

static bool Vol_EnsureMsaaShader(ID3D11Device* pDevice, const UINT samples)
{
	if (samples <= 1)
		return true;
	if (s_Vol.psRaymarchMsaa && s_Vol.msaaCompiledSamples == samples)
		return true;

	s_Vol.psRaymarchMsaa.Reset();
	const ComPtr<ID3DBlob> blob = Vol_Compile("PSRaymarch", "ps_4_0", samples);
	if (!blob || FAILED(pDevice->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &s_Vol.psRaymarchMsaa)))
		return false;

	s_Vol.msaaCompiledSamples = samples;
	return true;
}

// Lookup an ID3D11ShaderResourceView* from TFO's materialsystem texture table
// (exact logic verified in materialsystem_dx11.dll+0x68E00 and +0x6B0A0).
static ID3D11ShaderResourceView* Vol_LookupTextureSrv(const uint16 handle)
{
	if (handle == 0 || !g_MaterialSystemDll.IsLoaded())
		return nullptr;

	const uintptr_t* const pTablePtr = g_MaterialSystemDll.Offset(MATSYS_TEX_TABLE_RVA).RCast<const uintptr_t*>();
	if (!pTablePtr || !*pTablePtr)
		return nullptr;

	const uint32 idx = static_cast<uint32>(handle) - 1u;
	const uintptr_t* const pChunks = reinterpret_cast<const uintptr_t*>(*pTablePtr);
	const uintptr_t chunk = pChunks[idx >> 7];
	if (!chunk)
		return nullptr;

	const uint32 localIdx = idx & 0x7Fu;
	const uint64 maskWord = *reinterpret_cast<const uint64*>(chunk + 8ull * (localIdx >> 6));
	if (((maskWord >> (localIdx & 63u)) & 1ull) == 0)
		return nullptr;

	const uintptr_t entry = chunk + 8ull * (localIdx + 8ull * localIdx + 2ull);
	const uint16 flags = *reinterpret_cast<const uint16*>(entry + 52);
	ID3D11ShaderResourceView* const* ppSrv = reinterpret_cast<ID3D11ShaderResourceView* const*>(entry + 8);
	if (flags != 0)
		ppSrv = *reinterpret_cast<ID3D11ShaderResourceView* const* const*>(entry + 8);
	return ppSrv ? *ppSrv : nullptr;
}

static ID3D11ShaderResourceView* Vol_GetCsmSrv()
{
	if (!g_MaterialSystemDll.IsLoaded())
		return nullptr;
	void* const* ppCsmTex = g_MaterialSystemDll.Offset(MATSYS_CSM_TEXTURE_RVA).RCast<void* const*>();
	if (!ppCsmTex || !*ppCsmTex)
		return nullptr;
	void* const pCsmTex = *ppCsmTex;
	void** pVtable = *reinterpret_cast<void***>(pCsmTex);
	using GetHandleFn_t = uint16(__fastcall*)(void*, uint32);
	auto pfnGetHandle = reinterpret_cast<GetHandleFn_t>(pVtable[MATSYS_ITEXTURE_GETHANDLE_VTABLE_OFFSET / sizeof(void*)]);
	if (!pfnGetHandle)
		return nullptr;
	return Vol_LookupTextureSrv(pfnGetHandle(pCsmTex, 0));
}

static bool Vol_EnsureDepthSrv(ID3D11Device* pDevice, ID3D11DepthStencilView* pDsv, ID3D11ShaderResourceView*& outSrv, UINT& outSamples)
{
	// First try TFO's native depth SRV slot (TEXTURE_FRAME_BUFFER_FULL_DEPTH = 23),
	// falling back to creating a cached read-only SRV directly from the bound DSV
	// (worldborder_glow.cpp pattern) so MSAA and non-MSAA both work safely.
	if (ID3D11ShaderResourceView* pNativeDepth = Vol_LookupTextureSrv(MATSYS_DEPTH_TEX_HANDLE))
	{
		ComPtr<ID3D11Resource> res;
		pNativeDepth->GetResource(&res);
		ComPtr<ID3D11Texture2D> tex;
		if (res && SUCCEEDED(res.As(&tex)))
		{
			D3D11_TEXTURE2D_DESC td{};
			tex->GetDesc(&td);
			outSrv = pNativeDepth;
			outSamples = std::max(1u, td.SampleDesc.Count);
			return true;
		}
	}

	if (!pDsv)
		return false;

	ComPtr<ID3D11Resource> res;
	pDsv->GetResource(&res);
	ComPtr<ID3D11Texture2D> tex;
	if (!res || FAILED(res.As(&tex)))
		return false;

	if (tex.Get() == s_Vol.cachedDepthTex && s_Vol.cachedDepthSrv)
	{
		outSrv = s_Vol.cachedDepthSrv.Get();
		outSamples = s_Vol.depthSamples;
		return true;
	}

	D3D11_TEXTURE2D_DESC td{};
	tex->GetDesc(&td);
	if (!(td.BindFlags & D3D11_BIND_SHADER_RESOURCE) || td.ArraySize != 1)
		return false;

	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	switch (td.Format)
	{
	case DXGI_FORMAT_R24G8_TYPELESS:
	case DXGI_FORMAT_D24_UNORM_S8_UINT:
		srvDesc.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
		break;
	case DXGI_FORMAT_R32_TYPELESS:
	case DXGI_FORMAT_D32_FLOAT:
		srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
		break;
	case DXGI_FORMAT_R32G8X24_TYPELESS:
	case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
		srvDesc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
		break;
	default:
		return false;
	}

	if (td.SampleDesc.Count > 1)
	{
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
	}
	else
	{
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
	}

	ComPtr<ID3D11ShaderResourceView> srv;
	if (FAILED(pDevice->CreateShaderResourceView(tex.Get(), &srvDesc, &srv)))
		return false;

	s_Vol.cachedDepthTex = tex.Get();
	s_Vol.cachedDepthSrv = srv;
	s_Vol.depthSamples = std::max(1u, td.SampleDesc.Count);
	outSrv = s_Vol.cachedDepthSrv.Get();
	outSamples = s_Vol.depthSamples;
	return true;
}

// General 4x4 row-major matrix inversion (Gauss-Jordan with partial pivoting).
static bool Vol_Invert4x4(const float m[16], float invOut[16])
{
	double a[4][8]{};
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			a[r][c] = static_cast<double>(m[r * 4 + c]);
			a[r][c + 4] = (r == c) ? 1.0 : 0.0;
		}
	}

	for (int col = 0; col < 4; ++col)
	{
		int pivot = col;
		double best = std::fabs(a[col][col]);
		for (int r = col + 1; r < 4; ++r)
		{
			const double v = std::fabs(a[r][col]);
			if (v > best)
			{
				best = v;
				pivot = r;
			}
		}
		if (best < 1e-12)
			return false;
		if (pivot != col)
		{
			for (int c = 0; c < 8; ++c)
				std::swap(a[col][c], a[pivot][c]);
		}
		const double diag = a[col][col];
		for (int c = 0; c < 8; ++c)
			a[col][c] /= diag;
		for (int r = 0; r < 4; ++r)
		{
			if (r == col)
				continue;
			const double f = a[r][col];
			for (int c = 0; c < 8; ++c)
				a[r][c] -= f * a[col][c];
		}
	}

	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c)
			invOut[r * 4 + c] = static_cast<float>(a[r][c + 4]);
	return true;
}

static bool Vol_BuildConstants(const UINT fullW, const UINT fullH, const bool bTonemapBound, VolumetricCB_t& cb)
{
	if (!g_MaterialSystemDll.IsLoaded())
		return false;

	const uint32* const pMatIdx = g_MaterialSystemDll.Offset(MATSYS_MATRIX_IDX_RVA).RCast<const uint32*>();
	const uint32 viewIdx = pMatIdx[0] & 7u;
	const uint32 projIdx = pMatIdx[1] & 7u;

	const float* const pView = g_MaterialSystemDll.Offset(MATSYS_VIEW_STACK_RVA).RCast<const float*>() + viewIdx * 16;
	const float* const pProj = g_MaterialSystemDll.Offset(MATSYS_PROJ_STACK_RVA).RCast<const float*>() + projIdx * 16;

	// Build camera-relative ViewProj = Proj * ViewRotation (translation zeroed so
	// unprojecting NDC + depth yields camera-relative world position directly,
	// matching cb2[14..17] CSM input space).
	float viewRot[16]{};
	std::memcpy(viewRot, pView, sizeof(viewRot));
	viewRot[3] = 0.0f;
	viewRot[7] = 0.0f;
	viewRot[11] = 0.0f;
	viewRot[12] = 0.0f;
	viewRot[13] = 0.0f;
	viewRot[14] = 0.0f;
	viewRot[15] = 1.0f;

	float vp[16]{};
	for (int r = 0; r < 4; ++r)
	{
		for (int c = 0; c < 4; ++c)
		{
			float s = 0.0f;
			for (int k = 0; k < 4; ++k)
				s += pProj[r * 4 + k] * viewRot[k * 4 + c];
			vp[r * 4 + c] = s;
		}
	}

	if (!Vol_Invert4x4(vp, cb.invViewProj))
		return false;

	// Copy live CSM constants directly from materialsystem_dx11.dll (0x1D2940).
	const float* const pCsm = g_MaterialSystemDll.Offset(MATSYS_CSM_CONSTANTS_RVA).RCast<const float*>();
	std::memcpy(cb.csm, pCsm, sizeof(cb.csm));

	// Read sun color (cb2[12].yzw) and sun direction (cb2[13].xyz) from cb2 CPU shadow.
	const float* const pCb2 = g_MaterialSystemDll.Offset(MATSYS_CB2_SHADOW_RVA).RCast<const float*>();
	const float sunColR = pCb2[12 * 4 + 1];
	const float sunColG = pCb2[12 * 4 + 2];
	const float sunColB = pCb2[12 * 4 + 3];
	const float sunDirX = pCb2[13 * 4 + 0];
	const float sunDirY = pCb2[13 * 4 + 1];
	const float sunDirZ = pCb2[13 * 4 + 2];

	const float sunDirLen = std::sqrt(sunDirX * sunDirX + sunDirY * sunDirY + sunDirZ * sunDirZ);
	const float sunLuma = sunColR * 0.299f + sunColG * 0.587f + sunColB * 0.114f;
	if (sunDirLen < 0.01f || sunLuma < 1e-4f)
		return false;

	const float invSunLen = 1.0f / sunDirLen;
	const float flDist = std::clamp(r2port_volumetric_dist.GetFloat(), 200.0f, 8000.0f);
	cb.sunDir[0] = sunDirX * invSunLen;
	cb.sunDir[1] = sunDirY * invSunLen;
	cb.sunDir[2] = sunDirZ * invSunLen;
	cb.sunDir[3] = flDist;

	// Normalize sun color hue and blend gently toward warm sunlight (Apex default 0.9, 0.7, 0.4)
	// so volumetric shafts match the map's sun without clipping HDR on bright skies.
	const float normScale = 1.0f / std::max(sunLuma, 0.001f);
	const float tintR = std::clamp(sunColR * normScale * 0.65f + 0.90f * 0.35f, 0.0f, 2.0f);
	const float tintG = std::clamp(sunColG * normScale * 0.65f + 0.72f * 0.35f, 0.0f, 2.0f);
	const float tintB = std::clamp(sunColB * normScale * 0.65f + 0.46f * 0.35f, 0.0f, 2.0f);
	const float flIntensity = std::clamp(r2port_volumetric_intensity.GetFloat(), 0.0f, 2.0f);
	const int nSteps = std::clamp(r2port_volumetric_steps.GetInt(), 4, 32);

	cb.sunColor[0] = tintR * flIntensity;
	cb.sunColor[1] = tintG * flIntensity;
	cb.sunColor[2] = tintB * flIntensity;
	cb.sunColor[3] = 1.0f / static_cast<float>(nSteps);

	cb.scatterParams[0] = std::clamp(r2port_volumetric_scatter.GetFloat(), -0.5f, 0.95f);
	cb.scatterParams[1] = VOL_DEFAULT_IN_SHADOW_SCATTER;
	cb.scatterParams[2] = static_cast<float>(nSteps);
	cb.scatterParams[3] = static_cast<float>(s_Vol.frameCounter & 15u);

	const UINT halfW = std::max(1u, fullW / 2);
	const UINT halfH = std::max(1u, fullH / 2);
	cb.screenParams[0] = static_cast<float>(fullW);
	cb.screenParams[1] = static_cast<float>(fullH);
	cb.screenParams[2] = static_cast<float>(halfW);
	cb.screenParams[3] = static_cast<float>(halfH);

	cb.invHalfAndBlur[0] = 1.0f / static_cast<float>(halfW);
	cb.invHalfAndBlur[1] = 1.0f / static_cast<float>(halfH);
	cb.invHalfAndBlur[2] = 0.0f;
	cb.invHalfAndBlur[3] = 0.0f;

	cb.depthParams[0] = pProj[10];
	cb.depthParams[1] = pProj[11];
	cb.depthParams[2] = bTonemapBound ? 1.0f : 0.0f;
	cb.depthParams[3] = 0.0f;
	return true;
}

struct SavedD3DState_t
{
	ComPtr<ID3D11RenderTargetView> rtv;
	ComPtr<ID3D11DepthStencilView> dsv;
	ComPtr<ID3D11BlendState> blend;
	float blendFactor[4] = {};
	UINT sampleMask = 0xFFFFFFFF;
	ComPtr<ID3D11DepthStencilState> depthState;
	UINT stencilRef = 0;
	ComPtr<ID3D11RasterizerState> raster;
	D3D11_VIEWPORT viewport{};
	UINT numViewports = 1;
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	ComPtr<ID3D11InputLayout> inputLayout;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11GeometryShader> gs;
	ComPtr<ID3D11HullShader> hs;
	ComPtr<ID3D11DomainShader> ds;
	ComPtr<ID3D11Buffer> vsCb0;
	ComPtr<ID3D11Buffer> psCb0;
	ComPtr<ID3D11ShaderResourceView> psSrvs[3];
	ComPtr<ID3D11SamplerState> psSamplers[2];
};

static void Vol_SaveState(ID3D11DeviceContext* pCtx, SavedD3DState_t& s)
{
	pCtx->OMGetRenderTargets(1, &s.rtv, &s.dsv);
	pCtx->OMGetBlendState(&s.blend, s.blendFactor, &s.sampleMask);
	pCtx->OMGetDepthStencilState(&s.depthState, &s.stencilRef);
	pCtx->RSGetState(&s.raster);
	s.numViewports = 1;
	pCtx->RSGetViewports(&s.numViewports, &s.viewport);
	pCtx->IAGetPrimitiveTopology(&s.topology);
	pCtx->IAGetInputLayout(&s.inputLayout);
	pCtx->VSGetShader(&s.vs, nullptr, nullptr);
	pCtx->PSGetShader(&s.ps, nullptr, nullptr);
	pCtx->GSGetShader(&s.gs, nullptr, nullptr);
	pCtx->HSGetShader(&s.hs, nullptr, nullptr);
	pCtx->DSGetShader(&s.ds, nullptr, nullptr);
	pCtx->VSGetConstantBuffers(VOL_CB_SLOT, 1, &s.vsCb0);
	pCtx->PSGetConstantBuffers(VOL_CB_SLOT, 1, &s.psCb0);
	ID3D11ShaderResourceView* srvs[3] = {};
	pCtx->PSGetShaderResources(0, 3, srvs);
	for (int i = 0; i < 3; ++i)
		s.psSrvs[i].Attach(srvs[i]);
	ID3D11SamplerState* sams[2] = {};
	pCtx->PSGetSamplers(0, 2, sams);
	for (int i = 0; i < 2; ++i)
		s.psSamplers[i].Attach(sams[i]);
}

static void Vol_RestoreState(ID3D11DeviceContext* pCtx, const SavedD3DState_t& s)
{
	ID3D11ShaderResourceView* nullSrvs[3] = {};
	pCtx->PSSetShaderResources(0, 3, nullSrvs);

	ID3D11RenderTargetView* pRtv = s.rtv.Get();
	pCtx->OMSetRenderTargets(1, &pRtv, s.dsv.Get());
	pCtx->OMSetBlendState(s.blend.Get(), s.blendFactor, s.sampleMask);
	pCtx->OMSetDepthStencilState(s.depthState.Get(), s.stencilRef);
	pCtx->RSSetState(s.raster.Get());
	if (s.numViewports > 0)
		pCtx->RSSetViewports(1, &s.viewport);
	pCtx->IASetPrimitiveTopology(s.topology);
	pCtx->IASetInputLayout(s.inputLayout.Get());
	pCtx->VSSetShader(s.vs.Get(), nullptr, 0);
	pCtx->PSSetShader(s.ps.Get(), nullptr, 0);
	pCtx->GSSetShader(s.gs.Get(), nullptr, 0);
	pCtx->HSSetShader(s.hs.Get(), nullptr, 0);
	pCtx->DSSetShader(s.ds.Get(), nullptr, 0);
	ID3D11Buffer* pVsCb = s.vsCb0.Get();
	ID3D11Buffer* pPsCb = s.psCb0.Get();
	pCtx->VSSetConstantBuffers(VOL_CB_SLOT, 1, &pVsCb);
	pCtx->PSSetConstantBuffers(VOL_CB_SLOT, 1, &pPsCb);

	ID3D11ShaderResourceView* srvs[3] = { s.psSrvs[0].Get(), s.psSrvs[1].Get(), s.psSrvs[2].Get() };
	pCtx->PSSetShaderResources(0, 3, srvs);
	ID3D11SamplerState* sams[2] = { s.psSamplers[0].Get(), s.psSamplers[1].Get() };
	pCtx->PSSetSamplers(0, 2, sams);
}

static void Vol_ReconcilePack()
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (pPack == s_pVolPack)
		return;
	R2LookVolumetric_Release();
	s_pVolPack = pPack;
}

static void Vol_RenderPass()
{
	Vol_ReconcilePack();
	if (!s_pVolPack || !r2port_volumetric_lighting.GetBool() || r2port_volumetric_intensity.GetFloat() <= 0.0001f)
		return;
	if (!g_ppD3DDevice || !*g_ppD3DDevice || !g_ppD3DImmediateContext || !*g_ppD3DImmediateContext)
		return;

	ID3D11Device* const pDevice = *g_ppD3DDevice;
	ID3D11DeviceContext* const pCtx = *g_ppD3DImmediateContext;

	ID3D11ShaderResourceView* const pCsmSrv = Vol_GetCsmSrv();
	if (!pCsmSrv)
	{
		Vol_SetState("CSM shadow atlas SRV not active", false);
		return;
	}

	SavedD3DState_t saved{};
	Vol_SaveState(pCtx, saved);

	// Prefer active scene color RTV (same target HBAO+ and TXAA render into).
	ID3D11RenderTargetView* pSceneRtv = saved.rtv.Get();
	if (!pSceneRtv && g_MaterialSystemDll.IsLoaded())
	{
		ID3D11RenderTargetView* const* ppRtv = g_MaterialSystemDll.Offset(MATSYS_ACTIVE_RTV_RVA).RCast<ID3D11RenderTargetView* const*>();
		if (ppRtv)
			pSceneRtv = *ppRtv;
	}
	if (!pSceneRtv)
	{
		Vol_RestoreState(pCtx, saved);
		return;
	}

	ComPtr<ID3D11Resource> colorRes;
	pSceneRtv->GetResource(&colorRes);
	ComPtr<ID3D11Texture2D> colorTex;
	if (!colorRes || FAILED(colorRes.As(&colorTex)))
	{
		Vol_RestoreState(pCtx, saved);
		return;
	}
	D3D11_TEXTURE2D_DESC colorDesc{};
	colorTex->GetDesc(&colorDesc);
	if (colorDesc.Width < VOL_MIN_DIM || colorDesc.Height < VOL_MIN_DIM
		|| colorDesc.Width > VOL_MAX_DIM || colorDesc.Height > VOL_MAX_DIM)
	{
		Vol_RestoreState(pCtx, saved);
		return;
	}

	ID3D11ShaderResourceView* pDepthSrv = nullptr;
	UINT depthSamples = 1;
	if (!Vol_EnsureDevice(pDevice)
		|| !Vol_EnsureHalfTargets(pDevice, colorDesc.Width, colorDesc.Height)
		|| !Vol_EnsureDepthSrv(pDevice, saved.dsv.Get(), pDepthSrv, depthSamples)
		|| !Vol_EnsureMsaaShader(pDevice, depthSamples))
	{
		Vol_RestoreState(pCtx, saved);
		return;
	}

	// Check whether TFO's auto-exposure buffer is bound at t16.
	ComPtr<ID3D11ShaderResourceView> tonemapSrv;
	pCtx->PSGetShaderResources(VOL_TONEMAP_SRV_SLOT, 1, &tonemapSrv);

	VolumetricCB_t cb{};
	if (!Vol_BuildConstants(colorDesc.Width, colorDesc.Height, tonemapSrv != nullptr, cb))
	{
		Vol_RestoreState(pCtx, saved);
		return;
	}

	++s_Vol.frameCounter;

	// Common fullscreen triangle state.
	pCtx->IASetInputLayout(nullptr);
	pCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pCtx->VSSetShader(s_Vol.vs.Get(), nullptr, 0);
	pCtx->GSSetShader(nullptr, nullptr, 0);
	pCtx->HSSetShader(nullptr, nullptr, 0);
	pCtx->DSSetShader(nullptr, nullptr, 0);
	pCtx->RSSetState(s_Vol.rasterNoCull.Get());
	pCtx->OMSetDepthStencilState(s_Vol.depthOff.Get(), 0);

	ID3D11Buffer* const pCb = s_Vol.cb.Get();
	pCtx->VSSetConstantBuffers(VOL_CB_SLOT, 1, &pCb);
	pCtx->PSSetConstantBuffers(VOL_CB_SLOT, 1, &pCb);

	ID3D11SamplerState* samplers[2] = { s_Vol.linearSampler.Get(), s_Vol.csmCmpSampler.Get() };
	pCtx->PSSetSamplers(0, 2, samplers);

	D3D11_VIEWPORT halfVp{};
	halfVp.Width = static_cast<float>(s_Vol.halfW);
	halfVp.Height = static_cast<float>(s_Vol.halfH);
	halfVp.MaxDepth = 1.0f;

	// Pass 1: Half-res CSM raymarch into halfTexA.
	pCtx->UpdateSubresource(pCb, 0, nullptr, &cb, 0, 0);
	ID3D11RenderTargetView* rtvA = s_Vol.halfRtvA.Get();
	pCtx->OMSetRenderTargets(1, &rtvA, nullptr);
	pCtx->OMSetBlendState(s_Vol.blendReplace.Get(), nullptr, 0xFFFFFFFF);
	pCtx->RSSetViewports(1, &halfVp);
	pCtx->PSSetShader((depthSamples > 1 ? s_Vol.psRaymarchMsaa : s_Vol.psRaymarch).Get(), nullptr, 0);
	ID3D11ShaderResourceView* raySrvs[3] = { pDepthSrv, pCsmSrv, nullptr };
	pCtx->PSSetShaderResources(0, 3, raySrvs);
	pCtx->Draw(3, 0);

	// Pass 2a: Horizontal bilateral blur (halfTexA -> halfTexB).
	ID3D11ShaderResourceView* nullSrvs[3] = {};
	pCtx->PSSetShaderResources(0, 3, nullSrvs);
	cb.invHalfAndBlur[2] = 1.0f;
	cb.invHalfAndBlur[3] = 0.0f;
	pCtx->UpdateSubresource(pCb, 0, nullptr, &cb, 0, 0);
	ID3D11RenderTargetView* rtvB = s_Vol.halfRtvB.Get();
	pCtx->OMSetRenderTargets(1, &rtvB, nullptr);
	pCtx->PSSetShader(s_Vol.psBlur.Get(), nullptr, 0);
	ID3D11ShaderResourceView* blurASrvs[3] = { nullptr, nullptr, s_Vol.halfSrvA.Get() };
	pCtx->PSSetShaderResources(0, 3, blurASrvs);
	pCtx->Draw(3, 0);

	// Pass 2b: Vertical bilateral blur (halfTexB -> halfTexA).
	pCtx->PSSetShaderResources(0, 3, nullSrvs);
	cb.invHalfAndBlur[2] = 0.0f;
	cb.invHalfAndBlur[3] = 1.0f;
	pCtx->UpdateSubresource(pCb, 0, nullptr, &cb, 0, 0);
	pCtx->OMSetRenderTargets(1, &rtvA, nullptr);
	ID3D11ShaderResourceView* blurBSrvs[3] = { nullptr, nullptr, s_Vol.halfSrvB.Get() };
	pCtx->PSSetShaderResources(0, 3, blurBSrvs);
	pCtx->Draw(3, 0);

	// Pass 3: Additive HDR composite into scene render target.
	pCtx->PSSetShaderResources(0, 3, nullSrvs);
	D3D11_VIEWPORT fullVp{};
	fullVp.Width = static_cast<float>(colorDesc.Width);
	fullVp.Height = static_cast<float>(colorDesc.Height);
	fullVp.MaxDepth = 1.0f;
	pCtx->OMSetRenderTargets(1, &pSceneRtv, nullptr);
	pCtx->OMSetBlendState(s_Vol.blendAdditive.Get(), nullptr, 0xFFFFFFFF);
	pCtx->RSSetViewports(1, &fullVp);
	pCtx->PSSetShader(s_Vol.psComposite.Get(), nullptr, 0);
	pCtx->PSSetShaderResources(0, 3, blurASrvs);
	pCtx->Draw(3, 0);

	Vol_RestoreState(pCtx, saved);
	s_nVolDraws.fetch_add(1, std::memory_order_relaxed);
	Vol_SetState("active", false);
}

static void Vol_GuardedRenderPass()
{
	if (s_Vol.failed)
		return;
	__try
	{
		Vol_RenderPass();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s_Vol.failed = true;
		Warning(eDLL_T::MS, "r2port_volumetric: pass faulted (0x%08lX); disabled for this session\n",
			static_cast<unsigned long>(GetExceptionCode()));
	}
}

static void R2LookVolumetric_Status_f(const CCommand&)
{
	Msg(eDLL_T::MS, "r2port_volumetric: enabled=%d state='%s' draws=%llu pack=%s intensity=%.3f steps=%d dist=%.0f scatter=%.2f half=(%ux%u) msaa=%u\n",
		r2port_volumetric_lighting.GetBool() ? 1 : 0, s_pszVolState.load(std::memory_order_relaxed),
		static_cast<unsigned long long>(s_nVolDraws.load(std::memory_order_relaxed)),
		s_pVolPack ? s_pVolPack->svId.c_str() : "native",
		r2port_volumetric_intensity.GetFloat(), r2port_volumetric_steps.GetInt(),
		r2port_volumetric_dist.GetFloat(), r2port_volumetric_scatter.GetFloat(),
		s_Vol.halfW, s_Vol.halfH, s_Vol.depthSamples);
}

static ConCommand r2port_volumetric_status("r2port_volumetric_status", R2LookVolumetric_Status_f,
	"Print status of the screen-space CSM volumetric sun-shaft pass.", FCVAR_CLIENTDLL);

} // namespace

void R2LookVolumetric_Release()
{
	s_Vol = VolumetricDevice_t{};
	s_pszVolState.store("released", std::memory_order_relaxed);
}

//-----------------------------------------------------------------------------
// Purpose: Hook materialsystem_dx11.dll+0x6C7A0 (post-scene pre-postprocess
//          pass, CMatRenderContext vtable+456) to run the CSM volumetric pass
//          on converted maps before TXAA / bloom / tonemapping.
//-----------------------------------------------------------------------------
DECLARE_HOOK(R2LookVolumetric_PostScenePass,
	"materialsystem_dx11.dll + 0x6C7A0 : 48 8B C4 55 57 41 56 48 8D A8 C8 F7 FF FF 48 81 EC 20 09 00",
	[](auto& hook) -> void*
{
	R2LookStaticShadow_EnsureBound();
	Vol_GuardedRenderPass();
	return hook.Original();
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", R2LookVolumetricLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		R2LookVolumetric_Release();
		s_pVolPack = nullptr;
	});
});
