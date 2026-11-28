//=============================================================================//
//
// Purpose: GPU HUD warp render target and composite.
//
// Ported from TFORevive by Barnaby.
//
//=============================================================================//
#include "core/stdafx.h"
#include "materialsystem/hudwarp_process.h"

#include <algorithm>
#include <d3dcompiler.h>

// Shader model 4.0: the game runs on feature level 10.0 devices.
constexpr char HUDWARP_VS_TARGET[] = "vs_4_0";
constexpr char HUDWARP_PS_TARGET[] = "ps_4_0";
constexpr UINT HUDWARP_QUAD_VERTICES = 4;
constexpr UINT HUDWARP_QUAD_INDICES = 6;
constexpr UINT HUDWARP_MAX_ANISOTROPY = 16;
constexpr UINT HUDWARP_FL10_MAX_TEXTURE_DIM = 8192;

// Warp angles the engine accepts: it divides by their tangents.
constexpr float HUDWARP_MIN_WARP = 0.017453292f; // 1 degree
constexpr float HUDWARP_MAX_WARP = 1.5533430f;   // 89 degrees

// The shader's constant buffer, padded to the 16-byte multiple D3D11
// requires.
struct HudwarpConstants_t
{
	float m_flXWarp;
	float m_flXScale;
	float m_flYWarp;
	float m_flYScale;
	float m_flViewDist;
	float m_flContentScale;
	float m_flPadding[2];
};
static_assert(sizeof(HudwarpConstants_t) % 16 == 0);

struct HudwarpVertex_t
{
	float m_vPos[3];
	float m_vTexCoord[2];
};

// The engine's per-vertex warp (HudwarpTransformVertex) puts a HUD point
// (u, v) in -1..1 on a unit sphere at longitude xWarp * u and latitude
// yWarp * v, and projects the sphere from an eye viewDist behind its centre
// onto the screen, scaled so that the tangents of the warp angles map to the
// scales. The pixel shader inverts that for every screen pixel.
static const char s_szHudwarpShader[] = R"(
cbuffer ConstantBuffer : register(b0)
{
	float xWarp;
	float xScale;
	float yWarp;
	float yScale;
	float viewDist;
	float contentScale;
}

struct PSI
{
	float4 pos : SV_POSITION;
	float2 texCoord : TEXCOORD;
};

PSI VS( float4 pos : POSITION, float2 texCoord : TEXCOORD )
{
	PSI psi;
	psi.texCoord = texCoord;
	psi.pos = pos;
	return psi;
}

Texture2D<float4> Texture : register(t0);
sampler Sampler : register(s0);

static const float4 transparent = float4(0.0f, 0.0f, 0.0f, 0.0f);

// Screen position (-1..1) to HUD position (-1..1). False when the pixel
// shows nothing of the sphere.
bool Unwarp(float2 screen, out float2 hud)
{
	hud = screen / float2(xScale, yScale);

	// No curvature: scaling only.
	if (xWarp == 0.0f && yWarp == 0.0f)
		return true;

	// Ray from the eye at (0, 0, -viewDist) through the screen point, cut
	// with the unit sphere: onSphere = (plane * t, t * (viewDist + 1) - viewDist).
	float2 plane = hud * float2(tan(xWarp), tan(yWarp));
	float a = dot(plane, plane) + (viewDist + 1.0f) * (viewDist + 1.0f);
	float b = -2.0f * viewDist * (viewDist + 1.0f);
	float c = viewDist * viewDist - 1.0f;
	float discriminant = b * b - 4.0f * a * c;

	if (discriminant < 0.0f)
		return false;

	float t = (-b + sqrt(discriminant)) / (2.0f * a);
	float3 onSphere = float3(plane * t, t * (viewDist + 1.0f) - viewDist);

	if (onSphere.z <= 0.0f)
		return false;

	hud = float2(atan2(onSphere.x, onSphere.z) / xWarp, asin(clamp(onSphere.y, -1.0f, 1.0f)) / yWarp);
	return true;
}

float4 PS(PSI psi) : SV_TARGET
{
	if (xScale == 0.0f || yScale == 0.0f)
		return transparent;

	float2 hud;

	if (!Unwarp((psi.texCoord - 0.5f) * 2.0f, hud))
		return transparent;

	float2 uv = hud * contentScale * 0.5f + 0.5f;

	if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f)
		return transparent;

	return Texture.Sample(Sampler, uv);
}
)";

//-----------------------------------------------------------------------------
// Purpose: D3DCompile from the system's d3dcompiler_47.dll, bound at first
//          use so the SDK does not import it
// Output : nullptr when the system has no shader compiler
//-----------------------------------------------------------------------------
static pD3DCompile Hudwarp_GetCompiler()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hCompiler = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

		if (!hCompiler)
		{
			Warning(eDLL_T::MS, "GPU HUD warp: %s is not available (error %lu)\n", D3DCOMPILER_DLL_A, GetLastError());
			return nullptr;
		}

		// Kept loaded for the process lifetime.
		return reinterpret_cast<pD3DCompile>(GetProcAddress(hCompiler, "D3DCompile"));
	}();

	return s_pfnCompile;
}

//-----------------------------------------------------------------------------
// Purpose: compiles one entry point of the HUD warp shader
//-----------------------------------------------------------------------------
static ID3DBlob* Hudwarp_CompileShader(const char* const pszEntryPoint, const char* const pszTarget)
{
	const pD3DCompile pfnCompile = Hudwarp_GetCompiler();

	if (!pfnCompile)
		return nullptr;

	ID3DBlob* pCode = nullptr;
	ID3DBlob* pErrors = nullptr;

	const HRESULT hr = pfnCompile(s_szHudwarpShader, sizeof(s_szHudwarpShader) - 1, "hudwarp", nullptr, nullptr,
		pszEntryPoint, pszTarget, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErrors);

	if (FAILED(hr))
	{
		Warning(eDLL_T::MS, "GPU HUD warp: compiling %s (%s) failed (0x%08lX): %s\n", pszEntryPoint, pszTarget, hr,
			pErrors ? static_cast<const char*>(pErrors->GetBufferPointer()) : "no compiler output");

		if (pCode)
			pCode->Release();

		pCode = nullptr;
	}

	if (pErrors)
		pErrors->Release();

	return pCode;
}

//-----------------------------------------------------------------------------
// Purpose: releases a COM pointer member and clears it
//-----------------------------------------------------------------------------
template <typename T>
static void Hudwarp_SafeRelease(T*& pObject)
{
	if (pObject)
	{
		pObject->Release();
		pObject = nullptr;
	}
}

//-----------------------------------------------------------------------------
// Purpose: logs a failed D3D11 call
// Output : true when 'hr' is a success code
//-----------------------------------------------------------------------------
static bool Hudwarp_Check(const HRESULT hr, const char* const pszWhat)
{
	if (SUCCEEDED(hr))
		return true;

	Warning(eDLL_T::MS, "GPU HUD warp: %s failed (0x%08lX)\n", pszWhat, hr);
	return false;
}

CHudwarpProcess::CHudwarpProcess(ID3D11Device* const pDevice, ID3D11DeviceContext* const pContext)
	: m_pDevice(pDevice)
	, m_pContext(pContext)
	, m_bValid(false)
	, m_bActive(false)
	, m_pVertexShader(nullptr)
	, m_pPixelShader(nullptr)
	, m_pVertexLayout(nullptr)
	, m_pVertexBuffer(nullptr)
	, m_pIndexBuffer(nullptr)
	, m_pConstantBuffer(nullptr)
	, m_pSamplerState(nullptr)
	, m_pBlendState(nullptr)
	, m_pRasterizerState(nullptr)
	, m_pRenderTexture(nullptr)
	, m_pRenderTargetView(nullptr)
	, m_pShaderResourceView(nullptr)
	, m_targetViewport()
	, m_nWidth(0)
	, m_nHeight(0)
	, m_targetFormat(DXGI_FORMAT_UNKNOWN)
	, m_pOriginalRenderTargetView(nullptr)
	, m_pOriginalDepthStencilView(nullptr)
	, m_nOriginalViewports(0)
	, m_originalViewports()
{
	m_bValid = CreateShaders() && CreateStaticResources();
}

CHudwarpProcess::~CHudwarpProcess()
{
	ReleaseSavedTarget();
	ReleaseTarget();

	Hudwarp_SafeRelease(m_pRasterizerState);
	Hudwarp_SafeRelease(m_pBlendState);
	Hudwarp_SafeRelease(m_pSamplerState);
	Hudwarp_SafeRelease(m_pConstantBuffer);
	Hudwarp_SafeRelease(m_pIndexBuffer);
	Hudwarp_SafeRelease(m_pVertexBuffer);
	Hudwarp_SafeRelease(m_pVertexLayout);
	Hudwarp_SafeRelease(m_pPixelShader);
	Hudwarp_SafeRelease(m_pVertexShader);
}

//-----------------------------------------------------------------------------
// Purpose: compiles the shaders and creates the vertex input layout
//-----------------------------------------------------------------------------
bool CHudwarpProcess::CreateShaders()
{
	ID3DBlob* const pVertexCode = Hudwarp_CompileShader("VS", HUDWARP_VS_TARGET);

	if (!pVertexCode)
		return false;

	const D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};

	const bool bVertex = Hudwarp_Check(m_pDevice->CreateVertexShader(pVertexCode->GetBufferPointer(), pVertexCode->GetBufferSize(), nullptr, &m_pVertexShader), "CreateVertexShader")
		&& Hudwarp_Check(m_pDevice->CreateInputLayout(layout, ARRAYSIZE(layout), pVertexCode->GetBufferPointer(), pVertexCode->GetBufferSize(), &m_pVertexLayout), "CreateInputLayout");

	pVertexCode->Release();

	if (!bVertex)
		return false;

	ID3DBlob* const pPixelCode = Hudwarp_CompileShader("PS", HUDWARP_PS_TARGET);

	if (!pPixelCode)
		return false;

	const bool bPixel = Hudwarp_Check(m_pDevice->CreatePixelShader(pPixelCode->GetBufferPointer(), pPixelCode->GetBufferSize(), nullptr, &m_pPixelShader), "CreatePixelShader");

	pPixelCode->Release();
	return bPixel;
}

//-----------------------------------------------------------------------------
// Purpose: creates the size independent resources: full-screen quad,
//          constant buffer, sampler, blend and rasterizer state
//-----------------------------------------------------------------------------
bool CHudwarpProcess::CreateStaticResources()
{
	const HudwarpConstants_t constants = { 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, HUDWARP_CONTENT_SCALE };

	D3D11_BUFFER_DESC constantDesc = {};
	constantDesc.ByteWidth = sizeof(HudwarpConstants_t);
	constantDesc.Usage = D3D11_USAGE_DEFAULT;
	constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	D3D11_SUBRESOURCE_DATA constantData = {};
	constantData.pSysMem = &constants;

	if (!Hudwarp_Check(m_pDevice->CreateBuffer(&constantDesc, &constantData, &m_pConstantBuffer), "CreateBuffer (constants)"))
		return false;

	// Full-screen quad in clip space; texture coordinates span the target.
	const HudwarpVertex_t vertices[HUDWARP_QUAD_VERTICES] =
	{
		{ { -1.0f,  1.0f, 1.0f }, { 0.0f, 0.0f } },
		{ {  1.0f,  1.0f, 1.0f }, { 1.0f, 0.0f } },
		{ {  1.0f, -1.0f, 1.0f }, { 1.0f, 1.0f } },
		{ { -1.0f, -1.0f, 1.0f }, { 0.0f, 1.0f } },
	};

	D3D11_BUFFER_DESC vertexDesc = {};
	vertexDesc.ByteWidth = sizeof(vertices);
	vertexDesc.Usage = D3D11_USAGE_DEFAULT;
	vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	vertexDesc.StructureByteStride = sizeof(HudwarpVertex_t);

	D3D11_SUBRESOURCE_DATA vertexData = {};
	vertexData.pSysMem = vertices;

	if (!Hudwarp_Check(m_pDevice->CreateBuffer(&vertexDesc, &vertexData, &m_pVertexBuffer), "CreateBuffer (vertices)"))
		return false;

	const UINT indices[HUDWARP_QUAD_INDICES] = { 0, 1, 2, 0, 2, 3 };

	D3D11_BUFFER_DESC indexDesc = {};
	indexDesc.ByteWidth = sizeof(indices);
	indexDesc.Usage = D3D11_USAGE_DEFAULT;
	indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
	indexDesc.StructureByteStride = sizeof(UINT);

	D3D11_SUBRESOURCE_DATA indexData = {};
	indexData.pSysMem = indices;

	if (!Hudwarp_Check(m_pDevice->CreateBuffer(&indexDesc, &indexData, &m_pIndexBuffer), "CreateBuffer (indices)"))
		return false;

	D3D11_SAMPLER_DESC samplerDesc = {};
	samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
	samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
	samplerDesc.MaxAnisotropy = HUDWARP_MAX_ANISOTROPY;
	samplerDesc.MinLOD = 0.0f;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;

	if (!Hudwarp_Check(m_pDevice->CreateSamplerState(&samplerDesc, &m_pSamplerState), "CreateSamplerState"))
		return false;

	// The blend the game uses to draw the HUD on top of the final image.
	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_INV_DEST_ALPHA;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	if (!Hudwarp_Check(m_pDevice->CreateBlendState(&blendDesc, &m_pBlendState), "CreateBlendState"))
		return false;

	D3D11_RASTERIZER_DESC rasterizerDesc = {};
	rasterizerDesc.FillMode = D3D11_FILL_SOLID;
	rasterizerDesc.CullMode = D3D11_CULL_BACK;
	rasterizerDesc.FrontCounterClockwise = FALSE;
	rasterizerDesc.DepthClipEnable = TRUE;

	return Hudwarp_Check(m_pDevice->CreateRasterizerState(&rasterizerDesc, &m_pRasterizerState), "CreateRasterizerState");
}

//-----------------------------------------------------------------------------
// Purpose: creates the overscanned HUD target sized for 1:1 texel density
//          inside the central HUDWARP_CONTENT_SCALE region
//-----------------------------------------------------------------------------
bool CHudwarpProcess::CreateTarget(const unsigned int nWidth, const unsigned int nHeight, const DXGI_FORMAT format)
{
	ReleaseTarget();

	const float flTargetScale = 1.0f / HUDWARP_CONTENT_SCALE;
	const UINT nMaxDim = m_pDevice->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0
		? static_cast<UINT>(D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
		: HUDWARP_FL10_MAX_TEXTURE_DIM;
	const UINT nTargetWidth = std::clamp(static_cast<UINT>(static_cast<float>(nWidth) * flTargetScale + 0.5f), 1u, nMaxDim);
	const UINT nTargetHeight = std::clamp(static_cast<UINT>(static_cast<float>(nHeight) * flTargetScale + 0.5f), 1u, nMaxDim);

	D3D11_TEXTURE2D_DESC textureDesc = {};
	textureDesc.Width = nTargetWidth;
	textureDesc.Height = nTargetHeight;
	textureDesc.MipLevels = 1;
	textureDesc.ArraySize = 1;
	textureDesc.Format = format;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.Usage = D3D11_USAGE_DEFAULT;
	textureDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	if (!Hudwarp_Check(m_pDevice->CreateTexture2D(&textureDesc, nullptr, &m_pRenderTexture), "CreateTexture2D"))
		return false;

	D3D11_RENDER_TARGET_VIEW_DESC targetViewDesc = {};
	targetViewDesc.Format = format;
	targetViewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;

	if (!Hudwarp_Check(m_pDevice->CreateRenderTargetView(m_pRenderTexture, &targetViewDesc, &m_pRenderTargetView), "CreateRenderTargetView"))
	{
		ReleaseTarget();
		return false;
	}

	D3D11_SHADER_RESOURCE_VIEW_DESC shaderViewDesc = {};
	shaderViewDesc.Format = format;
	shaderViewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	shaderViewDesc.Texture2D.MipLevels = 1;

	if (!Hudwarp_Check(m_pDevice->CreateShaderResourceView(m_pRenderTexture, &shaderViewDesc, &m_pShaderResourceView), "CreateShaderResourceView"))
	{
		ReleaseTarget();
		return false;
	}

	m_targetViewport = {};
	m_targetViewport.Width = static_cast<float>(nTargetWidth);
	m_targetViewport.Height = static_cast<float>(nTargetHeight);
	m_targetViewport.MinDepth = 0.0f;
	m_targetViewport.MaxDepth = 1.0f;

	m_nWidth = nWidth;
	m_nHeight = nHeight;
	m_targetFormat = format;
	return true;
}

void CHudwarpProcess::ReleaseTarget()
{
	Hudwarp_SafeRelease(m_pShaderResourceView);
	Hudwarp_SafeRelease(m_pRenderTargetView);
	Hudwarp_SafeRelease(m_pRenderTexture);

	m_nWidth = 0;
	m_nHeight = 0;
	m_targetFormat = DXGI_FORMAT_UNKNOWN;
}

void CHudwarpProcess::ReleaseSavedTarget()
{
	Hudwarp_SafeRelease(m_pOriginalRenderTargetView);
	Hudwarp_SafeRelease(m_pOriginalDepthStencilView);
	m_bActive = false;
}

//-----------------------------------------------------------------------------
// Purpose: redirects drawing to the HUD target
// Output : false when nothing is bound to draw onto or the target could not
//          be created; drawing then stays on the bound target
//-----------------------------------------------------------------------------
bool CHudwarpProcess::Begin()
{
	if (!m_bValid || m_bActive)
		return false;

	m_pContext->OMGetRenderTargets(1, &m_pOriginalRenderTargetView, &m_pOriginalDepthStencilView);

	if (!m_pOriginalRenderTargetView)
	{
		ReleaseSavedTarget();
		return false;
	}

	// Size and format of the frame the HUD is composited onto.
	ID3D11Resource* pResource = nullptr;
	m_pOriginalRenderTargetView->GetResource(&pResource);

	D3D11_TEXTURE2D_DESC frameDesc = {};
	ID3D11Texture2D* pFrameTexture = nullptr;

	if (pResource && SUCCEEDED(pResource->QueryInterface(IID_PPV_ARGS(&pFrameTexture))))
	{
		pFrameTexture->GetDesc(&frameDesc);
		pFrameTexture->Release();
	}

	if (pResource)
		pResource->Release();

	D3D11_RENDER_TARGET_VIEW_DESC frameViewDesc = {};
	m_pOriginalRenderTargetView->GetDesc(&frameViewDesc);

	if (!frameDesc.Width || !frameDesc.Height)
	{
		ReleaseSavedTarget();
		return false;
	}

	if (frameDesc.Width != m_nWidth || frameDesc.Height != m_nHeight || frameViewDesc.Format != m_targetFormat)
	{
		if (!CreateTarget(frameDesc.Width, frameDesc.Height, frameViewDesc.Format))
		{
			ReleaseSavedTarget();
			return false;
		}
	}

	m_nOriginalViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	m_pContext->RSGetViewports(&m_nOriginalViewports, m_originalViewports);

	m_pContext->RSSetViewports(1, &m_targetViewport);
	m_pContext->OMSetRenderTargets(1, &m_pRenderTargetView, nullptr);

	const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	m_pContext->ClearRenderTargetView(m_pRenderTargetView, clearColor);

	m_bActive = true;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: draws the HUD target onto the frame through the warp shader
//-----------------------------------------------------------------------------
void CHudwarpProcess::Finish(const HudwarpSettings_t& settings)
{
	if (!m_bActive)
		return;

	// Save the pipeline state the composite changes; every Get adds a
	// reference that is released after the restore.
	ID3D11BlendState* pOriginalBlendState = nullptr;
	float originalBlendFactor[4];
	UINT nOriginalSampleMask = 0;
	m_pContext->OMGetBlendState(&pOriginalBlendState, originalBlendFactor, &nOriginalSampleMask);

	ID3D11VertexShader* pOriginalVertexShader = nullptr;
	ID3D11PixelShader* pOriginalPixelShader = nullptr;
	m_pContext->VSGetShader(&pOriginalVertexShader, nullptr, nullptr);
	m_pContext->PSGetShader(&pOriginalPixelShader, nullptr, nullptr);

	ID3D11Buffer* pOriginalVertexBuffer = nullptr;
	UINT nOriginalVertexStride = 0;
	UINT nOriginalVertexOffset = 0;
	ID3D11InputLayout* pOriginalVertexLayout = nullptr;
	ID3D11Buffer* pOriginalIndexBuffer = nullptr;
	DXGI_FORMAT originalIndexFormat = DXGI_FORMAT_UNKNOWN;
	UINT nOriginalIndexOffset = 0;
	D3D11_PRIMITIVE_TOPOLOGY originalTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	m_pContext->IAGetVertexBuffers(0, 1, &pOriginalVertexBuffer, &nOriginalVertexStride, &nOriginalVertexOffset);
	m_pContext->IAGetInputLayout(&pOriginalVertexLayout);
	m_pContext->IAGetIndexBuffer(&pOriginalIndexBuffer, &originalIndexFormat, &nOriginalIndexOffset);
	m_pContext->IAGetPrimitiveTopology(&originalTopology);

	ID3D11RasterizerState* pOriginalRasterizerState = nullptr;
	m_pContext->RSGetState(&pOriginalRasterizerState);

	ID3D11Buffer* pOriginalVSConstantBuffer = nullptr;
	ID3D11Buffer* pOriginalPSConstantBuffer = nullptr;
	m_pContext->VSGetConstantBuffers(0, 1, &pOriginalVSConstantBuffer);
	m_pContext->PSGetConstantBuffers(0, 1, &pOriginalPSConstantBuffer);

	ID3D11ShaderResourceView* pOriginalPSShaderView = nullptr;
	m_pContext->PSGetShaderResources(0, 1, &pOriginalPSShaderView);

	ID3D11SamplerState* pOriginalPSSampler = nullptr;
	m_pContext->PSGetSamplers(0, 1, &pOriginalPSSampler);

	// Composite onto the frame.
	m_pContext->OMSetBlendState(m_pBlendState, nullptr, 0xFFFFFFFF);
	m_pContext->OMSetRenderTargets(1, &m_pOriginalRenderTargetView, nullptr);

	m_pContext->VSSetShader(m_pVertexShader, nullptr, 0);
	m_pContext->PSSetShader(m_pPixelShader, nullptr, 0);

	const UINT nStride = sizeof(HudwarpVertex_t);
	const UINT nOffset = 0;
	m_pContext->IASetVertexBuffers(0, 1, &m_pVertexBuffer, &nStride, &nOffset);
	m_pContext->IASetInputLayout(m_pVertexLayout);
	m_pContext->IASetIndexBuffer(m_pIndexBuffer, DXGI_FORMAT_R32_UINT, 0);
	m_pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	HudwarpConstants_t constants = {};
	constants.m_flXWarp = settings.m_flXWarp;
	constants.m_flXScale = settings.m_flXScale;
	constants.m_flYWarp = settings.m_flYWarp;
	constants.m_flYScale = settings.m_flYScale;
	constants.m_flViewDist = settings.m_flViewDist;
	constants.m_flContentScale = HUDWARP_CONTENT_SCALE;

	// Both angles at 0 means no curvature; a single 0 would divide by 0, as
	// it does in the engine's own warp.
	if (constants.m_flXWarp != 0.0f || constants.m_flYWarp != 0.0f)
	{
		constants.m_flXWarp = std::clamp(constants.m_flXWarp, HUDWARP_MIN_WARP, HUDWARP_MAX_WARP);
		constants.m_flYWarp = std::clamp(constants.m_flYWarp, HUDWARP_MIN_WARP, HUDWARP_MAX_WARP);
	}
	m_pContext->UpdateSubresource(m_pConstantBuffer, 0, nullptr, &constants, 0, 0);

	m_pContext->VSSetConstantBuffers(0, 1, &m_pConstantBuffer);
	m_pContext->PSSetConstantBuffers(0, 1, &m_pConstantBuffer);
	m_pContext->PSSetShaderResources(0, 1, &m_pShaderResourceView);
	m_pContext->PSSetSamplers(0, 1, &m_pSamplerState);
	m_pContext->RSSetState(m_pRasterizerState);
	m_pContext->RSSetViewports(m_nOriginalViewports, m_originalViewports);

	m_pContext->DrawIndexed(HUDWARP_QUAD_INDICES, 0, 0);

	// Restore. The HUD target's view is unbound from the pixel shader before
	// the next Begin binds it as a render target.
	m_pContext->VSSetShader(pOriginalVertexShader, nullptr, 0);
	m_pContext->PSSetShader(pOriginalPixelShader, nullptr, 0);
	m_pContext->IASetVertexBuffers(0, 1, &pOriginalVertexBuffer, &nOriginalVertexStride, &nOriginalVertexOffset);
	m_pContext->IASetInputLayout(pOriginalVertexLayout);
	m_pContext->IASetIndexBuffer(pOriginalIndexBuffer, originalIndexFormat, nOriginalIndexOffset);
	m_pContext->IASetPrimitiveTopology(originalTopology);
	m_pContext->OMSetRenderTargets(1, &m_pOriginalRenderTargetView, m_pOriginalDepthStencilView);
	m_pContext->OMSetBlendState(pOriginalBlendState, originalBlendFactor, nOriginalSampleMask);
	m_pContext->RSSetState(pOriginalRasterizerState);
	m_pContext->VSSetConstantBuffers(0, 1, &pOriginalVSConstantBuffer);
	m_pContext->PSSetConstantBuffers(0, 1, &pOriginalPSConstantBuffer);
	m_pContext->PSSetShaderResources(0, 1, &pOriginalPSShaderView);
	m_pContext->PSSetSamplers(0, 1, &pOriginalPSSampler);

	Hudwarp_SafeRelease(pOriginalBlendState);
	Hudwarp_SafeRelease(pOriginalVertexShader);
	Hudwarp_SafeRelease(pOriginalPixelShader);
	Hudwarp_SafeRelease(pOriginalVertexBuffer);
	Hudwarp_SafeRelease(pOriginalVertexLayout);
	Hudwarp_SafeRelease(pOriginalIndexBuffer);
	Hudwarp_SafeRelease(pOriginalRasterizerState);
	Hudwarp_SafeRelease(pOriginalVSConstantBuffer);
	Hudwarp_SafeRelease(pOriginalPSConstantBuffer);
	Hudwarp_SafeRelease(pOriginalPSShaderView);
	Hudwarp_SafeRelease(pOriginalPSSampler);

	ReleaseSavedTarget();
}
