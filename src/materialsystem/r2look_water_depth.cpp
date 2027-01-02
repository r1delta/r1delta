//=============================================================================//
//
// Purpose: Scene depth snapshot for translucent water depth-blend in the
//          R2/R5 LightmappedGeneric and VertexLitGeneric uber shaders.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/r2look_water_depth.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

constexpr UINT WATER_DEPTH_SRV_SLOT = 30;
constexpr UINT WATER_DEPTH_MAX_SAVED_RTVS = 4;

static const char s_szWaterDepthResolveHlsl[] = R"HLSL(
struct VSOut
{
	float4 pos : SV_Position;
};

VSOut VSMain(uint id : SV_VertexID)
{
	VSOut o;
	const float2 uv = float2((id << 1) & 2, id & 2);
	o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
	return o;
}

Texture2DMS<float> SrcDepth : register(t0);

float PSMain(VSOut i) : SV_Target
{
	return SrcDepth.Load(int2(i.pos.xy), 0);
}
)HLSL";

struct WaterDepthDevice_t
{
	ID3D11Device* m_pDevice = nullptr;
	ID3D11Texture2D* m_pSourceDepth = nullptr;
	DXGI_FORMAT m_eSourceFormat = DXGI_FORMAT_UNKNOWN;
	UINT m_nWidth = 0;
	UINT m_nHeight = 0;
	UINT m_nSamples = 0;

	// Non-MSAA path: direct CopyResource target with depth-compatible SRV.
	ComPtr<ID3D11Texture2D> m_pCopyTex;
	ComPtr<ID3D11ShaderResourceView> m_pCopySrv;

	// MSAA path: SRV of the MSAA source depth + R32_FLOAT resolve target.
	ComPtr<ID3D11ShaderResourceView> m_pMsaaSrcSrv;
	ComPtr<ID3D11Texture2D> m_pResolveTex;
	ComPtr<ID3D11RenderTargetView> m_pResolveRtv;
	ComPtr<ID3D11ShaderResourceView> m_pResolveSrv;
	ComPtr<ID3D11VertexShader> m_pResolveVs;
	ComPtr<ID3D11PixelShader> m_pResolvePs;
	ComPtr<ID3D11RasterizerState> m_pResolveRs;
	ComPtr<ID3D11BlendState> m_pResolveBs;
	ComPtr<ID3D11DepthStencilState> m_pResolveDss;

	bool m_bResolveShadersTried = false;
	bool m_bResolveShadersOk = false;
	bool m_bWarned = false;
};

static WaterDepthDevice_t s_WaterDepth;

static DXGI_FORMAT WaterDepth_SrvFormatForDepth(const DXGI_FORMAT eFormat)
{
	switch (eFormat)
	{
	case DXGI_FORMAT_R24G8_TYPELESS:     return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	case DXGI_FORMAT_R32_TYPELESS:       return DXGI_FORMAT_R32_FLOAT;
	case DXGI_FORMAT_R32G8X24_TYPELESS:  return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
	case DXGI_FORMAT_R16_TYPELESS:       return DXGI_FORMAT_R16_UNORM;
	default:                             return DXGI_FORMAT_UNKNOWN;
	}
}

void R2LookWaterDepth_Shutdown(void)
{
	s_WaterDepth = WaterDepthDevice_t{};
}

static bool WaterDepth_EnsureResolvePipeline(ID3D11Device* const pDevice)
{
	WaterDepthDevice_t& wd = s_WaterDepth;
	if (wd.m_bResolveShadersTried)
		return wd.m_bResolveShadersOk;

	wd.m_bResolveShadersTried = true;
	const HMODULE hCompiler = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	const pD3DCompile pfnCompile = hCompiler ? reinterpret_cast<pD3DCompile>(GetProcAddress(hCompiler, "D3DCompile")) : nullptr;
	if (!pfnCompile)
		return false;

	ComPtr<ID3DBlob> pVsBlob, pPsBlob, pErr;
	if (FAILED(pfnCompile(s_szWaterDepthResolveHlsl, sizeof(s_szWaterDepthResolveHlsl) - 1, "r2_water_depth_resolve",
		nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pVsBlob, &pErr)) || !pVsBlob)
		return false;
	pErr.Reset();
	if (FAILED(pfnCompile(s_szWaterDepthResolveHlsl, sizeof(s_szWaterDepthResolveHlsl) - 1, "r2_water_depth_resolve",
		nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pPsBlob, &pErr)) || !pPsBlob)
		return false;

	D3D11_RASTERIZER_DESC rsDesc = {};
	rsDesc.FillMode = D3D11_FILL_SOLID;
	rsDesc.CullMode = D3D11_CULL_NONE;
	rsDesc.DepthClipEnable = FALSE;

	D3D11_BLEND_DESC bsDesc = {};
	bsDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;

	D3D11_DEPTH_STENCIL_DESC dssDesc = {};
	dssDesc.DepthEnable = FALSE;

	if (FAILED(pDevice->CreateVertexShader(pVsBlob->GetBufferPointer(), pVsBlob->GetBufferSize(), nullptr, &wd.m_pResolveVs))
		|| FAILED(pDevice->CreatePixelShader(pPsBlob->GetBufferPointer(), pPsBlob->GetBufferSize(), nullptr, &wd.m_pResolvePs))
		|| FAILED(pDevice->CreateRasterizerState(&rsDesc, &wd.m_pResolveRs))
		|| FAILED(pDevice->CreateBlendState(&bsDesc, &wd.m_pResolveBs))
		|| FAILED(pDevice->CreateDepthStencilState(&dssDesc, &wd.m_pResolveDss)))
	{
		return false;
	}

	wd.m_bResolveShadersOk = true;
	return true;
}

static bool WaterDepth_EnsureResources(ID3D11Device* const pDevice, ID3D11Texture2D* const pDepthTex, const D3D11_TEXTURE2D_DESC& desc)
{
	WaterDepthDevice_t& wd = s_WaterDepth;
	if (wd.m_pDevice != pDevice)
	{
		R2LookWaterDepth_Shutdown();
		wd.m_pDevice = pDevice;
	}

	if (wd.m_pSourceDepth == pDepthTex && wd.m_nWidth == desc.Width && wd.m_nHeight == desc.Height
		&& wd.m_nSamples == desc.SampleDesc.Count && wd.m_eSourceFormat == desc.Format)
	{
		return (desc.SampleDesc.Count > 1) ? (wd.m_pResolveSrv != nullptr && wd.m_pMsaaSrcSrv != nullptr) : (wd.m_pCopySrv != nullptr);
	}

	wd.m_pSourceDepth = pDepthTex;
	wd.m_eSourceFormat = desc.Format;
	wd.m_nWidth = desc.Width;
	wd.m_nHeight = desc.Height;
	wd.m_nSamples = desc.SampleDesc.Count;
	wd.m_pCopyTex.Reset();
	wd.m_pCopySrv.Reset();
	wd.m_pMsaaSrcSrv.Reset();
	wd.m_pResolveTex.Reset();
	wd.m_pResolveRtv.Reset();
	wd.m_pResolveSrv.Reset();

	const DXGI_FORMAT eSrvFmt = WaterDepth_SrvFormatForDepth(desc.Format);
	if (eSrvFmt == DXGI_FORMAT_UNKNOWN || desc.ArraySize != 1)
		return false;

	if (desc.SampleDesc.Count <= 1)
	{
		D3D11_TEXTURE2D_DESC copyDesc = {};
		copyDesc.Width = desc.Width;
		copyDesc.Height = desc.Height;
		copyDesc.MipLevels = 1;
		copyDesc.ArraySize = 1;
		copyDesc.Format = desc.Format;
		copyDesc.SampleDesc.Count = 1;
		copyDesc.Usage = D3D11_USAGE_DEFAULT;
		copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = eSrvFmt;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;

		if (FAILED(pDevice->CreateTexture2D(&copyDesc, nullptr, &wd.m_pCopyTex))
			|| FAILED(pDevice->CreateShaderResourceView(wd.m_pCopyTex.Get(), &srvDesc, &wd.m_pCopySrv)))
		{
			wd.m_pCopyTex.Reset();
			wd.m_pCopySrv.Reset();
			return false;
		}
		return true;
	}

	// MSAA depth buffer: need D3D11_BIND_SHADER_RESOURCE on source to resolve sample 0.
	if (!(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) || !WaterDepth_EnsureResolvePipeline(pDevice))
		return false;

	D3D11_SHADER_RESOURCE_VIEW_DESC msaaSrvDesc = {};
	msaaSrvDesc.Format = eSrvFmt;
	msaaSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;

	D3D11_TEXTURE2D_DESC resDesc = {};
	resDesc.Width = desc.Width;
	resDesc.Height = desc.Height;
	resDesc.MipLevels = 1;
	resDesc.ArraySize = 1;
	resDesc.Format = DXGI_FORMAT_R32_FLOAT;
	resDesc.SampleDesc.Count = 1;
	resDesc.Usage = D3D11_USAGE_DEFAULT;
	resDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	if (FAILED(pDevice->CreateShaderResourceView(pDepthTex, &msaaSrvDesc, &wd.m_pMsaaSrcSrv))
		|| FAILED(pDevice->CreateTexture2D(&resDesc, nullptr, &wd.m_pResolveTex))
		|| FAILED(pDevice->CreateRenderTargetView(wd.m_pResolveTex.Get(), nullptr, &wd.m_pResolveRtv))
		|| FAILED(pDevice->CreateShaderResourceView(wd.m_pResolveTex.Get(), nullptr, &wd.m_pResolveSrv)))
	{
		wd.m_pMsaaSrcSrv.Reset();
		wd.m_pResolveTex.Reset();
		wd.m_pResolveRtv.Reset();
		wd.m_pResolveSrv.Reset();
		return false;
	}
	return true;
}

static void WaterDepth_ResolveMsaa(ID3D11DeviceContext* const pContext)
{
	WaterDepthDevice_t& wd = s_WaterDepth;

	ID3D11RenderTargetView* pOldRtvs[WATER_DEPTH_MAX_SAVED_RTVS] = {};
	ComPtr<ID3D11DepthStencilView> pOldDsv;
	pContext->OMGetRenderTargets(WATER_DEPTH_MAX_SAVED_RTVS, pOldRtvs, &pOldDsv);

	ComPtr<ID3D11VertexShader> pOldVs;
	ComPtr<ID3D11PixelShader> pOldPs;
	ComPtr<ID3D11InputLayout> pOldIl;
	ComPtr<ID3D11RasterizerState> pOldRs;
	ComPtr<ID3D11BlendState> pOldBs;
	ComPtr<ID3D11DepthStencilState> pOldDss;
	ComPtr<ID3D11ShaderResourceView> pOldSrv0;
	float oldBlendFactor[4] = {};
	UINT nOldSampleMask = 0xFFFFFFFFu;
	UINT nOldStencilRef = 0;
	D3D11_PRIMITIVE_TOPOLOGY eOldTopo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	D3D11_VIEWPORT oldVp = {};
	UINT nVpCount = 1;

	pContext->VSGetShader(&pOldVs, nullptr, nullptr);
	pContext->PSGetShader(&pOldPs, nullptr, nullptr);
	pContext->IAGetInputLayout(&pOldIl);
	pContext->IAGetPrimitiveTopology(&eOldTopo);
	pContext->RSGetState(&pOldRs);
	pContext->RSGetViewports(&nVpCount, &oldVp);
	pContext->OMGetBlendState(&pOldBs, oldBlendFactor, &nOldSampleMask);
	pContext->OMGetDepthStencilState(&pOldDss, &nOldStencilRef);
	pContext->PSGetShaderResources(0, 1, &pOldSrv0);

	// Unbind DSV first so D3D11 lets us read the MSAA depth buffer as SRV t0.
	ID3D11RenderTargetView* const pResolveRtv = wd.m_pResolveRtv.Get();
	pContext->OMSetRenderTargets(1, &pResolveRtv, nullptr);

	D3D11_VIEWPORT vp = { 0.0f, 0.0f, static_cast<float>(wd.m_nWidth), static_cast<float>(wd.m_nHeight), 0.0f, 1.0f };
	pContext->RSSetViewports(1, &vp);
	pContext->RSSetState(wd.m_pResolveRs.Get());
	const float zeroFactor[4] = {};
	pContext->OMSetBlendState(wd.m_pResolveBs.Get(), zeroFactor, 0xFFFFFFFFu);
	pContext->OMSetDepthStencilState(wd.m_pResolveDss.Get(), 0);
	pContext->IASetInputLayout(nullptr);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pContext->VSSetShader(wd.m_pResolveVs.Get(), nullptr, 0);
	pContext->PSSetShader(wd.m_pResolvePs.Get(), nullptr, 0);

	ID3D11ShaderResourceView* const pMsaaSrv = wd.m_pMsaaSrcSrv.Get();
	pContext->PSSetShaderResources(0, 1, &pMsaaSrv);
	pContext->Draw(3, 0);

	// Unbind MSAA depth SRV before restoring the original DSV.
	ID3D11ShaderResourceView* const pNullSrv = nullptr;
	pContext->PSSetShaderResources(0, 1, &pNullSrv);

	pContext->OMSetRenderTargets(WATER_DEPTH_MAX_SAVED_RTVS, pOldRtvs, pOldDsv.Get());
	for (ID3D11RenderTargetView* pRtv : pOldRtvs)
	{
		if (pRtv)
			pRtv->Release();
	}

	ID3D11ShaderResourceView* const pRestoreSrv0 = pOldSrv0.Get();
	pContext->PSSetShaderResources(0, 1, &pRestoreSrv0);
	pContext->OMSetDepthStencilState(pOldDss.Get(), nOldStencilRef);
	pContext->OMSetBlendState(pOldBs.Get(), oldBlendFactor, nOldSampleMask);
	if (nVpCount > 0)
		pContext->RSSetViewports(1, &oldVp);
	pContext->RSSetState(pOldRs.Get());
	pContext->IASetPrimitiveTopology(eOldTopo);
	pContext->IASetInputLayout(pOldIl.Get());
	pContext->PSSetShader(pOldPs.Get(), nullptr, 0);
	pContext->VSSetShader(pOldVs.Get(), nullptr, 0);
}

void R2LookWaterDepth_PrepareForDraw(ID3D11DeviceContext* const pContext)
{
	if (!pContext)
		return;

	ID3D11Device* const pDevice = ShaderDevice_GetDevice();
	if (!pDevice)
		return;

	ComPtr<ID3D11DepthStencilView> pDsv;
	pContext->OMGetRenderTargets(0, nullptr, &pDsv);
	if (!pDsv)
		return;

	ComPtr<ID3D11Resource> pRes;
	pDsv->GetResource(&pRes);
	ComPtr<ID3D11Texture2D> pDepthTex;
	if (!pRes || FAILED(pRes.As(&pDepthTex)))
		return;

	D3D11_TEXTURE2D_DESC desc = {};
	pDepthTex->GetDesc(&desc);
	if (!WaterDepth_EnsureResources(pDevice, pDepthTex.Get(), desc))
	{
		if (!s_WaterDepth.m_bWarned)
		{
			s_WaterDepth.m_bWarned = true;
			Warning(eDLL_T::MS, "R2 water depth-blend: depth buffer format %u (samples %u) unsupported; falling back to vertex alpha\n",
				static_cast<unsigned>(desc.Format), static_cast<unsigned>(desc.SampleDesc.Count));
		}
		ID3D11ShaderResourceView* const pNone = nullptr;
		pContext->PSSetShaderResources(WATER_DEPTH_SRV_SLOT, 1, &pNone);
		return;
	}

	ID3D11ShaderResourceView* pBindSrv = nullptr;
	if (desc.SampleDesc.Count <= 1)
	{
		pContext->CopyResource(s_WaterDepth.m_pCopyTex.Get(), pDepthTex.Get());
		pBindSrv = s_WaterDepth.m_pCopySrv.Get();
	}
	else
	{
		WaterDepth_ResolveMsaa(pContext);
		pBindSrv = s_WaterDepth.m_pResolveSrv.Get();
	}

	pContext->PSSetShaderResources(WATER_DEPTH_SRV_SLOT, 1, &pBindSrv);
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", R2LookWaterDepthLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		R2LookWaterDepth_Shutdown();
	});
});
