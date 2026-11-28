//=============================================================================//
//
// Purpose: AO composite of r2_ao: HBAO+ (or XeGTAO) renders into an R16 AO
//          texture of ours; a full-screen draw multiplies it into the scene
//          (stock multiply or the r2port_ao_luma composite) and writes the
//          R8 occlusion texture the r2port_sso shaders read at t31.
//
// All state touched here is in the set TFO's HBAO+ wrapper (materialsystem
// 0x6CD50) saves and restores around the GFSDK call (0x67A40 / 0x67C30).
//
// Origin: R1Delta engine/r2port/ao/r2_ao.cpp ("composite resources").
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_ao_internal.h"
#include "materialsystem/shaderpacks.h"
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

constexpr UINT AO_COMPOSITE_CB_BYTES = 32;
constexpr UINT AO_PROBE_STRIDE = 4;   // r2port_sso_probe reads every 4th texel in each axis


struct AoComposite_t
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11PixelShader> psMul;
	ComPtr<ID3D11Buffer> cb;
	ComPtr<ID3D11BlendState> blend;
	ComPtr<ID3D11BlendState> blendMul;
	ComPtr<ID3D11DepthStencilState> depth;
	ComPtr<ID3D11RasterizerState> raster;
	ComPtr<ID3D11Texture2D> aoTex;
	ComPtr<ID3D11RenderTargetView> aoRtv;
	ComPtr<ID3D11ShaderResourceView> aoSrv;
	ComPtr<ID3D11UnorderedAccessView> aoUav;
	ComPtr<ID3D11Texture2D> sceneCopy;
	ComPtr<ID3D11ShaderResourceView> sceneSrv;
	ComPtr<ID3D11Texture2D> occTex[2];   // R8_UNORM occlusion, written this frame, read by the next (ping-pong)
	ComPtr<ID3D11RenderTargetView> occRtv[2];
	ComPtr<ID3D11ShaderResourceView> occSrv[2];
	int nOccWrite = 0;
	UINT nWidth = 0;
	UINT nHeight = 0;
	DXGI_FORMAT texFormat = DXGI_FORMAT_UNKNOWN;
	DXGI_FORMAT viewFormat = DXGI_FORMAT_UNKNOWN;
	bool bBroken = false;
	bool bLogged = false;
};

static const ShaderPackSettings_t* s_pCompositePack = nullptr;

static AoComposite_t s_Composite;
static std::atomic<bool> s_bProbeRequest = false;

void R2LookAo_ResetComposite()
{
	s_bProbeRequest = false;
	s_Composite = AoComposite_t{};
	s_pCompositePack = nullptr;
}

// Owned COM objects must be released before native device shutdown unloads D3D11.
ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", R2LookAoCompositeLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		R2LookAo_ResetComposite();
	});
});

void R2LookAo_BreakComposite(const char* pszReason)
{
	if (!s_Composite.bBroken)
		Warning(eDLL_T::MS, "r2port_ao composite disabled: %s (stock HBAO+ multiply is used)\n", pszReason);
	s_Composite.bBroken = true;
}

bool R2LookAo_IsCompositeBroken(void) { return s_Composite.bBroken; }
ID3D11RenderTargetView* R2LookAo_GetAoTarget(void) { return s_Composite.aoRtv.Get(); }
ID3D11UnorderedAccessView* R2LookAo_GetAoUav(void) { return s_Composite.aoUav.Get(); }
void R2LookAo_RequestProbe(void) { s_bProbeRequest = true; }

//-----------------------------------------------------------------------------
// Purpose: compiles the composite shaders and creates the fixed state objects
//-----------------------------------------------------------------------------
static bool AoComposite_CreateStatic(ID3D11Device* pDevice)
{
	R2LookCompileRequest request;
	request.pszEntry = "VSMain";
	request.pszProfile = "vs_4_0";
	const R2LookCompileResult vsBlob = ShaderPacks_Compile("ao_composite", request);
	request.pszEntry = "PSMain";
	request.pszProfile = "ps_4_0";
	const R2LookCompileResult psBlob = ShaderPacks_Compile("ao_composite", request);
	request.pszEntry = "PSMul";
	const R2LookCompileResult mulBlob = ShaderPacks_Compile("ao_composite", request);

	if (!vsBlob.bOk || !psBlob.bOk || !mulBlob.bOk)
	{
		R2LookAo_BreakComposite(!vsBlob.bOk ? vsBlob.svMessages.c_str() : (!psBlob.bOk ? psBlob.svMessages.c_str() : mulBlob.svMessages.c_str()));
		return false;
	}

	if (FAILED(pDevice->CreateVertexShader(vsBlob.dxbc.data(), vsBlob.dxbc.size(), nullptr, &s_Composite.vs))
		|| FAILED(pDevice->CreatePixelShader(psBlob.dxbc.data(), psBlob.dxbc.size(), nullptr, &s_Composite.ps))
		|| FAILED(pDevice->CreatePixelShader(mulBlob.dxbc.data(), mulBlob.dxbc.size(), nullptr, &s_Composite.psMul)))
	{
		R2LookAo_BreakComposite("CreateVertexShader/CreatePixelShader failed");
		return false;
	}

	const D3D11_BUFFER_DESC cbDesc = { AO_COMPOSITE_CB_BYTES, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };

	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.IndependentBlendEnable = TRUE;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;

	D3D11_BLEND_DESC mulDesc = blendDesc;
	mulDesc.RenderTarget[0].BlendEnable = TRUE;
	mulDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ZERO;
	mulDesc.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
	mulDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	mulDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	mulDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	mulDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;

	D3D11_DEPTH_STENCIL_DESC depthDesc = {};
	depthDesc.DepthEnable = FALSE;
	depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;

	D3D11_RASTERIZER_DESC rasterDesc = {};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = TRUE;

	if (FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Composite.cb))
		|| FAILED(pDevice->CreateBlendState(&blendDesc, &s_Composite.blend))
		|| FAILED(pDevice->CreateBlendState(&mulDesc, &s_Composite.blendMul))
		|| FAILED(pDevice->CreateDepthStencilState(&depthDesc, &s_Composite.depth))
		|| FAILED(pDevice->CreateRasterizerState(&rasterDesc, &s_Composite.raster)))
	{
		R2LookAo_BreakComposite("state object creation failed");
		return false;
	}

	s_Composite.device = pDevice;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: builds or resizes the textures for this render target
//-----------------------------------------------------------------------------
bool R2LookAo_EnsureComposite(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pTarget)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (pPack != s_pCompositePack)
	{
		R2LookAo_ResetComposite();
		s_pCompositePack = pPack;
	}
	if (!pPack || !ShaderPacks_HasRole("ao_composite"))
		return false;

	if (s_Composite.bBroken)
		return false;

	D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
	pTarget->GetDesc(&rtvDesc);

	if (rtvDesc.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D || rtvDesc.Texture2D.MipSlice != 0)
	{
		R2LookAo_BreakComposite("scene render target view is not a plain Texture2D mip 0 (MSAA or array)");
		return false;
	}

	ComPtr<ID3D11Resource> resource;
	pTarget->GetResource(&resource);
	ComPtr<ID3D11Texture2D> scene;

	if (!resource || FAILED(resource.As(&scene)))
	{
		R2LookAo_BreakComposite("scene render target is not a Texture2D");
		return false;
	}

	D3D11_TEXTURE2D_DESC desc = {};
	scene->GetDesc(&desc);

	if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1)
	{
		R2LookAo_BreakComposite("scene render target is multisampled or an array");
		return false;
	}

	ComPtr<ID3D11Device> device;
	pContext->GetDevice(&device);

	if (!device)
	{
		R2LookAo_BreakComposite("no device");
		return false;
	}

	if (s_Composite.device && s_Composite.device.Get() != device.Get())
	{
		R2LookAo_ResetComposite();
		s_pCompositePack = pPack;
	}
	if (!s_Composite.vs && !AoComposite_CreateStatic(device.Get()))
		return false;
	const DXGI_FORMAT viewFormat = rtvDesc.Format != DXGI_FORMAT_UNKNOWN ? rtvDesc.Format : desc.Format;

	if (s_Composite.aoTex && s_Composite.nWidth == desc.Width && s_Composite.nHeight == desc.Height
		&& s_Composite.texFormat == desc.Format && s_Composite.viewFormat == viewFormat)
		return true;

	s_Composite.aoTex.Reset(); s_Composite.aoRtv.Reset(); s_Composite.aoSrv.Reset(); s_Composite.aoUav.Reset();
	s_Composite.sceneCopy.Reset(); s_Composite.sceneSrv.Reset();

	for (int i = 0; i < 2; ++i)
	{
		s_Composite.occTex[i].Reset(); s_Composite.occRtv[i].Reset(); s_Composite.occSrv[i].Reset();
	}

	D3D11_TEXTURE2D_DESC aoDesc = {};
	aoDesc.Width = desc.Width;
	aoDesc.Height = desc.Height;
	aoDesc.MipLevels = 1;
	aoDesc.ArraySize = 1;
	aoDesc.Format = DXGI_FORMAT_R16_UNORM;
	aoDesc.SampleDesc.Count = 1;
	aoDesc.Usage = D3D11_USAGE_DEFAULT;
	aoDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

	D3D11_TEXTURE2D_DESC occDesc = aoDesc;
	occDesc.Format = DXGI_FORMAT_R8_UNORM;
	occDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	D3D11_TEXTURE2D_DESC copyDesc = desc;
	copyDesc.MipLevels = 1;
	copyDesc.Usage = D3D11_USAGE_DEFAULT;
	copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	copyDesc.CPUAccessFlags = 0;
	copyDesc.MiscFlags = 0;

	D3D11_SHADER_RESOURCE_VIEW_DESC copySrv = {};
	copySrv.Format = viewFormat;
	copySrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	copySrv.Texture2D.MipLevels = 1;

	bool bOk = SUCCEEDED(device->CreateTexture2D(&aoDesc, nullptr, &s_Composite.aoTex))
		&& SUCCEEDED(device->CreateRenderTargetView(s_Composite.aoTex.Get(), nullptr, &s_Composite.aoRtv))
		&& SUCCEEDED(device->CreateShaderResourceView(s_Composite.aoTex.Get(), nullptr, &s_Composite.aoSrv))
		&& SUCCEEDED(device->CreateUnorderedAccessView(s_Composite.aoTex.Get(), nullptr, &s_Composite.aoUav))
		&& SUCCEEDED(device->CreateTexture2D(&copyDesc, nullptr, &s_Composite.sceneCopy))
		&& SUCCEEDED(device->CreateShaderResourceView(s_Composite.sceneCopy.Get(), &copySrv, &s_Composite.sceneSrv));

	for (int i = 0; i < 2 && bOk; ++i)
	{
		bOk = SUCCEEDED(device->CreateTexture2D(&occDesc, nullptr, &s_Composite.occTex[i]))
			&& SUCCEEDED(device->CreateRenderTargetView(s_Composite.occTex[i].Get(), nullptr, &s_Composite.occRtv[i]))
			&& SUCCEEDED(device->CreateShaderResourceView(s_Composite.occTex[i].Get(), nullptr, &s_Composite.occSrv[i]));
	}

	if (!bOk)
	{
		R2LookAo_BreakComposite("texture creation failed");
		return false;
	}

	s_Composite.nWidth = desc.Width;
	s_Composite.nHeight = desc.Height;
	s_Composite.texFormat = desc.Format;
	s_Composite.viewFormat = viewFormat;

	if (!s_Composite.bLogged)
	{
		s_Composite.bLogged = true;
		DevMsg(eDLL_T::MS, "r2port_ao composite: scene target %ux%u texture format %d view format %d, AO R16_UNORM, occlusion R8_UNORM x2\n",
			desc.Width, desc.Height, static_cast<int>(desc.Format), static_cast<int>(viewFormat));
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: r2port_sso_probe: min / mean / max of the occlusion (R8) and the
//          AO (R16) texture through staging copies
//-----------------------------------------------------------------------------
static void AoComposite_Probe(ID3D11DeviceContext* pContext, ID3D11Texture2D* pOcclusion, ID3D11Texture2D* pAo)
{
	ComPtr<ID3D11Device> device;
	pContext->GetDevice(&device);

	for (int nWhich = 0; nWhich < 2; ++nWhich)
	{
		ID3D11Texture2D* const pSource = nWhich == 0 ? pOcclusion : pAo;
		D3D11_TEXTURE2D_DESC desc = {};
		pSource->GetDesc(&desc);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.BindFlags = 0;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		desc.MiscFlags = 0;

		ComPtr<ID3D11Texture2D> staging;
		if (!device || FAILED(device->CreateTexture2D(&desc, nullptr, &staging)))
			continue;

		pContext->CopyResource(staging.Get(), pSource);
		D3D11_MAPPED_SUBRESOURCE mapped = {};

		if (FAILED(pContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
			continue;

		double flSum = 0.0, flLo = 1e9, flHi = -1e9;
		size_t nCount = 0;

		for (UINT y = 0; y < desc.Height; y += AO_PROBE_STRIDE)
		{
			const uint8* const pRow = static_cast<const uint8*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;

			for (UINT x = 0; x < desc.Width; x += AO_PROBE_STRIDE)
			{
				const double v = nWhich == 0 ? pRow[x] / 255.0 : reinterpret_cast<const uint16*>(pRow)[x] / 65535.0;
				flSum += v;
				flLo = std::min(flLo, v);
				flHi = std::max(flHi, v);
				++nCount;
			}
		}

		pContext->Unmap(staging.Get(), 0);
		Msg(eDLL_T::MS, "r2port_sso_probe: %s %ux%u min %.3f mean %.3f max %.3f\n", nWhich == 0 ? "occlusion" : "ao",
			desc.Width, desc.Height, flLo, nCount ? flSum / static_cast<double>(nCount) : 0.0, flHi);
	}
}

//-----------------------------------------------------------------------------
// Purpose: draws the scene composite and, for r2port_sso, the occlusion
//          texture; returns the occlusion view to bind at t31 (or null)
//-----------------------------------------------------------------------------
ID3D11ShaderResourceView* R2LookAo_DrawComposite(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pTarget,
	const D3D11_VIEWPORT& viewport, const R2LookAoComposite_t& settings)
{
	const bool bLuma = settings.flLuma > 0.0f;
	const bool bSso = settings.flSsoStrength > 0.0f;

	if (bLuma)
	{
		ComPtr<ID3D11Resource> resource;
		pTarget->GetResource(&resource);
		pContext->CopyResource(s_Composite.sceneCopy.Get(), resource.Get());
	}

	const float params[AO_COMPOSITE_CB_BYTES / sizeof(float)] = { settings.flLuma, settings.flLumaLo,
		std::max(settings.flLumaHi, settings.flLumaLo + 1e-3f), std::clamp(settings.flSsoStrength, 0.0f, 1.0f),
		settings.bSsoDebug ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	pContext->UpdateSubresource(s_Composite.cb.Get(), 0, nullptr, params, 0, 0);

	const int nWrite = s_Composite.nOccWrite;
	ID3D11RenderTargetView* const targets[2] = { pTarget, bSso ? s_Composite.occRtv[nWrite].Get() : nullptr };

	pContext->OMSetRenderTargets(2, targets, nullptr);
	pContext->OMSetBlendState(bLuma ? s_Composite.blend.Get() : s_Composite.blendMul.Get(), nullptr, 0xFFFFFFFFu);
	pContext->OMSetDepthStencilState(s_Composite.depth.Get(), 0);
	pContext->RSSetState(s_Composite.raster.Get());
	pContext->RSSetViewports(1, &viewport);
	pContext->IASetInputLayout(nullptr);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pContext->VSSetShader(s_Composite.vs.Get(), nullptr, 0);
	pContext->GSSetShader(nullptr, nullptr, 0);
	pContext->HSSetShader(nullptr, nullptr, 0);
	pContext->DSSetShader(nullptr, nullptr, 0);
	pContext->PSSetShader(bLuma ? s_Composite.ps.Get() : s_Composite.psMul.Get(), nullptr, 0);

	ID3D11ShaderResourceView* const views[2] = { s_Composite.sceneSrv.Get(), s_Composite.aoSrv.Get() };
	pContext->PSSetShaderResources(0, 2, views);
	ID3D11Buffer* const buffers[1] = { s_Composite.cb.Get() };
	pContext->PSSetConstantBuffers(0, 1, buffers);
	pContext->Draw(3, 0);

	ID3D11ShaderResourceView* const none[2] = {};
	pContext->PSSetShaderResources(0, 2, none);

	if (!bSso)
		return nullptr;

	s_Composite.nOccWrite = nWrite ^ 1;

	if (s_bProbeRequest.exchange(false))
		AoComposite_Probe(pContext, s_Composite.occTex[nWrite].Get(), s_Composite.aoTex.Get());

	return s_Composite.occSrv[nWrite].Get();
}
