//=============================================================================//
// Purpose: Depth-of-field backport for R1Delta.
//
// Runs as a raw D3D11 fullscreen pass after the engine post-processing pass.
// The scene depth-stencil view is read through a cached SRV and the frame is
// copied to a temporary color texture before the depth-driven blur writes back
// to the current render target. The viewmodel depth range (0..0.1) is left
// sharp. Shader blobs are compiled with the system's d3dcompiler_47.dll on
// first use so the SDK does not import it.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "game/client/r2look_dof.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace
{
// materialsystem_dx11.dll globals (IDA names ppDevice / ppImmediateContext).
constexpr uint32 MATSYST_DEVICE_RVA = 0x1C1D80;
constexpr uint32 MATSYST_CONTEXT_RVA = 0x1C1D88;
constexpr float DOF_UNITS_PER_METER = 39.0f;
constexpr uint32 DOF_CB_BYTES = 80;

static ConVar r_look_dof("r_look_dof", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field post pass: 0 = off, 1 = on.");
static ConVar r_look_dof_focus("r_look_dof_focus", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field focus distance in metres; 0 = autofocus on the screen centre.",
	true, 0.0f, false, 0.0f);
static ConVar r_look_dof_range("r_look_dof_range", "35", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field distance from focus to maximum blur, in metres.", true, 1.0f, false, 0.0f);
static ConVar r_look_dof_strength("r_look_dof_strength", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Depth-of-field blur strength, 0..1.", true, 0.0f, true, 1.0f);
static ConVar r_look_dof_max_blur("r_look_dof_max_blur", "8", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Maximum depth-of-field blur radius in pixels.", true, 0.0f, true, 32.0f);
static ConVar r_look_dof_near("r_look_dof_near", "4", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Near plane used to linearize depth, in world units.", true, 0.01f, false, 0.0f);
static ConVar r_look_dof_far("r_look_dof_far", "32768", FCVAR_CLIENTDLL | FCVAR_ARCHIVE,
	"Far plane used to linearize depth, in world units.", true, 1.0f, false, 0.0f);

const char* const DOF_HLSL = R"HLSL(
cbuffer DofCB : register(b0)
{
	float4 g_TexelSize;   // xy = 1 / rt size
	float4 g_Depth;       // x near, y far, z focus (view units, <= 0 auto), w range
	float4 g_Blur;        // x max blur px, y strength
	float4 g_Rect;        // xy origin px, zw size px
	float4 g_RtSize;      // xy rt size px
};

Texture2D g_Color : register(t0);
Texture2D g_Depth : register(t1);
SamplerState g_Linear : register(s0);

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
	o.uv = p;
	return o;
}

float Linearize(float d)
{
	float n = g_Depth.x;
	float f = g_Depth.y;
	return (n * f) / max(f - d * (f - n), 0.0001);
}

float4 PSMain(VSOut i) : SV_Target
{
	float2 uv = (g_Rect.xy + i.uv * g_Rect.zw) * g_TexelSize.xy;
	float2 clampMin = (g_Rect.xy + 0.5) * g_TexelSize.xy;
	float2 clampMax = (g_Rect.xy + g_Rect.zw - 0.5) * g_TexelSize.xy;
	float2 cuv = clamp(uv, clampMin, clampMax);

	float dCenter = g_Depth.SampleLevel(g_Linear, cuv, 0).r;
	float4 center = g_Color.SampleLevel(g_Linear, cuv, 0);

	// The first-person viewmodel is drawn in DepthRange(0, 0.1): keep it sharp.
	if (dCenter < 0.1)
		return center;

	float dist = Linearize(dCenter);
	float focus = g_Depth.z;
	if (focus <= 0.0)
	{
		float2 centerUV = clamp((g_Rect.xy + g_Rect.zw * 0.5) * g_TexelSize.xy, clampMin, clampMax);
		focus = Linearize(g_Depth.SampleLevel(g_Linear, centerUV, 0).r);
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
		float2 suv = clamp(uv + off, clampMin, clampMax);
		float sd = Linearize(g_Depth.SampleLevel(g_Linear, suv, 0).r);
		// Keep a much nearer foreground pixel from bleeding into a far pixel.
		float w = saturate(1.0 - max(0.0, dist - sd) / range);
		acc += g_Color.SampleLevel(g_Linear, suv, 0) * w;
		wsum += w;
	}

	float4 outColor = acc / wsum;
	outColor.a = center.a;
	return outColor;
}
)HLSL";

struct DofConstants
{
	float texel[2];
	float texelPad[2];
	float nearZ;
	float farZ;
	float focus;
	float range;
	float maxBlur;
	float strength;
	float blurPad[2];
	float rect[4];
	float rtSize[2];
	float rtSizePad[2];
};
static_assert(sizeof(DofConstants) == DOF_CB_BYTES);

struct DofState_t
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11SamplerState> sampler;
	ComPtr<ID3D11Buffer> cb;
	ComPtr<ID3D11BlendState> blend;
	ComPtr<ID3D11DepthStencilState> depthState;
	ComPtr<ID3D11RasterizerState> raster;

	ComPtr<ID3D11Texture2D> sourceColor;
	ComPtr<ID3D11Texture2D> colorCopy;
	ComPtr<ID3D11ShaderResourceView> colorSrv;
	ComPtr<ID3D11ShaderResourceView> depthSrv;
	ComPtr<ID3D11Texture2D> sourceDepth;
	DXGI_FORMAT depthFormat = DXGI_FORMAT_UNKNOWN;
	UINT colorWidth = 0;
	UINT colorHeight = 0;
	DXGI_FORMAT colorFormat = DXGI_FORMAT_UNKNOWN;

	bool failed = false;
	bool loggedNoDepth = false;
};

static DofState_t s_Dof;

pD3DCompile Dof_GetCompile()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hModule = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		return hModule ? reinterpret_cast<pD3DCompile>(GetProcAddress(hModule, "D3DCompile")) : nullptr;
	}();
	return s_pfnCompile;
}

bool Dof_Compile(const char* pszEntry, const char* pszProfile, ComPtr<ID3DBlob>& blob)
{
	const pD3DCompile pfnCompile = Dof_GetCompile();
	if (!pfnCompile)
	{
		Warning(eDLL_T::CLIENT, "r_look_dof: d3dcompiler_47.dll is not available\n");
		return false;
	}
	ID3DBlob* pCode = nullptr;
	ID3DBlob* pErrors = nullptr;
	const HRESULT hr = pfnCompile(DOF_HLSL, strlen(DOF_HLSL), "r2look_dof.hlsl", nullptr, nullptr, pszEntry, pszProfile,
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

DXGI_FORMAT Dof_DepthSrvFormat(const DXGI_FORMAT format)
{
	switch (format)
	{
	case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
	case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
	case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
	default: return DXGI_FORMAT_UNKNOWN;
	}
}

void Dof_Release()
{
	s_Dof = DofState_t{};
}

bool Dof_EnsureDevice(ID3D11Device* pDevice)
{
	if (s_Dof.device.Get() == pDevice && s_Dof.vs && s_Dof.ps && s_Dof.cb)
		return true;

	Dof_Release();
	if (!pDevice)
		return false;

	ComPtr<ID3DBlob> vsBlob;
	ComPtr<ID3DBlob> psBlob;
	if (!Dof_Compile("VSMain", "vs_4_0", vsBlob) || !Dof_Compile("PSMain", "ps_4_0", psBlob))
	{
		s_Dof.failed = true;
		return false;
	}
	if (FAILED(pDevice->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &s_Dof.vs))
		|| FAILED(pDevice->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &s_Dof.ps)))
	{
		Warning(eDLL_T::CLIENT, "r_look_dof: failed to create DOF shaders\n");
		Dof_Release();
		s_Dof.failed = true;
		return false;
	}

	D3D11_SAMPLER_DESC samplerDesc = {};
	samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(pDevice->CreateSamplerState(&samplerDesc, &s_Dof.sampler)))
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

	s_Dof.device = pDevice;
	return true;
}

bool Dof_EnsureTargets(ID3D11Device* pDevice, ID3D11Texture2D* pColor, const D3D11_TEXTURE2D_DESC& colorDesc,
	ID3D11Texture2D* pDepth)
{
	if (s_Dof.sourceColor.Get() != pColor || s_Dof.colorWidth != colorDesc.Width
		|| s_Dof.colorHeight != colorDesc.Height || s_Dof.colorFormat != colorDesc.Format)
	{
		s_Dof.colorCopy.Reset();
		s_Dof.colorSrv.Reset();
		s_Dof.sourceColor.Reset();

		D3D11_TEXTURE2D_DESC copyDesc = colorDesc;
		copyDesc.SampleDesc.Count = 1;
		copyDesc.SampleDesc.Quality = 0;
		copyDesc.MipLevels = 1;
		copyDesc.ArraySize = 1;
		copyDesc.Usage = D3D11_USAGE_DEFAULT;
		copyDesc.CPUAccessFlags = 0;
		copyDesc.MiscFlags = 0;
		copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(pDevice->CreateTexture2D(&copyDesc, nullptr, &s_Dof.colorCopy))
			|| FAILED(pDevice->CreateShaderResourceView(s_Dof.colorCopy.Get(), nullptr, &s_Dof.colorSrv)))
		{
			Warning(eDLL_T::CLIENT, "r_look_dof: failed to create the frame copy target\n");
			return false;
		}
		s_Dof.sourceColor = pColor;
		s_Dof.colorWidth = colorDesc.Width;
		s_Dof.colorHeight = colorDesc.Height;
		s_Dof.colorFormat = colorDesc.Format;
	}

	if (!pDepth)
		return false;

	if (s_Dof.sourceDepth.Get() != pDepth)
	{
		s_Dof.depthSrv.Reset();
		s_Dof.sourceDepth.Reset();
		D3D11_TEXTURE2D_DESC depthDesc = {};
		pDepth->GetDesc(&depthDesc);
		const DXGI_FORMAT srvFormat = Dof_DepthSrvFormat(depthDesc.Format);
		if (srvFormat == DXGI_FORMAT_UNKNOWN)
		{
			if (!s_Dof.loggedNoDepth)
			{
				s_Dof.loggedNoDepth = true;
				Warning(eDLL_T::CLIENT, "r_look_dof: unsupported depth format %d; pass skipped\n", static_cast<int>(depthDesc.Format));
			}
			return false;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = srvFormat;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
		if (FAILED(pDevice->CreateShaderResourceView(pDepth, &srvDesc, &s_Dof.depthSrv)))
		{
			if (!s_Dof.loggedNoDepth)
			{
				s_Dof.loggedNoDepth = true;
				Warning(eDLL_T::CLIENT, "r_look_dof: depth texture has no shader resource view; pass skipped\n");
			}
			return false;
		}
		s_Dof.sourceDepth = pDepth;
		s_Dof.depthFormat = depthDesc.Format;
	}
	return true;
}

struct DofSaved_t
{
	ComPtr<ID3D11RenderTargetView> rtv;
	ComPtr<ID3D11DepthStencilView> dsv;
	ComPtr<ID3D11RasterizerState> raster;
	ComPtr<ID3D11BlendState> blend;
	ComPtr<ID3D11DepthStencilState> depthState;
	ComPtr<ID3D11InputLayout> layout;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11GeometryShader> gs;
	ComPtr<ID3D11SamplerState> sampler;
	ComPtr<ID3D11Buffer> vsCb;
	ComPtr<ID3D11Buffer> psCb;
	ID3D11ShaderResourceView* srvs[2] = { nullptr, nullptr };
	D3D11_VIEWPORT viewport = {};
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	FLOAT blendFactor[4] = {};
	UINT sampleMask = 0xFFFFFFFF;
	UINT stencilRef = 0;

	~DofSaved_t()
	{
		if (srvs[0])
			srvs[0]->Release();
		if (srvs[1])
			srvs[1]->Release();
	}
};

void Dof_Apply(ID3D11DeviceContext* pContext, const int* const pView)
{
	UINT nFetch = 1;
	DofSaved_t saved;
	pContext->OMGetRenderTargets(1, &saved.rtv, &saved.dsv);
	if (!saved.rtv)
		return;

	ComPtr<ID3D11Resource> colorResource;
	saved.rtv->GetResource(&colorResource);
	ComPtr<ID3D11Texture2D> colorTex;
	if (!colorResource || FAILED(colorResource.As(&colorTex)))
		return;
	D3D11_TEXTURE2D_DESC colorDesc = {};
	colorTex->GetDesc(&colorDesc);
	if (colorDesc.SampleDesc.Count > 1)
		return;

	int vx = pView[0];
	int vy = pView[1];
	int vw = pView[2];
	int vh = pView[3];
	if (vx < 0 || vy < 0 || vw <= 0 || vh <= 0)
		return;
	if (vx + vw > static_cast<int>(colorDesc.Width) || vy + vh > static_cast<int>(colorDesc.Height))
		return;

	ComPtr<ID3D11Device> device;
	pContext->GetDevice(&device);
	if (!device || !Dof_EnsureDevice(device.Get()))
		return;

	ComPtr<ID3D11Texture2D> depthTex;
	if (saved.dsv)
	{
		ComPtr<ID3D11Resource> depthResource;
		saved.dsv->GetResource(&depthResource);
		if (depthResource)
			depthResource.As(&depthTex);
	}
	if (!Dof_EnsureTargets(device.Get(), colorTex.Get(), colorDesc, depthTex.Get()))
		return;

	// Copy the frame before we bind our SRV: the current RTV cannot be sampled.
	pContext->CopyResource(s_Dof.colorCopy.Get(), colorTex.Get());

	const float flFocusMeters = r_look_dof_focus.GetFloat();
	DofConstants constants = {};
	constants.texel[0] = 1.0f / static_cast<float>(colorDesc.Width);
	constants.texel[1] = 1.0f / static_cast<float>(colorDesc.Height);
	constants.nearZ = r_look_dof_near.GetFloat();
	constants.farZ = r_look_dof_far.GetFloat();
	constants.focus = flFocusMeters > 0.0f ? flFocusMeters * DOF_UNITS_PER_METER : 0.0f;
	constants.range = r_look_dof_range.GetFloat() * DOF_UNITS_PER_METER;
	constants.maxBlur = r_look_dof_max_blur.GetFloat();
	constants.strength = r_look_dof_strength.GetFloat();
	constants.rect[0] = static_cast<float>(vx);
	constants.rect[1] = static_cast<float>(vy);
	constants.rect[2] = static_cast<float>(vw);
	constants.rect[3] = static_cast<float>(vh);
	constants.rtSize[0] = static_cast<float>(colorDesc.Width);
	constants.rtSize[1] = static_cast<float>(colorDesc.Height);
	pContext->UpdateSubresource(s_Dof.cb.Get(), 0, nullptr, &constants, 0, 0);

	pContext->RSGetViewports(&nFetch, &saved.viewport);
	pContext->RSGetState(&saved.raster);
	pContext->OMGetBlendState(&saved.blend, saved.blendFactor, &saved.sampleMask);
	pContext->OMGetDepthStencilState(&saved.depthState, &saved.stencilRef);
	pContext->IAGetInputLayout(&saved.layout);
	pContext->IAGetPrimitiveTopology(&saved.topology);
	pContext->VSGetShader(&saved.vs, nullptr, nullptr);
	pContext->PSGetShader(&saved.ps, nullptr, nullptr);
	pContext->GSGetShader(&saved.gs, nullptr, nullptr);
	pContext->PSGetShaderResources(0, 2, saved.srvs);
	pContext->PSGetSamplers(0, 1, &saved.sampler);
	pContext->VSGetConstantBuffers(0, 1, &saved.vsCb);
	pContext->PSGetConstantBuffers(0, 1, &saved.psCb);

	D3D11_VIEWPORT viewport = {};
	viewport.TopLeftX = static_cast<float>(vx);
	viewport.TopLeftY = static_cast<float>(vy);
	viewport.Width = static_cast<float>(vw);
	viewport.Height = static_cast<float>(vh);
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;
	const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	pContext->RSSetViewports(1, &viewport);
	pContext->RSSetState(s_Dof.raster.Get());
	pContext->OMSetBlendState(s_Dof.blend.Get(), blendFactor, 0xFFFFFFFF);
	pContext->OMSetDepthStencilState(s_Dof.depthState.Get(), 0);
	pContext->IASetInputLayout(nullptr);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pContext->GSSetShader(nullptr, nullptr, 0);
	pContext->VSSetShader(s_Dof.vs.Get(), nullptr, 0);
	pContext->PSSetShader(s_Dof.ps.Get(), nullptr, 0);
	pContext->VSSetConstantBuffers(0, 1, s_Dof.cb.GetAddressOf());
	pContext->PSSetConstantBuffers(0, 1, s_Dof.cb.GetAddressOf());
	pContext->PSSetShaderResources(0, 1, s_Dof.colorSrv.GetAddressOf());
	pContext->PSSetShaderResources(1, 1, s_Dof.depthSrv.GetAddressOf());
	pContext->PSSetSamplers(0, 1, s_Dof.sampler.GetAddressOf());
	pContext->Draw(3, 0);

	pContext->RSSetViewports(1, &saved.viewport);
	pContext->RSSetState(saved.raster.Get());
	pContext->OMSetBlendState(saved.blend.Get(), saved.blendFactor, saved.sampleMask);
	pContext->OMSetDepthStencilState(saved.depthState.Get(), saved.stencilRef);
	pContext->IASetInputLayout(saved.layout.Get());
	pContext->IASetPrimitiveTopology(saved.topology);
	pContext->GSSetShader(saved.gs.Get(), nullptr, 0);
	pContext->VSSetShader(saved.vs.Get(), nullptr, 0);
	pContext->PSSetShader(saved.ps.Get(), nullptr, 0);
	pContext->VSSetConstantBuffers(0, 1, saved.vsCb.GetAddressOf());
	pContext->PSSetConstantBuffers(0, 1, saved.psCb.GetAddressOf());
	pContext->PSSetShaderResources(0, 2, saved.srvs);
	pContext->PSSetSamplers(0, 1, saved.sampler.GetAddressOf());
}

void Dof_GuardedApply(const int* const pView)
{
	if (s_Dof.failed || !pView || !r_look_dof.GetBool())
		return;
	if (!g_MaterialSystemDll.GetModuleBase())
		return;
	ID3D11DeviceContext* const pContext =
		*g_MaterialSystemDll.Offset(MATSYST_CONTEXT_RVA).RCast<ID3D11DeviceContext**>();
	if (!pContext)
		return;

	__try
	{
		Dof_Apply(pContext, pView);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s_Dof.failed = true;
		Warning(eDLL_T::CLIENT, "r_look_dof: post pass faulted (0x%08lX); disabled for this session\n",
			static_cast<unsigned long>(GetExceptionCode()));
	}
}
}

void R2LookDof_ApplyNativePostPass(const int* const pView)
{
	Dof_GuardedApply(pView);
}

ON_DLL_LOAD_CLIENT("engine.dll", R2LookDofLifecycle, [](CModule&)
{
	Host_AddShutdownCallback([] { Dof_Release(); });
});
