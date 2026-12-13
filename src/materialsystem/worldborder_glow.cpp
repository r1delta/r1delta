//=============================================================================//
//
// Purpose: Contact glow of the world border wall.
//
// The client queues the vertices of a view's wall and a marker through
// IMatRenderContext::BeginPIXEvent, as the GPU HUD warp does (hudwarp_render.cpp
// owns the hook and hands the events here). The marker is executed in order
// with the wall's own draw on the thread that issues the D3D11 calls. There the
// wall is drawn once more, additive, by a pixel shader that reads the scene's
// depth: a wall pixel just in front of the scene glows, one behind it is not
// drawn. The depth buffer is read, so it cannot be bound for the depth test.
//
// A device whose depth buffer cannot be read by a shader has no glow; the wall
// itself does not depend on this pass.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/worldborder_glow.h"
#include "materialsystem/cmaterialsystem.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <deque>
#include <memory>

using Microsoft::WRL::ComPtr;

// BeginPIXEvent color of the marker; the low byte is the frame's sequence
// number (the stock function ignores the color and the name).
constexpr unsigned long WBGLOW_MARKER_BASE = 0x52444200ul;
constexpr unsigned long WBGLOW_MARKER_MASK = 0xFFFFFF00ul;
constexpr char WBGLOW_MARKER_NAME[] = "R1D_BORDER_GLOW";

// Frames queued and not yet drawn; more means the markers are not executed.
constexpr size_t WBGLOW_MAX_PENDING = 8;
constexpr UINT WBGLOW_MIN_VERTEX_BYTES = 64 * 1024;
constexpr int WBGLOW_TIMING_SLOTS = 8;
constexpr int WBGLOW_TIMING_FRAMES = 240;

// Shader model 4.0: the game runs on feature level 10.0 devices.
constexpr char WBGLOW_VS_TARGET[] = "vs_4_0";
constexpr char WBGLOW_PS_TARGET[] = "ps_4_0";

struct WorldBorderGlowConstants_t
{
	float m_ViewProj[16];
	float m_flDepthOffset;
	float m_flDepthScale;
	float m_flWidth;
	float m_flBrightness;
};
static_assert(sizeof(WorldBorderGlowConstants_t) % 16 == 0);

// The glow of a wall pixel falls from the contact with the scene to nothing at
// 'width' behind the wall: a wide halo in the wall's color, and a thin core
// that is nearly white.
static const char s_szWorldBorderGlowShader[] = R"(
cbuffer GlowConstants : register(b0)
{
	row_major float4x4 viewProj;
	float depthOffset;
	float depthScale;
	float width;
	float brightness;
}

struct VSI
{
	float3 pos : POSITION;
	float4 color : COLOR;
	float2 texCoord : TEXCOORD;
};

struct PSI
{
	float4 pos : SV_POSITION;
	float3 color : COLOR;
	float viewDepth : TEXCOORD;
};

PSI VS(VSI vsi)
{
	PSI psi;
	psi.pos = mul(viewProj, float4(vsi.pos, 1.0f));
	psi.color = vsi.color.rgb;
	psi.viewDepth = psi.pos.w;
	return psi;
}

#if GLOW_MSAA
Texture2DMS<float, GLOW_MSAA> SceneDepth : register(t0);
#else
Texture2D<float> SceneDepth : register(t0);
#endif

float4 PS(PSI psi) : SV_TARGET
{
#if GLOW_MSAA
	float depth = SceneDepth.Load(int2(psi.pos.xy), 0);
#else
	float depth = SceneDepth.Load(int3(psi.pos.xy, 0));
#endif

	// How far the scene is behind this wall pixel.
	float gap = depthScale / (depth - depthOffset) - psi.viewDepth;
	clip(gap);

	float halo = saturate(1.0f - gap / width);
	float core = saturate(1.0f - gap / (width * 0.18f));
	float3 color = psi.color * (halo * halo * 0.5f) + lerp(psi.color, float3(1.0f, 1.0f, 1.0f), 0.65f) * (core * core * 0.85f);

	return float4(color * brightness, 0.0f);
}
)";

struct WorldBorderGlowPending_t
{
	uint32 m_nSeq;
	WorldBorderGlowFrame_t m_Frame;
	std::vector<uint8> m_Verts;
};

struct WorldBorderGlowTimingSlot_t
{
	ComPtr<ID3D11Query> m_pDisjoint;
	ComPtr<ID3D11Query> m_pBegin;
	ComPtr<ID3D11Query> m_pEnd;
	bool m_bIssued = false;
};

// Everything of a device; used on the thread that issues the D3D11 calls and
// released before the device shuts down.
struct WorldBorderGlowDevice_t
{
	ComPtr<ID3D11Device> m_pDevice;
	bool m_bValid = false;
	ComPtr<ID3D11VertexShader> m_pVertexShader;
	ComPtr<ID3D11PixelShader> m_pPixelShader;
	ComPtr<ID3D11PixelShader> m_pPixelShaderMsaa;   // for a depth buffer of m_nMsaaSamples samples
	UINT m_nMsaaSamples = 0;
	ComPtr<ID3D11InputLayout> m_pVertexLayout;
	ComPtr<ID3D11Buffer> m_pConstantBuffer;
	ComPtr<ID3D11Buffer> m_pVertexBuffer;
	UINT m_nVertexBufferBytes = 0;
	ComPtr<ID3D11BlendState> m_pBlendState;
	ComPtr<ID3D11DepthStencilState> m_pDepthStencilState;
	ComPtr<ID3D11RasterizerState> m_pRasterizerState;

	// The view of the depth texture drawn with last; its reference keeps that
	// texture, and so its address, until another one replaces it.
	ID3D11Texture2D* m_pDepthTexture = nullptr;
	ComPtr<ID3D11ShaderResourceView> m_pDepthView;
	bool m_bDepthMsaa = false;
	UINT m_nFailedMsaaSamples = 0;                  // no pixel shader could be made for this count

	WorldBorderGlowTimingSlot_t m_Timing[WBGLOW_TIMING_SLOTS];
	int m_nTimingSlot = 0;
};

static WorldBorderGlowDevice_t s_GlowDevice;

static SRWLOCK s_GlowQueueLock = SRWLOCK_INIT;
static std::deque<std::unique_ptr<WorldBorderGlowPending_t>> s_GlowPending;
static std::vector<std::unique_ptr<WorldBorderGlowPending_t>> s_GlowFree;
static uint32 s_nGlowSeq = 0;

// For r1d_border_status.
static std::atomic<const char*> s_pszGlowState{ "no wall drawn with a glow yet" };
static std::atomic<uint64> s_nGlowDraws{ 0 };
static std::atomic<uint64> s_nGlowDropped{ 0 };
static std::atomic<uint32> s_nGlowTargetFormat{ 0 };
static std::atomic<uint32> s_nGlowDepthFormat{ 0 };
static std::atomic<uint32> s_nGlowWidth{ 0 };
static std::atomic<uint32> s_nGlowHeight{ 0 };
static std::atomic<uint32> s_nGlowSamples{ 0 };
static std::atomic<int> s_nGlowTimingFramesLeft{ 0 };
static std::atomic<uint32> s_nGlowTimedFrames{ 0 };
static std::atomic<uint64> s_nGlowTimedNanoseconds{ 0 };

//-----------------------------------------------------------------------------
// Purpose: records why this view's wall has no glow, logging a new reason once
//-----------------------------------------------------------------------------
static void WorldBorderGlow_SetState(const char* const pszState, const bool bFailure)
{
	if (s_pszGlowState.exchange(pszState, std::memory_order_relaxed) != pszState && bFailure)
		Warning(eDLL_T::MS, "World border glow: %s\n", pszState);
}

//-----------------------------------------------------------------------------
// Purpose: D3DCompile from the system's d3dcompiler_47.dll, bound at first
//          use so the SDK does not import it
//-----------------------------------------------------------------------------
static pD3DCompile WorldBorderGlow_GetCompiler()
{
	static const pD3DCompile s_pfnCompile = []() -> pD3DCompile
	{
		const HMODULE hCompiler = LoadLibraryExW(D3DCOMPILER_DLL_W, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

		// Kept loaded for the process lifetime.
		return hCompiler ? reinterpret_cast<pD3DCompile>(GetProcAddress(hCompiler, "D3DCompile")) : nullptr;
	}();

	return s_pfnCompile;
}

// nMsaaSamples: samples of the depth buffer the pixel shader reads, 0 for one
// that is not multisampled (shader model 4.0 has no unsized multisampled texture)
static ComPtr<ID3DBlob> WorldBorderGlow_Compile(const char* const pszEntryPoint, const char* const pszTarget, const UINT nMsaaSamples)
{
	const pD3DCompile pfnCompile = WorldBorderGlow_GetCompiler();

	if (!pfnCompile)
	{
		Warning(eDLL_T::MS, "World border glow: %s is not available\n", D3DCOMPILER_DLL_A);
		return nullptr;
	}

	char szSamples[16];
	snprintf(szSamples, sizeof(szSamples), "%u", nMsaaSamples);
	const D3D_SHADER_MACRO macros[] = { { "GLOW_MSAA", szSamples }, { nullptr, nullptr } };
	ComPtr<ID3DBlob> pCode;
	ComPtr<ID3DBlob> pErrors;

	const HRESULT hr = pfnCompile(s_szWorldBorderGlowShader, sizeof(s_szWorldBorderGlowShader) - 1, "worldborder_glow", macros, nullptr,
		pszEntryPoint, pszTarget, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErrors);

	if (FAILED(hr))
	{
		Warning(eDLL_T::MS, "World border glow: compiling %s (%s) failed (0x%08lX): %s\n", pszEntryPoint, pszTarget, hr,
			pErrors ? static_cast<const char*>(pErrors->GetBufferPointer()) : "no compiler output");
		return nullptr;
	}

	return pCode;
}

//-----------------------------------------------------------------------------
// Purpose: creates the shaders and the states for a device
// Output : false when the device cannot draw the glow; not tried again for it
//-----------------------------------------------------------------------------
static bool WorldBorderGlow_EnsureDevice(ID3D11Device* const pDevice)
{
	WorldBorderGlowDevice_t& dev = s_GlowDevice;

	if (dev.m_pDevice.Get() == pDevice)
		return dev.m_bValid;

	dev = WorldBorderGlowDevice_t{};
	dev.m_pDevice = pDevice;

	const ComPtr<ID3DBlob> pVertexCode = WorldBorderGlow_Compile("VS", WBGLOW_VS_TARGET, 0);
	const ComPtr<ID3DBlob> pPixelCode = WorldBorderGlow_Compile("PS", WBGLOW_PS_TARGET, 0);

	if (!pVertexCode || !pPixelCode)
		return false;

	const D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};

	D3D11_BUFFER_DESC constantDesc = {};
	constantDesc.ByteWidth = sizeof(WorldBorderGlowConstants_t);
	constantDesc.Usage = D3D11_USAGE_DEFAULT;
	constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	// Added onto the color; the target's alpha is left alone.
	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;

	D3D11_DEPTH_STENCIL_DESC depthDesc = {};
	depthDesc.DepthEnable = FALSE;
	depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	depthDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;

	// The wall is seen from both sides.
	D3D11_RASTERIZER_DESC rasterDesc = {};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = TRUE;
	rasterDesc.MultisampleEnable = TRUE;

	if (FAILED(pDevice->CreateVertexShader(pVertexCode->GetBufferPointer(), pVertexCode->GetBufferSize(), nullptr, &dev.m_pVertexShader))
		|| FAILED(pDevice->CreateInputLayout(layout, ARRAYSIZE(layout), pVertexCode->GetBufferPointer(), pVertexCode->GetBufferSize(), &dev.m_pVertexLayout))
		|| FAILED(pDevice->CreatePixelShader(pPixelCode->GetBufferPointer(), pPixelCode->GetBufferSize(), nullptr, &dev.m_pPixelShader))
		|| FAILED(pDevice->CreateBuffer(&constantDesc, nullptr, &dev.m_pConstantBuffer))
		|| FAILED(pDevice->CreateBlendState(&blendDesc, &dev.m_pBlendState))
		|| FAILED(pDevice->CreateDepthStencilState(&depthDesc, &dev.m_pDepthStencilState))
		|| FAILED(pDevice->CreateRasterizerState(&rasterDesc, &dev.m_pRasterizerState)))
	{
		Warning(eDLL_T::MS, "World border glow: creating the shaders or the states failed\n");
		return false;
	}

	dev.m_bValid = true;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the shader view of the depth buffer bound for the depth test
// Output : false when a shader cannot read this depth buffer
//-----------------------------------------------------------------------------
static bool WorldBorderGlow_EnsureDepthView(ID3D11DepthStencilView* const pDepthStencilView)
{
	WorldBorderGlowDevice_t& dev = s_GlowDevice;

	ComPtr<ID3D11Resource> pResource;
	pDepthStencilView->GetResource(&pResource);
	ComPtr<ID3D11Texture2D> pTexture;

	if (!pResource || FAILED(pResource.As(&pTexture)))
	{
		WorldBorderGlow_SetState("the depth buffer is not a 2D texture", true);
		return false;
	}

	if (pTexture.Get() == dev.m_pDepthTexture)
		return dev.m_pDepthView != nullptr;

	dev.m_pDepthTexture = pTexture.Get();
	dev.m_pDepthView.Reset();

	D3D11_TEXTURE2D_DESC desc = {};
	pTexture->GetDesc(&desc);
	s_nGlowDepthFormat.store(desc.Format, std::memory_order_relaxed);
	s_nGlowSamples.store(desc.SampleDesc.Count, std::memory_order_relaxed);

	D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};

	switch (desc.Format)
	{
	case DXGI_FORMAT_R24G8_TYPELESS: viewDesc.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; break;
	case DXGI_FORMAT_R32_TYPELESS: viewDesc.Format = DXGI_FORMAT_R32_FLOAT; break;
	case DXGI_FORMAT_R32G8X24_TYPELESS: viewDesc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS; break;
	case DXGI_FORMAT_R16_TYPELESS: viewDesc.Format = DXGI_FORMAT_R16_UNORM; break;
	default: break;
	}

	if (viewDesc.Format == DXGI_FORMAT_UNKNOWN || !(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) || desc.ArraySize != 1)
	{
		WorldBorderGlow_SetState("the depth buffer cannot be read by a shader", true);
		return false;
	}

	dev.m_bDepthMsaa = desc.SampleDesc.Count > 1;

	if (dev.m_bDepthMsaa)
	{
		viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;

		if (dev.m_nMsaaSamples != desc.SampleDesc.Count && dev.m_nFailedMsaaSamples != desc.SampleDesc.Count)
		{
			dev.m_pPixelShaderMsaa.Reset();
			dev.m_nMsaaSamples = 0;
			const ComPtr<ID3DBlob> pCode = WorldBorderGlow_Compile("PS", WBGLOW_PS_TARGET, desc.SampleDesc.Count);

			if (pCode && SUCCEEDED(dev.m_pDevice->CreatePixelShader(pCode->GetBufferPointer(), pCode->GetBufferSize(), nullptr, &dev.m_pPixelShaderMsaa)))
				dev.m_nMsaaSamples = desc.SampleDesc.Count;
			else
				dev.m_nFailedMsaaSamples = desc.SampleDesc.Count;
		}

		if (dev.m_nMsaaSamples != desc.SampleDesc.Count)
		{
			WorldBorderGlow_SetState("no pixel shader for the multisampled depth buffer", true);
			return false;
		}
	}
	else
	{
		viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		viewDesc.Texture2D.MipLevels = 1;
	}

	if (FAILED(dev.m_pDevice->CreateShaderResourceView(pTexture.Get(), &viewDesc, &dev.m_pDepthView)))
	{
		dev.m_pDepthView.Reset();
		WorldBorderGlow_SetState("the device refused a shader view of the depth buffer", true);
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: copies the wall's vertices into the vertex buffer, which grows to
//          hold them
//-----------------------------------------------------------------------------
static bool WorldBorderGlow_UploadVerts(ID3D11DeviceContext* const pContext, const std::vector<uint8>& verts)
{
	WorldBorderGlowDevice_t& dev = s_GlowDevice;
	const UINT nBytes = static_cast<UINT>(verts.size());

	if (nBytes > dev.m_nVertexBufferBytes)
	{
		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = (std::max)(WBGLOW_MIN_VERTEX_BYTES, nBytes + nBytes / 2);
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		dev.m_pVertexBuffer.Reset();
		dev.m_nVertexBufferBytes = 0;

		if (FAILED(dev.m_pDevice->CreateBuffer(&desc, nullptr, &dev.m_pVertexBuffer)))
			return false;

		dev.m_nVertexBufferBytes = desc.ByteWidth;
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};

	if (FAILED(pContext->Map(dev.m_pVertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		return false;

	memcpy(mapped.pData, verts.data(), nBytes);
	pContext->Unmap(dev.m_pVertexBuffer.Get(), 0);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: GPU time of the pass, measured for the frames r1d_border_status asked for
//-----------------------------------------------------------------------------
static WorldBorderGlowTimingSlot_t* WorldBorderGlow_BeginTiming(ID3D11DeviceContext* const pContext)
{
	WorldBorderGlowDevice_t& dev = s_GlowDevice;

	// The result of the oldest slot is ready by now, if ever.
	WorldBorderGlowTimingSlot_t& slot = dev.m_Timing[dev.m_nTimingSlot];
	dev.m_nTimingSlot = (dev.m_nTimingSlot + 1) % WBGLOW_TIMING_SLOTS;

	if (slot.m_bIssued)
	{
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
		UINT64 nBegin = 0, nEnd = 0;

		if (pContext->GetData(slot.m_pDisjoint.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
			&& pContext->GetData(slot.m_pBegin.Get(), &nBegin, sizeof(nBegin), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
			&& pContext->GetData(slot.m_pEnd.Get(), &nEnd, sizeof(nEnd), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK
			&& !disjoint.Disjoint && disjoint.Frequency && nEnd >= nBegin)
		{
			s_nGlowTimedNanoseconds.fetch_add((nEnd - nBegin) * 1000000000ull / disjoint.Frequency, std::memory_order_relaxed);
			s_nGlowTimedFrames.fetch_add(1, std::memory_order_relaxed);
		}

		slot.m_bIssued = false;
	}

	if (s_nGlowTimingFramesLeft.load(std::memory_order_relaxed) <= 0)
		return nullptr;

	s_nGlowTimingFramesLeft.fetch_sub(1, std::memory_order_relaxed);

	if (!slot.m_pDisjoint)
	{
		const D3D11_QUERY_DESC disjointDesc = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
		const D3D11_QUERY_DESC stampDesc = { D3D11_QUERY_TIMESTAMP, 0 };

		if (FAILED(dev.m_pDevice->CreateQuery(&disjointDesc, &slot.m_pDisjoint))
			|| FAILED(dev.m_pDevice->CreateQuery(&stampDesc, &slot.m_pBegin))
			|| FAILED(dev.m_pDevice->CreateQuery(&stampDesc, &slot.m_pEnd)))
		{
			slot = WorldBorderGlowTimingSlot_t{};
			return nullptr;
		}
	}

	pContext->Begin(slot.m_pDisjoint.Get());
	pContext->End(slot.m_pBegin.Get());
	return &slot;
}

static void WorldBorderGlow_EndTiming(ID3D11DeviceContext* const pContext, WorldBorderGlowTimingSlot_t* const pSlot)
{
	if (!pSlot)
		return;

	pContext->End(pSlot->m_pEnd.Get());
	pContext->End(pSlot->m_pDisjoint.Get());
	pSlot->m_bIssued = true;
}

//-----------------------------------------------------------------------------
// Purpose: draws the glow of one view's wall onto the bound render target
//-----------------------------------------------------------------------------
static void WorldBorderGlow_Draw(const WorldBorderGlowPending_t& pending)
{
	ID3D11Device* const pDevice = ShaderDevice_GetDevice();
	ID3D11DeviceContext* const pContext = ShaderDevice_GetImmediateContext();

	if (!pDevice || !pContext)
		return;

	if (!WorldBorderGlow_EnsureDevice(pDevice))
	{
		WorldBorderGlow_SetState("the shaders or the states could not be created", false);
		return;
	}

	WorldBorderGlowDevice_t& dev = s_GlowDevice;

	ComPtr<ID3D11RenderTargetView> pTarget;
	ComPtr<ID3D11DepthStencilView> pDepthStencil;
	pContext->OMGetRenderTargets(1, &pTarget, &pDepthStencil);

	if (!pTarget || !pDepthStencil)
	{
		WorldBorderGlow_SetState("no render target with a depth buffer is bound where the wall is drawn", true);
		return;
	}

	if (!WorldBorderGlow_EnsureDepthView(pDepthStencil.Get()) || !WorldBorderGlow_UploadVerts(pContext, pending.m_Verts))
		return;

	{
		ComPtr<ID3D11Resource> pResource;
		pTarget->GetResource(&pResource);
		ComPtr<ID3D11Texture2D> pTexture;

		if (pResource && SUCCEEDED(pResource.As(&pTexture)))
		{
			D3D11_TEXTURE2D_DESC desc = {};
			pTexture->GetDesc(&desc);
			D3D11_RENDER_TARGET_VIEW_DESC viewDesc = {};
			pTarget->GetDesc(&viewDesc);
			s_nGlowTargetFormat.store(viewDesc.Format, std::memory_order_relaxed);
			s_nGlowWidth.store(desc.Width, std::memory_order_relaxed);
			s_nGlowHeight.store(desc.Height, std::memory_order_relaxed);
		}
	}

	WorldBorderGlowConstants_t constants;
	memcpy(constants.m_ViewProj, pending.m_Frame.m_ViewProj, sizeof(constants.m_ViewProj));
	constants.m_flDepthOffset = pending.m_Frame.m_flDepthOffset;
	constants.m_flDepthScale = pending.m_Frame.m_flDepthScale;
	constants.m_flWidth = pending.m_Frame.m_flWidth;
	constants.m_flBrightness = pending.m_Frame.m_flBrightness;
	pContext->UpdateSubresource(dev.m_pConstantBuffer.Get(), 0, nullptr, &constants, 0, 0);

	// Save the pipeline state the pass changes; the engine tracks what it
	// bound and does not bind it again.
	ComPtr<ID3D11BlendState> pOldBlend;
	float oldBlendFactor[4];
	UINT nOldSampleMask = 0;
	pContext->OMGetBlendState(&pOldBlend, oldBlendFactor, &nOldSampleMask);
	ComPtr<ID3D11DepthStencilState> pOldDepthState;
	UINT nOldStencilRef = 0;
	pContext->OMGetDepthStencilState(&pOldDepthState, &nOldStencilRef);
	ComPtr<ID3D11RasterizerState> pOldRaster;
	pContext->RSGetState(&pOldRaster);

	ComPtr<ID3D11InputLayout> pOldLayout;
	ComPtr<ID3D11Buffer> pOldVertexBuffer;
	UINT nOldStride = 0, nOldOffset = 0;
	D3D11_PRIMITIVE_TOPOLOGY oldTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	pContext->IAGetInputLayout(&pOldLayout);
	pContext->IAGetVertexBuffers(0, 1, &pOldVertexBuffer, &nOldStride, &nOldOffset);
	pContext->IAGetPrimitiveTopology(&oldTopology);

	ComPtr<ID3D11VertexShader> pOldVertexShader;
	ComPtr<ID3D11GeometryShader> pOldGeometryShader;
	ComPtr<ID3D11PixelShader> pOldPixelShader;
	ComPtr<ID3D11Buffer> pOldVertexConstants;
	ComPtr<ID3D11Buffer> pOldPixelConstants;
	ComPtr<ID3D11ShaderResourceView> pOldPixelView;
	pContext->VSGetShader(&pOldVertexShader, nullptr, nullptr);
	pContext->GSGetShader(&pOldGeometryShader, nullptr, nullptr);
	pContext->PSGetShader(&pOldPixelShader, nullptr, nullptr);
	pContext->VSGetConstantBuffers(0, 1, &pOldVertexConstants);
	pContext->PSGetConstantBuffers(0, 1, &pOldPixelConstants);
	pContext->PSGetShaderResources(0, 1, &pOldPixelView);

	WorldBorderGlowTimingSlot_t* const pTiming = WorldBorderGlow_BeginTiming(pContext);

	// The depth buffer is read by the shader, so it is not bound for the test.
	ID3D11RenderTargetView* const pTargetOnly = pTarget.Get();
	pContext->OMSetRenderTargets(1, &pTargetOnly, nullptr);
	pContext->OMSetBlendState(dev.m_pBlendState.Get(), nullptr, 0xFFFFFFFF);
	pContext->OMSetDepthStencilState(dev.m_pDepthStencilState.Get(), 0);
	pContext->RSSetState(dev.m_pRasterizerState.Get());

	const UINT nStride = WORLDBORDER_GLOW_VERTEX_STRIDE;
	const UINT nOffset = 0;
	ID3D11Buffer* const pVertexBuffer = dev.m_pVertexBuffer.Get();
	pContext->IASetInputLayout(dev.m_pVertexLayout.Get());
	pContext->IASetVertexBuffers(0, 1, &pVertexBuffer, &nStride, &nOffset);
	pContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

	ID3D11Buffer* const pConstants = dev.m_pConstantBuffer.Get();
	ID3D11ShaderResourceView* const pDepthView = dev.m_pDepthView.Get();
	pContext->VSSetShader(dev.m_pVertexShader.Get(), nullptr, 0);
	pContext->GSSetShader(nullptr, nullptr, 0);
	pContext->PSSetShader((dev.m_bDepthMsaa ? dev.m_pPixelShaderMsaa : dev.m_pPixelShader).Get(), nullptr, 0);
	pContext->VSSetConstantBuffers(0, 1, &pConstants);
	pContext->PSSetConstantBuffers(0, 1, &pConstants);
	pContext->PSSetShaderResources(0, 1, &pDepthView);

	pContext->Draw(static_cast<UINT>(pending.m_Verts.size() / WORLDBORDER_GLOW_VERTEX_STRIDE), 0);

	// Restore. The depth view leaves the pixel shader before the depth buffer
	// is bound for the test again.
	ID3D11ShaderResourceView* const pOldView = pOldPixelView.Get();
	pContext->PSSetShaderResources(0, 1, &pOldView);
	ID3D11Buffer* const pOldVsCb = pOldVertexConstants.Get();
	ID3D11Buffer* const pOldPsCb = pOldPixelConstants.Get();
	pContext->VSSetConstantBuffers(0, 1, &pOldVsCb);
	pContext->PSSetConstantBuffers(0, 1, &pOldPsCb);
	pContext->VSSetShader(pOldVertexShader.Get(), nullptr, 0);
	pContext->GSSetShader(pOldGeometryShader.Get(), nullptr, 0);
	pContext->PSSetShader(pOldPixelShader.Get(), nullptr, 0);

	ID3D11Buffer* const pOldVb = pOldVertexBuffer.Get();
	pContext->IASetInputLayout(pOldLayout.Get());
	pContext->IASetVertexBuffers(0, 1, &pOldVb, &nOldStride, &nOldOffset);
	pContext->IASetPrimitiveTopology(oldTopology);

	pContext->RSSetState(pOldRaster.Get());
	pContext->OMSetDepthStencilState(pOldDepthState.Get(), nOldStencilRef);
	pContext->OMSetBlendState(pOldBlend.Get(), oldBlendFactor, nOldSampleMask);
	pContext->OMSetRenderTargets(1, &pTargetOnly, pDepthStencil.Get());

	WorldBorderGlow_EndTiming(pContext, pTiming);

	s_nGlowDraws.fetch_add(1, std::memory_order_relaxed);
	WorldBorderGlow_SetState("drawing", false);
}

void WorldBorderGlow_Queue(const WorldBorderGlowFrame_t& frame, const void* const pVerts, const uint32 nVerts)
{
	if (!pVerts || !nVerts || !g_pMaterialSystem)
		return;

	IMatRenderContext* const pRenderContext = g_pMaterialSystem->GetRenderContext();

	if (!pRenderContext)
		return;

	uint32 nSeq;
	AcquireSRWLockExclusive(&s_GlowQueueLock);
	{
		std::unique_ptr<WorldBorderGlowPending_t> pPending;

		if (s_GlowPending.size() >= WBGLOW_MAX_PENDING)
		{
			pPending = std::move(s_GlowPending.front());
			s_GlowPending.pop_front();
			s_nGlowDropped.fetch_add(1, std::memory_order_relaxed);
		}
		else if (!s_GlowFree.empty())
		{
			pPending = std::move(s_GlowFree.back());
			s_GlowFree.pop_back();
		}
		else
		{
			pPending = std::make_unique<WorldBorderGlowPending_t>();
		}

		nSeq = ++s_nGlowSeq;
		pPending->m_nSeq = nSeq;
		pPending->m_Frame = frame;
		const uint8* const pBytes = static_cast<const uint8*>(pVerts);
		pPending->m_Verts.assign(pBytes, pBytes + static_cast<size_t>(nVerts) * WORLDBORDER_GLOW_VERTEX_STRIDE);
		s_GlowPending.push_back(std::move(pPending));
	}
	ReleaseSRWLockExclusive(&s_GlowQueueLock);

	pRenderContext->BeginPIXEvent(WBGLOW_MARKER_BASE | (nSeq & ~WBGLOW_MARKER_MASK), WBGLOW_MARKER_NAME);
	pRenderContext->Release();
}

bool WorldBorderGlow_ExecuteMarker(const unsigned long nColor, const char* const pszName)
{
	if ((nColor & WBGLOW_MARKER_MASK) != WBGLOW_MARKER_BASE || !pszName || strcmp(pszName, WBGLOW_MARKER_NAME) != 0)
		return false;

	// The frame of this marker; the ones queued before it whose markers were
	// never executed are dropped.
	std::unique_ptr<WorldBorderGlowPending_t> pPending;
	AcquireSRWLockExclusive(&s_GlowQueueLock);

	while (!s_GlowPending.empty() && !pPending)
	{
		std::unique_ptr<WorldBorderGlowPending_t> pFront = std::move(s_GlowPending.front());
		s_GlowPending.pop_front();

		if ((pFront->m_nSeq & ~WBGLOW_MARKER_MASK) == (nColor & ~WBGLOW_MARKER_MASK))
		{
			pPending = std::move(pFront);
		}
		else
		{
			s_GlowFree.push_back(std::move(pFront));
			s_nGlowDropped.fetch_add(1, std::memory_order_relaxed);
		}
	}

	ReleaseSRWLockExclusive(&s_GlowQueueLock);

	if (!pPending)
		return true;

	WorldBorderGlow_Draw(*pPending);

	AcquireSRWLockExclusive(&s_GlowQueueLock);
	s_GlowFree.push_back(std::move(pPending));
	ReleaseSRWLockExclusive(&s_GlowQueueLock);
	return true;
}

void WorldBorderGlow_PrintStatus()
{
	const uint32 nFrames = s_nGlowTimedFrames.exchange(0, std::memory_order_relaxed);
	const uint64 nNanoseconds = s_nGlowTimedNanoseconds.exchange(0, std::memory_order_relaxed);

	Msg(eDLL_T::CLIENT,
		"WorldBorder glow: %s; draws=%llu dropped=%llu target=%ux%u format %u, depth format %u, samples %u; GPU %.4f ms a draw over %u draws\n",
		s_pszGlowState.load(std::memory_order_relaxed),
		static_cast<unsigned long long>(s_nGlowDraws.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(s_nGlowDropped.load(std::memory_order_relaxed)),
		s_nGlowWidth.load(std::memory_order_relaxed), s_nGlowHeight.load(std::memory_order_relaxed),
		s_nGlowTargetFormat.load(std::memory_order_relaxed), s_nGlowDepthFormat.load(std::memory_order_relaxed),
		s_nGlowSamples.load(std::memory_order_relaxed),
		nFrames ? static_cast<double>(nNanoseconds) / 1000000.0 / static_cast<double>(nFrames) : 0.0, nFrames);

	s_nGlowTimingFramesLeft.store(WBGLOW_TIMING_FRAMES, std::memory_order_relaxed);
}

// Owned COM objects must be released before native device shutdown unloads D3D11.
ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", WorldBorderGlowLifecycle, [](CModule&)
{
	ShaderDevice_AddShutdownCallback([]
	{
		s_GlowDevice = WorldBorderGlowDevice_t{};
	});
});
