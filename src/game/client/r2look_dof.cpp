//=============================================================================//
// Purpose: Depth-of-field backport for R1Delta.
//
// Two-stage render-thread pipeline:
//   1. R2LookDof_CaptureWorldDepth() (called from HBAO_Render 0x6CD50, right
//      after opaque world rendering and before DrawViewModels calls
//      ClearBuffers(false, true) to wipe depth for the 1P weapon) copies the
//      intact world depth texture (slot 23) into an owned Texture2D.
//   2. R2LookDof_ApplyToStagedFramebuffer() (called from Engine_Post::Draw
//      0x784D0) reads _rt_FullFrameFB (staged PS slot 1), our intact world
//      depth copy (t1), and the live post-viewmodel depth buffer (slot 23,
//      t2, where depth < 1.0 identifies first-person viewmodel pixels with
//      pixel-exact hardware precision). Renders DOF into an owned HDR texture
//      and swaps staged PS slot 1 so stock Engine_Post and r2look_hdr_post
//      both bloom, tonemap, and draw HUD cleanly on top.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cmd.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "game/client/r2look_dof.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr uint16 MATSYST_SCENE_DEPTH_HANDLE = 23u;
constexpr ptrdiff_t MATSYST_TEXSLOT_SRV_OFFSET = 0x8;
constexpr UINT DOF_FB_STAGE_SLOT = 1u;
constexpr float DOF_UNITS_PER_METER = 39.0f;
constexpr uint32 DOF_CB_BYTES = 64;
constexpr UINT DOF_MAX_SAVED_RTVS = 4;

using LookupTexSlotFn = uintptr_t(__fastcall*)(int16 nHandle);
static LookupTexSlotFn s_pfnLookupTexSlot = nullptr;
constexpr float DOF_MIN_ACTIVE_WEIGHT = 0.001f;
constexpr uint64 DOF_ZOOM_STALE_MS = 150u;

static ConVar r_look_dof("r_look_dof", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field post pass: 0 = off, 1 = on while ADSing, 2 = always on.");
static ConVar r_look_dof_focus("r_look_dof_focus", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field focus distance in metres; 0 = autofocus on the screen centre.",
	true, 0.0f, false, 0.0f);
static ConVar r_look_dof_range("r_look_dof_range", "35", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field distance from focus to maximum blur, in metres.", true, 1.0f, false, 0.0f);
static ConVar r_look_dof_strength("r_look_dof_strength", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field blur strength, 0..1.", true, 0.0f, true, 1.0f);
static ConVar r_look_dof_max_blur("r_look_dof_max_blur", "8", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Maximum depth-of-field blur radius in pixels.", true, 0.0f, true, 32.0f);
static ConVar r_look_dof_near("r_look_dof_near", "7", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Near plane used to linearize depth, in world units.", true, 0.01f, false, 0.0f);
static ConVar r_look_dof_far("r_look_dof_far", "32768", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Far plane used to linearize depth, in world units.", true, 1.0f, false, 0.0f);

const char* const DOF_HLSL = R"HLSL(
cbuffer DofCB : register(b0)
{
	float4 g_TexelSize;   // xy = 1 / color size, zw = color size
	float4 g_Depth;       // x near, y far, z focus (view units, <= 0 auto), w range
	float4 g_Blur;        // x max blur px, y strength, z depthWidth, w depthHeight
	float4 g_ClampUv;     // xy = min uv, zw = max uv
};

Texture2D<float4> g_ColorTex : register(t0);
#ifdef DOF_WORLD_DEPTH_MS
Texture2DMS<float> g_WorldDepthTex : register(t1);
#else
Texture2D<float> g_WorldDepthTex : register(t1);
#endif
#ifdef DOF_VM_DEPTH_MS
Texture2DMS<float> g_VmDepthTex    : register(t2);
#else
Texture2D<float> g_VmDepthTex    : register(t2);
#endif
SamplerState g_Linear : register(s0);
SamplerState g_Point  : register(s1);

struct VSOut
{
	float4 pos : SV_Position;
	float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
	float2 p = float2((id << 1) & 2, id & 2);
	VSOut o;
	// D3D11 clip-space Y points up (+1 at top) while UV Y points down (0 at top).
	o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
	o.uv = p;
	return o;
}

float SampleWorldDepth(float2 uv)
{
#ifdef DOF_WORLD_DEPTH_MS
	int2 dim = max(int2(g_Blur.zw), int2(1, 1));
	int2 coord = clamp(int2(uv * g_Blur.zw), int2(0, 0), dim - 1);
	return g_WorldDepthTex.Load(coord, 0).r;
#else
	return g_WorldDepthTex.SampleLevel(g_Point, uv, 0).r;
#endif
}

float SampleVmDepth(float2 uv)
{
#ifdef DOF_VM_DEPTH_MS
	int2 dim = max(int2(g_Blur.zw), int2(1, 1));
	int2 coord = clamp(int2(uv * g_Blur.zw), int2(0, 0), dim - 1);
	return g_VmDepthTex.Load(coord, 0).r;
#else
	return g_VmDepthTex.SampleLevel(g_Point, uv, 0).r;
#endif
}

float Linearize(float d)
{
	float n = g_Depth.x;
	float f = g_Depth.y;
	return (n * f) / max(f - d * (f - n), 0.0001);
}

float4 PSMain(VSOut i) : SV_Target
{
	float2 cuv = clamp(i.uv, g_ClampUv.xy, g_ClampUv.zw);
	float4 center = g_ColorTex.SampleLevel(g_Linear, cuv, 0);

	// DrawViewModels clears depth to 1.0 before drawing the first-person weapon,
	// so any pixel with live depth < 0.99999 belongs to the 1P viewmodel: keep it crisp.
	float dVmCenter = SampleVmDepth(cuv);
	if (dVmCenter < 0.99999)
		return center;

	float dCenter = SampleWorldDepth(cuv);
	if (dCenter < 0.0001)
		return center;

	float dist = Linearize(dCenter);
	float focus = g_Depth.z;
	if (focus <= 0.0)
	{
		float2 focusUv = 0.5 * (g_ClampUv.xy + g_ClampUv.zw);
		float dFocus = SampleWorldDepth(focusUv);
		focus = (dFocus < 0.0001) ? g_Depth.w : Linearize(dFocus);
	}

	float range = max(g_Depth.w, 1.0);
	float coc = saturate(abs(dist - focus) / range);
	coc = coc * coc * (3.0 - 2.0 * coc);
	float radius = coc * g_Blur.x * g_Blur.y;
	if (radius < 0.5)
		return center;

	float4 acc = center;
	float wsum = 1.0;
	const float golden = 2.39996323;
	[unroll] for (int k = 1; k <= 16; ++k)
	{
		float r = sqrt((float)k / 16.0) * radius;
		float a = (float)k * golden;
		float2 off = float2(cos(a), sin(a)) * r * g_TexelSize.xy;
		float2 suv = clamp(cuv + off, g_ClampUv.xy, g_ClampUv.zw);
		// Never bleed the crisp first-person viewmodel into blurred world pixels.
		if (SampleVmDepth(suv) < 0.99999)
			continue;
		float sdRaw = SampleWorldDepth(suv);
		if (sdRaw < 0.0001)
			continue;
		float sd = Linearize(sdRaw);
		// Keep a much nearer foreground pixel from bleeding into a far pixel.
		float w = saturate(1.0 - max(0.0, dist - sd) / range);
		acc += g_ColorTex.SampleLevel(g_Linear, suv, 0) * w;
		wsum += w;
	}

	float4 outColor = acc / wsum;
	outColor.a = center.a;
	return outColor;
}
)HLSL";

struct alignas(16) DofConstants_t
{
	float texel[2];
	float colorSize[2];
	float nearZ;
	float farZ;
	float focus;
	float range;
	float maxBlur;
	float strength;
	float depthSize[2];
	float clampUv[4];
};
static_assert(sizeof(DofConstants_t) == DOF_CB_BYTES);

struct DofState_t
{
	ID3D11Device* pDevice = nullptr;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps[4]; // bit 0: world depth MSAA, bit 1: VM depth MSAA
	ComPtr<ID3D11SamplerState> linearSampler;
	ComPtr<ID3D11SamplerState> pointSampler;
	ComPtr<ID3D11Buffer> cb;
	ComPtr<ID3D11BlendState> blend;
	ComPtr<ID3D11DepthStencilState> depthState;
	ComPtr<ID3D11RasterizerState> raster;

	ComPtr<ID3D11Texture2D> outTex;
	ComPtr<ID3D11RenderTargetView> outRtv;
	ComPtr<ID3D11ShaderResourceView> outSrv;
	UINT outWidth = 0;
	UINT outHeight = 0;
	DXGI_FORMAT outFormat = DXGI_FORMAT_UNKNOWN;

	ComPtr<ID3D11Texture2D> worldDepthTex;
	ComPtr<ID3D11ShaderResourceView> worldDepthSrv;
	UINT worldDepthWidth = 0;
	UINT worldDepthHeight = 0;
	UINT worldDepthSamples = 0;
	DXGI_FORMAT worldDepthFormat = DXGI_FORMAT_UNKNOWN;
	bool hasWorldDepthThisFrame = false;

	bool failed = false;
	bool loggedFirst = false;
	bool loggedNoDepth = false;
};

static DofState_t s_Dof;
static std::atomic<uint64> s_nDofDraws{ 0 };
static std::atomic<uint64> s_nDepthCaptures{ 0 };
static std::atomic<UINT> s_nLastWidth{ 0 };
static std::atomic<UINT> s_nLastHeight{ 0 };
static std::atomic<bool> s_bLastDepthMsaa{ false };
static std::atomic<uint64> s_nApplyCalls{ 0 };
static std::atomic<const char*> s_pszLastSkip{ "none" };
static bool s_bLoggedSkip = false;

static void Dof_NoteSkip(const char* const pszReason, const UINT a = 0, const UINT b = 0, const UINT c = 0, const UINT d = 0)
{
	s_pszLastSkip.store(pszReason, std::memory_order_relaxed);
	if (!s_bLoggedSkip)
	{
		s_bLoggedSkip = true;
		Warning(eDLL_T::CLIENT, "r_look_dof: skipped (%s: %u, %u, %u, %u)\n", pszReason, a, b, c, d);
	}
}
struct DofZoomSlot_t
{
	std::atomic<uintp> swayState{ 0 };
	std::atomic<float> weight{ 0.0f };
	std::atomic<uint64> tickMs{ 0 };
};
constexpr size_t DOF_ZOOM_SLOT_COUNT = 4;
static DofZoomSlot_t s_ZoomSlots[DOF_ZOOM_SLOT_COUNT];

float Dof_ActiveWeight()
{
	const int nMode = r_look_dof.GetInt();
	if (nMode <= 0)
		return 0.0f;
	if (nMode >= 2)
		return 1.0f;
	const uint64 nNow = GetTickCount64();
	float flBest = 0.0f;
	for (const DofZoomSlot_t& slot : s_ZoomSlots)
	{
		const uint64 nTick = slot.tickMs.load(std::memory_order_relaxed);
		if (nTick != 0 && (nNow - nTick) <= DOF_ZOOM_STALE_MS)
		{
			const float flW = slot.weight.load(std::memory_order_relaxed);
			if (flW > flBest)
				flBest = flW;
		}
	}
	return flBest;
}

pD3DCompile Dof_GetCompile()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hModule = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return hModule ? reinterpret_cast<pD3DCompile>(GetProcAddress(hModule, "D3DCompile")) : nullptr;
	}();
	return s_pfnCompile;
}

bool Dof_Compile(const char* pszEntry, const char* pszProfile, const D3D_SHADER_MACRO* pMacros, ComPtr<ID3DBlob>& blob)
{
	const pD3DCompile pfnCompile = Dof_GetCompile();
	if (!pfnCompile)
	{
		Warning(eDLL_T::CLIENT, "r_look_dof: d3dcompiler_47.dll is not available\n");
		return false;
	}
	ID3DBlob* pCode = nullptr;
	ID3DBlob* pErrors = nullptr;
	const HRESULT hr = pfnCompile(DOF_HLSL, strlen(DOF_HLSL), "r2look_dof.hlsl", pMacros, nullptr, pszEntry, pszProfile,
		D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErrors);
	if (FAILED(hr) || !pCode)
	{
		const char* pszText = pErrors ? static_cast<const char*>(pErrors->GetBufferPointer()) : "unknown error";
		Warning(eDLL_T::CLIENT, "r_look_dof: D3DCompile %s failed (0x%08lX): %s\n", pszEntry,
			static_cast<unsigned long>(hr), pszText ? pszText : "");
		if (pErrors)
			pErrors->Release();
		if (pCode)
			pCode->Release();
		return false;
	}
	if (pErrors)
		pErrors->Release();
	blob.Attach(pCode);
	return true;
}

void Dof_Release()
{
	s_Dof = DofState_t{};
}

bool Dof_EnsureDevice(ID3D11Device* const pDevice)
{
	if (s_Dof.pDevice == pDevice && s_Dof.vs && s_Dof.ps[0] && s_Dof.ps[1] && s_Dof.ps[2] && s_Dof.ps[3] && s_Dof.cb)
		return true;

	Dof_Release();
	if (!pDevice)
		return false;

	ComPtr<ID3DBlob> vsBlob;
	if (!Dof_Compile("VSMain", "vs_4_0", nullptr, vsBlob)
		|| FAILED(pDevice->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &s_Dof.vs)))
	{
		Warning(eDLL_T::CLIENT, "r_look_dof: failed to create DOF vertex shader\n");
		Dof_Release();
		s_Dof.failed = true;
		return false;
	}

	for (int nCombo = 0; nCombo < 4; ++nCombo)
	{
		D3D_SHADER_MACRO macros[3] = {};
		int nMacro = 0;
		if (nCombo & 1)
			macros[nMacro++] = { "DOF_WORLD_DEPTH_MS", "1" };
		if (nCombo & 2)
			macros[nMacro++] = { "DOF_VM_DEPTH_MS", "1" };

		ComPtr<ID3DBlob> psBlob;
		if (!Dof_Compile("PSMain", "ps_4_1", nMacro ? macros : nullptr, psBlob)
			|| FAILED(pDevice->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &s_Dof.ps[nCombo])))
		{
			Warning(eDLL_T::CLIENT, "r_look_dof: failed to create DOF pixel shader combo %d\n", nCombo);
			Dof_Release();
			s_Dof.failed = true;
			return false;
		}
	}

	D3D11_SAMPLER_DESC samplerDesc = {};
	samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(pDevice->CreateSamplerState(&samplerDesc, &s_Dof.linearSampler)))
		return false;

	samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
	if (FAILED(pDevice->CreateSamplerState(&samplerDesc, &s_Dof.pointSampler)))
		return false;

	const D3D11_BUFFER_DESC cbDesc = { DOF_CB_BYTES, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
	if (FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Dof.cb)))
		return false;

	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	if (FAILED(pDevice->CreateBlendState(&blendDesc, &s_Dof.blend)))
		return false;

	D3D11_DEPTH_STENCIL_DESC depthDesc = {};
	depthDesc.DepthEnable = FALSE;
	depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
	depthDesc.StencilEnable = FALSE;
	if (FAILED(pDevice->CreateDepthStencilState(&depthDesc, &s_Dof.depthState)))
		return false;

	D3D11_RASTERIZER_DESC rasterDesc = {};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = FALSE;
	rasterDesc.ScissorEnable = FALSE;
	if (FAILED(pDevice->CreateRasterizerState(&rasterDesc, &s_Dof.raster)))
		return false;

	s_Dof.pDevice = pDevice;
	return true;
}

bool Dof_EnsureOutputTarget(ID3D11Device* const pDevice, const UINT nWidth, const UINT nHeight, const DXGI_FORMAT format)
{
	if (s_Dof.outTex && s_Dof.outRtv && s_Dof.outSrv
		&& s_Dof.outWidth == nWidth && s_Dof.outHeight == nHeight && s_Dof.outFormat == format)
	{
		return true;
	}

	s_Dof.outSrv.Reset();
	s_Dof.outRtv.Reset();
	s_Dof.outTex.Reset();

	D3D11_TEXTURE2D_DESC outDesc = {};
	outDesc.Width = nWidth;
	outDesc.Height = nHeight;
	outDesc.MipLevels = 1;
	outDesc.ArraySize = 1;
	outDesc.Format = format;
	outDesc.SampleDesc.Count = 1;
	outDesc.SampleDesc.Quality = 0;
	outDesc.Usage = D3D11_USAGE_DEFAULT;
	outDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	if (FAILED(pDevice->CreateTexture2D(&outDesc, nullptr, &s_Dof.outTex))
		|| FAILED(pDevice->CreateRenderTargetView(s_Dof.outTex.Get(), nullptr, &s_Dof.outRtv))
		|| FAILED(pDevice->CreateShaderResourceView(s_Dof.outTex.Get(), nullptr, &s_Dof.outSrv)))
	{
		s_Dof.outSrv.Reset();
		s_Dof.outRtv.Reset();
		s_Dof.outTex.Reset();
		Warning(eDLL_T::CLIENT, "r_look_dof: failed to create DOF output target (%ux%u fmt=%d)\n",
			nWidth, nHeight, static_cast<int>(format));
		return false;
	}

	s_Dof.outWidth = nWidth;
	s_Dof.outHeight = nHeight;
	s_Dof.outFormat = format;
	return true;
}

bool Dof_EnsureWorldDepthCopy(
	ID3D11Device* const pDevice,
	const D3D11_TEXTURE2D_DESC& srcDesc,
	const D3D11_SHADER_RESOURCE_VIEW_DESC& srcSrvDesc)
{
	if (s_Dof.worldDepthTex && s_Dof.worldDepthSrv
		&& s_Dof.worldDepthWidth == srcDesc.Width
		&& s_Dof.worldDepthHeight == srcDesc.Height
		&& s_Dof.worldDepthSamples == srcDesc.SampleDesc.Count
		&& s_Dof.worldDepthFormat == srcDesc.Format)
	{
		return true;
	}

	s_Dof.worldDepthSrv.Reset();
	s_Dof.worldDepthTex.Reset();

	D3D11_TEXTURE2D_DESC copyDesc = srcDesc;
	copyDesc.Usage = D3D11_USAGE_DEFAULT;
	copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	copyDesc.CPUAccessFlags = 0;
	copyDesc.MiscFlags = 0;

	if (FAILED(pDevice->CreateTexture2D(&copyDesc, nullptr, &s_Dof.worldDepthTex))
		|| FAILED(pDevice->CreateShaderResourceView(s_Dof.worldDepthTex.Get(), &srcSrvDesc, &s_Dof.worldDepthSrv)))
	{
		s_Dof.worldDepthSrv.Reset();
		s_Dof.worldDepthTex.Reset();
		return false;
	}

	s_Dof.worldDepthWidth = srcDesc.Width;
	s_Dof.worldDepthHeight = srcDesc.Height;
	s_Dof.worldDepthSamples = srcDesc.SampleDesc.Count;
	s_Dof.worldDepthFormat = srcDesc.Format;
	return true;
}

ID3D11ShaderResourceView* Dof_GetSceneDepthSrv()
{
	if (!s_pfnLookupTexSlot)
		return nullptr;
	const uintptr_t pEntry = s_pfnLookupTexSlot(static_cast<int16>(MATSYST_SCENE_DEPTH_HANDLE));
	if (!pEntry)
		return nullptr;
	return *reinterpret_cast<ID3D11ShaderResourceView* const*>(pEntry + MATSYST_TEXSLOT_SRV_OFFSET);
}

bool Dof_GetTexture2DFromSrv(
	ID3D11ShaderResourceView* const pSrv,
	ComPtr<ID3D11Texture2D>& outTex,
	D3D11_TEXTURE2D_DESC& outDesc,
	D3D11_SHADER_RESOURCE_VIEW_DESC& outSrvDesc)
{
	if (!pSrv)
		return false;
	pSrv->GetDesc(&outSrvDesc);
	ComPtr<ID3D11Resource> res;
	pSrv->GetResource(&res);
	if (!res || FAILED(res.As(&outTex)))
		return false;
	outTex->GetDesc(&outDesc);
	return outDesc.Width > 0 && outDesc.Height > 0;
}

void Dof_CaptureWorldDepthOnRenderThread(ID3D11Device* const pDevice, ID3D11DeviceContext* const pContext)
{
	s_Dof.hasWorldDepthThisFrame = false;
	if (s_Dof.failed || r_look_dof.GetInt() <= 0 || !pDevice || !pContext)
		return;

	const bool bActive = Dof_ActiveWeight() > DOF_MIN_ACTIVE_WEIGHT;
	const bool bNeedsWarmup = (s_Dof.pDevice != pDevice || !s_Dof.worldDepthTex || !s_Dof.worldDepthSrv);
	if (!bActive && !bNeedsWarmup)
		return;

	ID3D11ShaderResourceView* const pDepthSrv = Dof_GetSceneDepthSrv();
	if (!pDepthSrv)
		return;

	ComPtr<ID3D11Texture2D> srcTex;
	D3D11_TEXTURE2D_DESC srcDesc = {};
	D3D11_SHADER_RESOURCE_VIEW_DESC srcSrvDesc = {};
	if (!Dof_GetTexture2DFromSrv(pDepthSrv, srcTex, srcDesc, srcSrvDesc))
		return;

	if (srcSrvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D
		&& srcSrvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2DMS)
	{
		return;
	}

	if (!Dof_EnsureDevice(pDevice))
		return;
	if (!Dof_EnsureWorldDepthCopy(pDevice, srcDesc, srcSrvDesc))
		return;

	if (!bActive)
		return;

	pContext->CopyResource(s_Dof.worldDepthTex.Get(), srcTex.Get());
	s_Dof.hasWorldDepthThisFrame = true;
	s_nDepthCaptures.fetch_add(1, std::memory_order_relaxed);
}

void Dof_ApplyOnRenderThread(
	ID3D11Device* const pDevice,
	ID3D11DeviceContext* const pContext,
	ID3D11ShaderResourceView** const ppStagedPsSrvs,
	const uint32 nStagedCount)
{
	if (s_Dof.failed || r_look_dof.GetInt() <= 0)
		return;
	const float flActiveWeight = Dof_ActiveWeight();
	const bool bActive = flActiveWeight > DOF_MIN_ACTIVE_WEIGHT;
	const bool bNeedsWarmup = (s_Dof.pDevice != pDevice || !s_Dof.outTex || !s_Dof.outRtv || !s_Dof.outSrv);
	if (!bActive && !bNeedsWarmup)
		return;
	if (!pDevice || !pContext || !ppStagedPsSrvs || nStagedCount <= DOF_FB_STAGE_SLOT)
	{
		if (bActive)
			Dof_NoteSkip("staged_args", nStagedCount, ppStagedPsSrvs ? 1u : 0u);
		return;
	}

	ID3D11ShaderResourceView* const pColorSrv = ppStagedPsSrvs[DOF_FB_STAGE_SLOT];
	if (!bActive)
	{
		// Precompile shaders and allocate the HDR output target on frame 1 so the first ADS never stutters.
		if (pColorSrv && Dof_EnsureDevice(pDevice))
		{
			ComPtr<ID3D11Texture2D> warmTex;
			D3D11_TEXTURE2D_DESC warmDesc = {};
			D3D11_SHADER_RESOURCE_VIEW_DESC warmSrvDesc = {};
			if (Dof_GetTexture2DFromSrv(pColorSrv, warmTex, warmDesc, warmSrvDesc)
				&& warmSrvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D)
			{
				const DXGI_FORMAT warmFmt = (warmSrvDesc.Format != DXGI_FORMAT_UNKNOWN) ? warmSrvDesc.Format : warmDesc.Format;
				Dof_EnsureOutputTarget(pDevice, warmDesc.Width, warmDesc.Height, warmFmt);
			}
		}
		return;
	}

	s_nApplyCalls.fetch_add(1, std::memory_order_relaxed);
	ID3D11ShaderResourceView* const pVmDepthSrv = Dof_GetSceneDepthSrv();
	if (!pColorSrv || !pVmDepthSrv || !s_Dof.hasWorldDepthThisFrame || !s_Dof.worldDepthSrv)
	{
		Dof_NoteSkip("missing_srv", pColorSrv ? 1u : 0u, pVmDepthSrv ? 1u : 0u,
			s_Dof.hasWorldDepthThisFrame ? 1u : 0u, s_Dof.worldDepthSrv ? 1u : 0u);
		return;
	}

	ComPtr<ID3D11Texture2D> colorTex;
	D3D11_TEXTURE2D_DESC colorDesc = {};
	D3D11_SHADER_RESOURCE_VIEW_DESC colorSrvDesc = {};
	if (!Dof_GetTexture2DFromSrv(pColorSrv, colorTex, colorDesc, colorSrvDesc))
	{
		Dof_NoteSkip("color_tex2d");
		return;
	}
	if (colorSrvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
	{
		Dof_NoteSkip("color_dim", static_cast<UINT>(colorSrvDesc.ViewDimension), colorDesc.SampleDesc.Count, colorDesc.Width, colorDesc.Height);
		return;
	}

	ComPtr<ID3D11Texture2D> vmDepthTex;
	D3D11_TEXTURE2D_DESC vmDepthDesc = {};
	D3D11_SHADER_RESOURCE_VIEW_DESC vmDepthSrvDesc = {};
	if (!Dof_GetTexture2DFromSrv(pVmDepthSrv, vmDepthTex, vmDepthDesc, vmDepthSrvDesc))
	{
		Dof_NoteSkip("vm_tex2d");
		return;
	}
	const bool bVmDepthMsaa = (vmDepthSrvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DMS);
	if (!bVmDepthMsaa && vmDepthSrvDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D)
	{
		Dof_NoteSkip("vm_dim", static_cast<UINT>(vmDepthSrvDesc.ViewDimension));
		return;
	}
	if (vmDepthDesc.Width != s_Dof.worldDepthWidth || vmDepthDesc.Height != s_Dof.worldDepthHeight)
	{
		Dof_NoteSkip("depth_mismatch", vmDepthDesc.Width, s_Dof.worldDepthWidth, vmDepthDesc.Height, s_Dof.worldDepthHeight);
		return;
	}
	const bool bWorldDepthMsaa = (s_Dof.worldDepthSamples > 1u);
	const bool bDepthMsaa = bWorldDepthMsaa || bVmDepthMsaa;
	const int nPsCombo = (bWorldDepthMsaa ? 1 : 0) | (bVmDepthMsaa ? 2 : 0);

	if (!Dof_EnsureDevice(pDevice))
		return;

	const DXGI_FORMAT outFormat = (colorSrvDesc.Format != DXGI_FORMAT_UNKNOWN) ? colorSrvDesc.Format : colorDesc.Format;
	if (!Dof_EnsureOutputTarget(pDevice, colorDesc.Width, colorDesc.Height, outFormat))
		return;

	// Save full pipeline state so Engine_Post's VS/PS/CB1/RTV/DSV remain exact.
	ID3D11RenderTargetView* savedRtvs[DOF_MAX_SAVED_RTVS] = {};
	ComPtr<ID3D11DepthStencilView> savedDsv;
	pContext->OMGetRenderTargets(DOF_MAX_SAVED_RTVS, savedRtvs, &savedDsv);

	UINT nVpCount = 1;
	D3D11_VIEWPORT savedVp = {};
	pContext->RSGetViewports(&nVpCount, &savedVp);

	ComPtr<ID3D11RasterizerState> savedRs;
	ComPtr<ID3D11BlendState> savedBs;
	ComPtr<ID3D11DepthStencilState> savedDss;
	ComPtr<ID3D11InputLayout> savedIl;
	ComPtr<ID3D11VertexShader> savedVs;
	ComPtr<ID3D11PixelShader> savedPs;
	ComPtr<ID3D11GeometryShader> savedGs;
	ComPtr<ID3D11Buffer> savedVsCb0;
	ComPtr<ID3D11Buffer> savedPsCb0;
	ID3D11ShaderResourceView* savedSrvs[3] = {};
	ID3D11SamplerState* savedSamplers[2] = {};
	D3D11_PRIMITIVE_TOPOLOGY savedTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	FLOAT savedBlendFactor[4] = {};
	UINT savedSampleMask = 0xFFFFFFFFu;
	UINT savedStencilRef = 0;

	pContext->RSGetState(&savedRs);
	pContext->OMGetBlendState(&savedBs, savedBlendFactor, &savedSampleMask);
	pContext->OMGetDepthStencilState(&savedDss, &savedStencilRef);
	pContext->IAGetInputLayout(&savedIl);
	pContext->IAGetPrimitiveTopology(&savedTopo);
	pContext->VSGetShader(&savedVs, nullptr, nullptr);
	pContext->PSGetShader(&savedPs, nullptr, nullptr);
	pContext->GSGetShader(&savedGs, nullptr, nullptr);
	pContext->VSGetConstantBuffers(0, 1, &savedVsCb0);
	pContext->PSGetConstantBuffers(0, 1, &savedPsCb0);
	pContext->PSGetShaderResources(0, 3, savedSrvs);
	pContext->PSGetSamplers(0, 2, savedSamplers);

	const float flW = static_cast<float>(colorDesc.Width);
	const float flH = static_cast<float>(colorDesc.Height);
	const float flFocusMeters = r_look_dof_focus.GetFloat();

	DofConstants_t cb = {};
	cb.texel[0] = 1.0f / flW;
	cb.texel[1] = 1.0f / flH;
	cb.colorSize[0] = flW;
	cb.colorSize[1] = flH;
	cb.nearZ = std::max(0.01f, r_look_dof_near.GetFloat());
	cb.farZ = std::max(cb.nearZ + 1.0f, r_look_dof_far.GetFloat());
	cb.focus = (flFocusMeters > 0.0f) ? (flFocusMeters * DOF_UNITS_PER_METER) : 0.0f;
	cb.range = std::max(1.0f, r_look_dof_range.GetFloat() * DOF_UNITS_PER_METER);
	cb.maxBlur = std::clamp(r_look_dof_max_blur.GetFloat(), 0.0f, 32.0f);
	cb.strength = std::clamp(r_look_dof_strength.GetFloat(), 0.0f, 1.0f) * flActiveWeight;
	cb.depthSize[0] = static_cast<float>(vmDepthDesc.Width);
	cb.depthSize[1] = static_cast<float>(vmDepthDesc.Height);
	cb.clampUv[0] = 0.5f / flW;
	cb.clampUv[1] = 0.5f / flH;
	cb.clampUv[2] = 1.0f - 0.5f / flW;
	cb.clampUv[3] = 1.0f - 0.5f / flH;
	pContext->UpdateSubresource(s_Dof.cb.Get(), 0, nullptr, &cb, 0, 0);

	// Unbind DSV while reading the live depth SRV to prevent any D3D11 DSV/SRV hazard.
	ID3D11RenderTargetView* const pOutRtv = s_Dof.outRtv.Get();
	pContext->OMSetRenderTargets(1, &pOutRtv, nullptr);

	D3D11_VIEWPORT vp = { 0.0f, 0.0f, flW, flH, 0.0f, 1.0f };
	const float zeroBlend[4] = {};
	ID3D11Buffer* const pCb = s_Dof.cb.Get();
	ID3D11ShaderResourceView* const srvs[3] = { pColorSrv, s_Dof.worldDepthSrv.Get(), pVmDepthSrv };
	ID3D11SamplerState* const samplers[2] = { s_Dof.linearSampler.Get(), s_Dof.pointSampler.Get() };

	pContext->RSSetViewports(1, &vp);
	pContext->RSSetState(s_Dof.raster.Get());
	pContext->OMSetBlendState(s_Dof.blend.Get(), zeroBlend, 0xFFFFFFFFu);
	pContext->OMSetDepthStencilState(s_Dof.depthState.Get(), 0);
	pContext->IASetInputLayout(nullptr);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pContext->GSSetShader(nullptr, nullptr, 0);
	pContext->VSSetShader(s_Dof.vs.Get(), nullptr, 0);
	pContext->PSSetShader(s_Dof.ps[nPsCombo].Get(), nullptr, 0);
	pContext->VSSetConstantBuffers(0, 1, &pCb);
	pContext->PSSetConstantBuffers(0, 1, &pCb);
	pContext->PSSetShaderResources(0, 3, srvs);
	pContext->PSSetSamplers(0, 2, samplers);
	pContext->Draw(3, 0);

	// Unbind SRVs before restoring RTVs/DSV so depth SRV is never bound alongside DSV.
	ID3D11ShaderResourceView* const nullSrvs[3] = { nullptr, nullptr, nullptr };
	pContext->PSSetShaderResources(0, 3, nullSrvs);

	pContext->OMSetRenderTargets(DOF_MAX_SAVED_RTVS, savedRtvs, savedDsv.Get());
	for (ID3D11RenderTargetView* pRtv : savedRtvs)
	{
		if (pRtv)
			pRtv->Release();
	}

	if (nVpCount > 0)
		pContext->RSSetViewports(1, &savedVp);
	pContext->RSSetState(savedRs.Get());
	pContext->OMSetBlendState(savedBs.Get(), savedBlendFactor, savedSampleMask);
	pContext->OMSetDepthStencilState(savedDss.Get(), savedStencilRef);
	pContext->IASetInputLayout(savedIl.Get());
	pContext->IASetPrimitiveTopology(savedTopo);
	pContext->GSSetShader(savedGs.Get(), nullptr, 0);
	pContext->VSSetShader(savedVs.Get(), nullptr, 0);
	pContext->PSSetShader(savedPs.Get(), nullptr, 0);
	ID3D11Buffer* const pSavedVsCb0 = savedVsCb0.Get();
	ID3D11Buffer* const pSavedPsCb0 = savedPsCb0.Get();
	pContext->VSSetConstantBuffers(0, 1, &pSavedVsCb0);
	pContext->PSSetConstantBuffers(0, 1, &pSavedPsCb0);
	pContext->PSSetShaderResources(0, 3, savedSrvs);
	pContext->PSSetSamplers(0, 2, savedSamplers);
	for (ID3D11ShaderResourceView* pSrv : savedSrvs)
	{
		if (pSrv)
			pSrv->Release();
	}
	for (ID3D11SamplerState* pSamp : savedSamplers)
	{
		if (pSamp)
			pSamp->Release();
	}

	// Redirect Engine_Post's FBTexture (t1) to our DOF-blurred linear HDR texture.
	ppStagedPsSrvs[DOF_FB_STAGE_SLOT] = s_Dof.outSrv.Get();

	s_nLastWidth.store(colorDesc.Width, std::memory_order_relaxed);
	s_nLastHeight.store(colorDesc.Height, std::memory_order_relaxed);
	s_bLastDepthMsaa.store(bDepthMsaa, std::memory_order_relaxed);
	s_nDofDraws.fetch_add(1, std::memory_order_relaxed);

	if (!s_Dof.loggedFirst)
	{
		s_Dof.loggedFirst = true;
		Msg(eDLL_T::CLIENT, "r_look_dof: active on render thread (%ux%u fmt=%d depth_msaa=%d)\n",
			colorDesc.Width, colorDesc.Height, static_cast<int>(outFormat), bDepthMsaa ? 1 : 0);
	}
}

void Dof_Status_f(const CCommand&)
{
	Msg(eDLL_T::CLIENT, "r_look_dof: mode=%d ads_weight=%.2f apply_calls=%llu draws=%llu depth_captures=%llu skip=%s target=%ux%u depth_msaa=%d focus=%.1fm range=%.1fm max_blur=%.1f strength=%.2f failed=%d\n",
		r_look_dof.GetInt(),
		Dof_ActiveWeight(),
		static_cast<unsigned long long>(s_nApplyCalls.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nDofDraws.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nDepthCaptures.load(std::memory_order_relaxed)),
		s_pszLastSkip.load(std::memory_order_relaxed),
		s_nLastWidth.load(std::memory_order_relaxed),
		s_nLastHeight.load(std::memory_order_relaxed),
		s_bLastDepthMsaa.load(std::memory_order_relaxed) ? 1 : 0,
		r_look_dof_focus.GetFloat(),
		r_look_dof_range.GetFloat(),
		r_look_dof_max_blur.GetFloat(),
		r_look_dof_strength.GetFloat(),
		s_Dof.failed ? 1 : 0);
}

ConCommand r_look_dof_status("r_look_dof_status", &Dof_Status_f,
	"Print r_look_dof render-thread post pass status.", FCVAR_CLIENTDLL);
} // namespace

void R2LookDof_NoteWeaponZoom(const uintp pSwayState, const bool /*bZoomed*/, const float flZoomFrac)
{
	float flWeight = 0.0f;
	if (std::isfinite(flZoomFrac) && flZoomFrac > 0.0f)
		flWeight = std::clamp(flZoomFrac, 0.0f, 1.0f);
	const uint64 nNow = GetTickCount64();
	size_t nTarget = 0;
	uint64 nOldestTick = UINT64_MAX;
	for (size_t i = 0; i < DOF_ZOOM_SLOT_COUNT; ++i)
	{
		if (s_ZoomSlots[i].swayState.load(std::memory_order_relaxed) == pSwayState)
		{
			nTarget = i;
			break;
		}
		const uint64 nTick = s_ZoomSlots[i].tickMs.load(std::memory_order_relaxed);
		if (nTick < nOldestTick)
		{
			nOldestTick = nTick;
			nTarget = i;
		}
	}

	s_ZoomSlots[nTarget].swayState.store(pSwayState, std::memory_order_relaxed);
	s_ZoomSlots[nTarget].weight.store(flWeight, std::memory_order_relaxed);
	s_ZoomSlots[nTarget].tickMs.store(nNow, std::memory_order_relaxed);
}

void R2LookDof_CaptureWorldDepth(ID3D11Device* const pDevice, ID3D11DeviceContext* const pContext)
{
	if (s_Dof.failed || r_look_dof.GetInt() <= 0)
		return;

	__try
	{
		Dof_CaptureWorldDepthOnRenderThread(pDevice, pContext);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s_Dof.failed = true;
		Warning(eDLL_T::CLIENT, "r_look_dof: world depth capture faulted (0x%08lX); disabled for this session\n",
			static_cast<unsigned long>(GetExceptionCode()));
	}
}

void R2LookDof_ApplyToStagedFramebuffer(
	ID3D11Device* const pDevice,
	ID3D11DeviceContext* const pContext,
	ID3D11ShaderResourceView** const ppStagedPsSrvs,
	const uint32 nStagedCount)
{
	if (s_Dof.failed || r_look_dof.GetInt() <= 0)
		return;

	__try
	{
		Dof_ApplyOnRenderThread(pDevice, pContext, ppStagedPsSrvs, nStagedCount);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s_Dof.failed = true;
		Warning(eDLL_T::CLIENT, "r_look_dof: render-thread pass faulted (0x%08lX); disabled for this session\n",
			static_cast<unsigned long>(GetExceptionCode()));
	}
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VR2LookDofBindings, [](CModule& module)
{
	// sub_180068E00: texture pool slot lookup (used by HBAO+ at 0x6CDC8 for handle 23).
	Module_CheckedRVA(module, 0x68E00,
		"48 8B 05 B1 86 24 00 0F BF D1 FF CA 8B CA 83 E2 7F C1 E9 07").GetPtr(s_pfnLookupTexSlot);

	ShaderDevice_AddShutdownCallback([]
	{
		Dof_Release();
	});
});
