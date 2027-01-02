//=============================================================================//
//
// Purpose: One-time GPU-baked whole-map static sun shadow map (PS t29 + b5)
//          for converted R2/R5 maps. Renders BSP world shadow meshes
//          (LUMP 0x7C/0x7E/0x7F) plus all shadow-casting wide static props
//          into a single 4096x4096 R32_FLOAT orthographic depth map from the
//          map's sun direction once per level load (~20-35 ms on GPU, 0 ms
//          per frame thereafter).
//
//          Both r2look_shadersource_lmg.h and r2look_shadersource_vlg.h sample
//          t29 outside TFO's 3 dynamic CSM cascades so giant canyon cliffs,
//          towers, arches, bridges, and buildings cast continuous sun shadows
//          all the way to the horizon.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cmd.h"
#include "engine/modelloader.h"
#include "engine/wide_staticprops.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/r5provider.h"
#include "materialsystem/r2look_shadercompiler.h"
#include "materialsystem/r2look_static_shadow.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr UINT STATIC_SHADOW_SRV_SLOT = 29u;
constexpr UINT STATIC_SHADOW_CB_SLOT = 5u;
constexpr UINT STATIC_SHADOW_MAX_INSTANCES = 16384u;

// Verified materialsystem_dx11.dll RVAs (TFO 2017 build):
// - 0x29BFAC: cb2 CPU shadow (cb2[13].xyz at +208 = unit sunDir toward sun)
// - 0x1D2700 / 0x1D270C: paged VB pool base pointer and shift/mask config (DrawInstancesUsingMeshes 0x66112/0x6613E)
// - 0x1D2728 / 0x1D2734: paged IB pool base pointer and shift/mask config (DrawInstancesUsingMeshes 0x66199/0x661AF)
constexpr QWORD MATSYS_CB2_SHADOW_RVA = 0x29BFAC;
constexpr QWORD MATSYS_VB_PAGES_RVA = 0x1D2700;
constexpr QWORD MATSYS_VB_CONFIG_RVA = 0x1D270C;
constexpr QWORD MATSYS_IB_PAGES_RVA = 0x1D2728;
constexpr QWORD MATSYS_IB_CONFIG_RVA = 0x1D2734;

// rBSP lump indices for world shadow meshes (verified on Kings Canyon & Titanfall 1/2 BSPs).
constexpr uint32 RBSP_MAGIC = 0x50534272u; // 'rBSP'
constexpr uint32 LUMP_SHADOW_VERTS_OPAQUE = 0x7Cu;
constexpr uint32 LUMP_SHADOW_INDICES = 0x7Eu;
constexpr uint32 LUMP_SHADOW_MESHES = 0x7Fu;

static ConVar r2port_static_sun_shadow("r2port_static_sun_shadow", "1",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Whole-map GPU-baked static sun shadow map: 0 = off, 1 = auto (Apex/R5 maps only), 2 = force on all converted maps.",
	true, 0.0f, true, 2.0f);
static ConVar r2port_static_sun_shadow_res("r2port_static_sun_shadow_res", "4096",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Resolution of the whole-map static sun shadow map (1024..8192, default 4096).",
	true, 1024.0f, true, 8192.0f);
static ConVar r2port_static_sun_shadow_normal_bias("r2port_static_sun_shadow_normal_bias", "22.0",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Normal-offset receiver bias (world units) for the whole-map static sun shadow map.",
	true, 0.0f, true, 200.0f);
static ConVar r2port_static_sun_shadow_z_bias("r2port_static_sun_shadow_z_bias", "0.00045",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Depth receiver bias (light-space [0..1]) for the whole-map static sun shadow map.",
	true, 0.0f, true, 0.02f);
static ConVar r2port_static_sun_shadow_min_radius("r2port_static_sun_shadow_min_radius", "32.0",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Minimum bounding radius (world units) for wide static props baked into the whole-map static sun shadow map.",
	true, 4.0f, true, 1024.0f);

struct alignas(16) StaticShadowCB_t
{
	float row0[4];   // dot(wp, xyz) + w -> u in [0, 1]
	float row1[4];   // dot(wp, xyz) + w -> v in [0, 1]
	float row2[4];   // dot(wp, xyz) + w -> z in [0, 1] (0 = sun, 1 = far)
	float params[4]; // x = invRes, y = normalBias, z = zBias, w = enabled (0/1)
};
static_assert(sizeof(StaticShadowCB_t) == 64);

struct ShadowMeshDisk_t
{
	uint32 firstVert;
	uint32 numTris;
	uint16 flags;
	uint16 matIdx;
};
static_assert(sizeof(ShadowMeshDisk_t) == 12);

// Binary-compatible 32-byte mesh descriptor filled by IStudioRender::GetMeshes (vfunc +248).
struct StaticBakeMeshEntry_t
{
	void* pMaterial;
	void* pCubemapMaterial;
	void* pVertexBuffer;
	void* pIndexBuffer;
};
static_assert(sizeof(StaticBakeMeshEntry_t) == 32);

constexpr const char s_szStaticShadowBakeHlsl[] = R"HLSL(
cbuffer BakeCB : register(b0)
{
	float4 c_row0;
	float4 c_row1;
	float4 c_row2;
	float4 c_params;
};

StructuredBuffer<float4> g_InstMats : register(t0);

float4 ProjectWorld(float3 wp)
{
	float u = dot(wp, c_row0.xyz) + c_row0.w;
	float v = dot(wp, c_row1.xyz) + c_row1.w;
	float z = dot(wp, c_row2.xyz) + c_row2.w;
	return float4(u * 2.0 - 1.0, 1.0 - v * 2.0, z, 1.0);
}

float4 VSMainWorld(float3 pos : POSITION) : SV_Position
{
	return ProjectWorld(pos);
}

float4 VSMainInstanced(float3 pos : POSITION, uint instId : SV_InstanceID) : SV_Position
{
	uint baseIdx = instId * 3u;
	float4 r0 = g_InstMats[baseIdx + 0u];
	float4 r1 = g_InstMats[baseIdx + 1u];
	float4 r2 = g_InstMats[baseIdx + 2u];
	float4 p4 = float4(pos, 1.0);
	float3 wp = float3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
	return ProjectWorld(wp);
}
)HLSL";

struct StaticShadowState_t
{
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11VertexShader> vsWorld;
	ComPtr<ID3D11VertexShader> vsInstanced;
	ComPtr<ID3D11InputLayout> inputLayout;
	ComPtr<ID3D11RasterizerState> raster;
	ComPtr<ID3D11DepthStencilState> depthState;
	ComPtr<ID3D11Buffer> bakeCb;
	ComPtr<ID3D11Buffer> psCb;
	ComPtr<ID3D11Buffer> instBuf;
	ComPtr<ID3D11ShaderResourceView> instSrv;

	ComPtr<ID3D11Texture2D> depthTex;
	ComPtr<ID3D11DepthStencilView> depthDsv;
	ComPtr<ID3D11ShaderResourceView> depthSrv;

	StaticShadowCB_t activeCb{};
	std::string svBakedMap;
	float bakedSunDir[3]{};
	float worldMins[3]{};
	float worldMaxs[3]{};
	float orthoSpan[3]{};
	UINT nRes = 0;
	uint32 nWorldTris = 0;
	uint32 nPropModels = 0;
	uint32 nPropInstances = 0;
	double flBakeMs = 0.0;
	bool bPipelineTried = false;
	bool bPipelineOk = false;
	bool bBaked = false;
	bool bBound = false;
	bool bFailed = false;
};

StaticShadowState_t s_Shadow;
std::atomic<bool> s_bRebakeRequested{ false };
std::atomic<bool> s_bLevelResetPending{ false };

// Resolved pointers into materialsystem_dx11.dll VB/IB pools.
uint8*** s_pppVbPages = nullptr;
const uint32* s_pVbConfig = nullptr;
uint8*** s_pppIbPages = nullptr;
const uint32* s_pIbConfig = nullptr;

template <typename Ret, typename... Args>
inline Ret CallVFuncLocal(void* pObj, const size_t nByteOffset, Args... args)
{
	auto** pVtbl = *reinterpret_cast<void***>(pObj);
	auto fn = reinterpret_cast<Ret(__fastcall*)(void*, Args...)>(pVtbl[nByteOffset / sizeof(void*)]);
	return fn(pObj, args...);
}

static ID3D11Buffer* ResolvePagedPoolBuffer(uint8*** pppPages, const uint32* pConfig, const uint16 nRawHandle)
{
	if (!pppPages || !*pppPages || !pConfig || nRawHandle < 2u)
		return nullptr;
	const uint32 nCfg = *pConfig;
	const uint32 nIdx = static_cast<uint32>(static_cast<uint16>(nRawHandle - 2u));
	const uint32 nShift = nCfg >> 27;
	const uint32 nMask = nCfg & 0x07FFFFFFu;
	uint8** const ppPages = *pppPages;
	uint8* const pPage = ppPages[nIdx >> nShift];
	if (!pPage)
		return nullptr;
	return *reinterpret_cast<ID3D11Buffer**>(pPage + 16ull * (nIdx & nMask));
}

static void UnbindStaticShadow(ID3D11DeviceContext* const pCtx)
{
	if (!pCtx)
	{
		s_Shadow.bBound = false;
		return;
	}
	if (s_Shadow.bBound)
	{
		ID3D11ShaderResourceView* pNullSrv = nullptr;
		pCtx->PSSetShaderResources(STATIC_SHADOW_SRV_SLOT, 1, &pNullSrv);
		if (s_Shadow.psCb)
		{
			StaticShadowCB_t offCb{};
			pCtx->UpdateSubresource(s_Shadow.psCb.Get(), 0, nullptr, &offCb, 0, 0);
			ID3D11Buffer* pCb = s_Shadow.psCb.Get();
			pCtx->PSSetConstantBuffers(STATIC_SHADOW_CB_SLOT, 1, &pCb);
		}
		else
		{
			ID3D11Buffer* pNullCb = nullptr;
			pCtx->PSSetConstantBuffers(STATIC_SHADOW_CB_SLOT, 1, &pNullCb);
		}
		s_Shadow.bBound = false;
	}
}

static void ReleaseBakedTarget()
{
	s_Shadow.depthSrv.Reset();
	s_Shadow.depthDsv.Reset();
	s_Shadow.depthTex.Reset();
	s_Shadow.svBakedMap.clear();
	s_Shadow.bBaked = false;
	s_Shadow.nRes = 0;
	s_Shadow.nWorldTris = 0;
	s_Shadow.nPropModels = 0;
	s_Shadow.nPropInstances = 0;
	s_Shadow.flBakeMs = 0.0;
}

static bool EnsurePipeline(ID3D11Device* const pDevice)
{
	if (s_Shadow.device.Get() != pDevice)
	{
		s_Shadow = StaticShadowState_t{};
		s_Shadow.device = pDevice;
	}
	if (s_Shadow.bPipelineTried)
		return s_Shadow.bPipelineOk;

	s_Shadow.bPipelineTried = true;

	R2LookCompileRequest req{};
	req.svSourceName = "r2look_static_shadow.hlsl";
	req.svSource = s_szStaticShadowBakeHlsl;
	req.pszEntry = "VSMainWorld";
	req.pszProfile = "vs_5_0";
	const R2LookCompileResult vsWorldBlob = R2Look_CompileHlsl(req);
	if (!vsWorldBlob.bOk)
	{
		Warning(eDLL_T::MS, "r2port_static_sun_shadow: VSMainWorld compile failed: %s\n", vsWorldBlob.svMessages.c_str());
		return false;
	}

	req.pszEntry = "VSMainInstanced";
	const R2LookCompileResult vsInstBlob = R2Look_CompileHlsl(req);
	if (!vsInstBlob.bOk)
	{
		Warning(eDLL_T::MS, "r2port_static_sun_shadow: VSMainInstanced compile failed: %s\n", vsInstBlob.svMessages.c_str());
		return false;
	}

	const D3D11_INPUT_ELEMENT_DESC elem = { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
	if (FAILED(pDevice->CreateVertexShader(vsWorldBlob.dxbc.data(), vsWorldBlob.dxbc.size(), nullptr, &s_Shadow.vsWorld))
		|| FAILED(pDevice->CreateVertexShader(vsInstBlob.dxbc.data(), vsInstBlob.dxbc.size(), nullptr, &s_Shadow.vsInstanced))
		|| FAILED(pDevice->CreateInputLayout(&elem, 1, vsWorldBlob.dxbc.data(), vsWorldBlob.dxbc.size(), &s_Shadow.inputLayout)))
	{
		Warning(eDLL_T::MS, "r2port_static_sun_shadow: failed to create VS/InputLayout\n");
		return false;
	}

	D3D11_RASTERIZER_DESC rsDesc{};
	rsDesc.FillMode = D3D11_FILL_SOLID;
	rsDesc.CullMode = D3D11_CULL_NONE;
	rsDesc.DepthBias = 16;
	rsDesc.SlopeScaledDepthBias = 2.0f;
	rsDesc.DepthClipEnable = TRUE;

	D3D11_DEPTH_STENCIL_DESC dssDesc{};
	dssDesc.DepthEnable = TRUE;
	dssDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	dssDesc.DepthFunc = D3D11_COMPARISON_LESS;

	D3D11_BUFFER_DESC cbDesc{};
	cbDesc.ByteWidth = sizeof(StaticShadowCB_t);
	cbDesc.Usage = D3D11_USAGE_DEFAULT;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;

	D3D11_BUFFER_DESC instDesc{};
	instDesc.ByteWidth = STATIC_SHADOW_MAX_INSTANCES * 3u * sizeof(float) * 4u; // 3 float4s per instance
	instDesc.Usage = D3D11_USAGE_DYNAMIC;
	instDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	instDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	instDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	instDesc.StructureByteStride = sizeof(float) * 4u;

	D3D11_SHADER_RESOURCE_VIEW_DESC instSrvDesc{};
	instSrvDesc.Format = DXGI_FORMAT_UNKNOWN;
	instSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	instSrvDesc.Buffer.FirstElement = 0;
	instSrvDesc.Buffer.NumElements = STATIC_SHADOW_MAX_INSTANCES * 3u;

	if (FAILED(pDevice->CreateRasterizerState(&rsDesc, &s_Shadow.raster))
		|| FAILED(pDevice->CreateDepthStencilState(&dssDesc, &s_Shadow.depthState))
		|| FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Shadow.bakeCb))
		|| FAILED(pDevice->CreateBuffer(&cbDesc, nullptr, &s_Shadow.psCb))
		|| FAILED(pDevice->CreateBuffer(&instDesc, nullptr, &s_Shadow.instBuf))
		|| FAILED(pDevice->CreateShaderResourceView(s_Shadow.instBuf.Get(), &instSrvDesc, &s_Shadow.instSrv)))
	{
		Warning(eDLL_T::MS, "r2port_static_sun_shadow: failed to create state/buffers\n");
		return false;
	}

	s_Shadow.bPipelineOk = true;
	return true;
}

static bool ReadBspShadowMeshes(
	const std::string& svMapName,
	std::vector<float>& outVerts,
	std::vector<uint16>& outIndices,
	std::vector<ShadowMeshDisk_t>& outMeshes,
	float outMins[3],
	float outMaxs[3])
{
	if (!g_pFullFileSystem || svMapName.empty())
		return false;

	std::string svPath = svMapName;
	for (char& c : svPath)
		if (c == '\\') c = '/';
	if (svPath.find('/') == std::string::npos)
		svPath = "maps/" + svPath;
	if (svPath.size() < 4 || _stricmp(svPath.c_str() + svPath.size() - 4, ".bsp") != 0)
		svPath += ".bsp";

	IFileHandle* const pFile = g_pFullFileSystem->OpenEx(svPath.c_str(), "rb", 0, "GAME", nullptr);
	if (!pFile)
		return false;

	struct LumpDir_t { uint32 off, len, ver, fourcc; };
	uint32 hdr4[4]{};
	LumpDir_t lumps[128]{};
	const bool bHdrOk = (pFile->Read(hdr4, sizeof(hdr4), sizeof(hdr4)) == sizeof(hdr4))
		&& (hdr4[0] == RBSP_MAGIC)
		&& (pFile->Read(lumps, sizeof(lumps), sizeof(lumps)) == sizeof(lumps));
	if (!bHdrOk)
	{
		g_pFullFileSystem->Close(pFile);
		return false;
	}

	const LumpDir_t& lVerts = lumps[LUMP_SHADOW_VERTS_OPAQUE];
	const LumpDir_t& lIdx = lumps[LUMP_SHADOW_INDICES];
	const LumpDir_t& lMeshes = lumps[LUMP_SHADOW_MESHES];
	if (lVerts.len < 36 || (lVerts.len % 12) != 0 || lIdx.len < 6 || (lIdx.len % 2) != 0 || lMeshes.len < 12 || (lMeshes.len % 12) != 0)
	{
		g_pFullFileSystem->Close(pFile);
		return false;
	}

	outVerts.resize(lVerts.len / 4);
	outIndices.resize(lIdx.len / 2);
	outMeshes.resize(lMeshes.len / sizeof(ShadowMeshDisk_t));

	pFile->Seek(lVerts.off, FILESYSTEM_SEEK_HEAD);
	const bool bOkV = pFile->Read(outVerts.data(), lVerts.len, lVerts.len) == static_cast<int64>(lVerts.len);
	pFile->Seek(lIdx.off, FILESYSTEM_SEEK_HEAD);
	const bool bOkI = pFile->Read(outIndices.data(), lIdx.len, lIdx.len) == static_cast<int64>(lIdx.len);
	pFile->Seek(lMeshes.off, FILESYSTEM_SEEK_HEAD);
	const bool bOkM = pFile->Read(outMeshes.data(), lMeshes.len, lMeshes.len) == static_cast<int64>(lMeshes.len);
	g_pFullFileSystem->Close(pFile);

	if (!bOkV || !bOkI || !bOkM)
		return false;

	// Exclude distant underground/overhead 3D skybox geometry from the playable
	// shadow frustum bounds (e.g. Kings Canyon puts a 3D skybox at Z = -33932).
	const size_t nVerts = outVerts.size() / 3;
	std::vector<float> zSamples;
	zSamples.reserve(nVerts / 16 + 1);
	for (size_t i = 0; i < nVerts; i += 16)
	{
		const float z = outVerts[i * 3 + 2];
		if (std::isfinite(z))
			zSamples.push_back(z);
	}
	float zMinCut = -FLT_MAX, zMaxCut = FLT_MAX;
	if (zSamples.size() >= 64)
	{
		const size_t idx05 = zSamples.size() / 20;
		const size_t idx95 = (zSamples.size() * 19) / 20;
		std::nth_element(zSamples.begin(), zSamples.begin() + idx05, zSamples.end());
		const float zP05 = zSamples[idx05];
		std::nth_element(zSamples.begin() + idx05, zSamples.begin() + idx95, zSamples.end());
		const float zP95 = zSamples[idx95];
		zMinCut = zP05 - 8192.0f;
		zMaxCut = zP95 + 12288.0f;
	}

	outMins[0] = outMins[1] = outMins[2] = FLT_MAX;
	outMaxs[0] = outMaxs[1] = outMaxs[2] = -FLT_MAX;
	for (size_t i = 0; i < nVerts; ++i)
	{
		const float x = outVerts[i * 3 + 0];
		const float y = outVerts[i * 3 + 1];
		const float z = outVerts[i * 3 + 2];
		if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
			continue;
		if (z < zMinCut || z > zMaxCut)
			continue;
		outMins[0] = (std::min)(outMins[0], x);
		outMins[1] = (std::min)(outMins[1], y);
		outMins[2] = (std::min)(outMins[2], z);
		outMaxs[0] = (std::max)(outMaxs[0], x);
		outMaxs[1] = (std::max)(outMaxs[1], y);
		outMaxs[2] = (std::max)(outMaxs[2], z);
	}
	return outMins[0] < outMaxs[0];
}

struct PropBakeContext_t
{
	ID3D11DeviceContext* pCtx;
	std::vector<StaticBakeMeshEntry_t> meshes;
	uint32 nModelsDrawn = 0;
	uint32 nInstancesDrawn = 0;
};

static void DrawPropBatchForStaticShadow(void* pUser, void* pStudioRender, const WideStaticShadowModelBatch_t& batch)
{
	auto* const pState = static_cast<PropBakeContext_t*>(pUser);
	if (!pState || !pStudioRender || batch.nInstanceCount == 0 || !batch.pMatrices)
		return;

	if (pState->meshes.size() < 4096)
		pState->meshes.resize(4096);

	// Flags 1 = shadow/depth material pass mask (matches engine!0x1BFD50).
	const uint32 nMeshes = CallVFuncLocal<uint32>(
		pStudioRender, 248,
		batch.pStudioHdr, batch.pHwData,
		static_cast<uint32>(batch.nSkin), batch.nLod,
		1u, pState->meshes.data(), static_cast<int>(pState->meshes.size()));
	if (nMeshes == 0)
		return;

	ID3D11DeviceContext* const pCtx = pState->pCtx;
	bool bAnyMeshDrawn = false;

	// Upload instance matrices in chunks up to STATIC_SHADOW_MAX_INSTANCES.
	uint32 nOffset = 0;
	while (nOffset < batch.nInstanceCount)
	{
		const uint32 nChunk = (std::min)(batch.nInstanceCount - nOffset, STATIC_SHADOW_MAX_INSTANCES);
		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(pCtx->Map(s_Shadow.instBuf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			break;
		memcpy(mapped.pData, batch.pMatrices + static_cast<size_t>(nOffset) * 12, static_cast<size_t>(nChunk) * 12 * sizeof(float));
		pCtx->Unmap(s_Shadow.instBuf.Get(), 0);

		for (uint32 m = 0; m < nMeshes; ++m)
		{
			const uint8* const pVbDesc = static_cast<const uint8*>(pState->meshes[m].pVertexBuffer);
			const uint8* const pIbDesc = static_cast<const uint8*>(pState->meshes[m].pIndexBuffer);
			if (!pVbDesc || !pIbDesc)
				continue;

			// Verify POSITION float3/float4 at byte offset 0 (srcFmt bit 0, verified in materialsystem_dx11!0x70C80).
			const uint64 nVertFmt = *reinterpret_cast<const uint64*>(pVbDesc);
			if ((nVertFmt & 1ull) == 0)
				continue;

			const UINT nStride = *reinterpret_cast<const uint16*>(pVbDesc + 12);
			const uint16 nVbHandle = *reinterpret_cast<const uint16*>(pVbDesc + 14);
			const UINT nIndexCount = *reinterpret_cast<const uint32*>(pIbDesc);
			const uint16 nIbHandle = *reinterpret_cast<const uint16*>(pIbDesc + 4);
			if (nStride < 12 || nIndexCount < 3)
				continue;

			ID3D11Buffer* const pVb = ResolvePagedPoolBuffer(s_pppVbPages, s_pVbConfig, nVbHandle);
			ID3D11Buffer* const pIb = ResolvePagedPoolBuffer(s_pppIbPages, s_pIbConfig, nIbHandle);
			if (!pVb || !pIb)
				continue;

			const UINT nVbOffset = 0;
			pCtx->IASetVertexBuffers(0, 1, &pVb, &nStride, &nVbOffset);
			pCtx->IASetIndexBuffer(pIb, DXGI_FORMAT_R16_UINT, 0);
			pCtx->DrawIndexedInstanced(nIndexCount, nChunk, 0, 0, 0);
			bAnyMeshDrawn = true;
		}

		nOffset += nChunk;
	}

	if (bAnyMeshDrawn)
	{
		++pState->nModelsDrawn;
		pState->nInstancesDrawn += batch.nInstanceCount;
	}
}

struct BakeSavedState_t
{
	ID3D11RenderTargetView* rtvs[4]{};
	ComPtr<ID3D11DepthStencilView> dsv;
	ComPtr<ID3D11RasterizerState> rs;
	D3D11_VIEWPORT vp{};
	UINT numVp = 1;
	ComPtr<ID3D11DepthStencilState> dss;
	UINT stencilRef = 0;
	ComPtr<ID3D11BlendState> bs;
	float blendFactor[4]{};
	UINT sampleMask = 0xFFFFFFFFu;
	ComPtr<ID3D11InputLayout> il;
	D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	ComPtr<ID3D11Buffer> vb0;
	UINT vbStride = 0;
	UINT vbOffset = 0;
	ComPtr<ID3D11Buffer> ib;
	DXGI_FORMAT ibFmt = DXGI_FORMAT_UNKNOWN;
	UINT ibOffset = 0;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11GeometryShader> gs;
	ComPtr<ID3D11HullShader> hs;
	ComPtr<ID3D11DomainShader> ds;
	ComPtr<ID3D11Buffer> vsCb0;
	ComPtr<ID3D11ShaderResourceView> vsSrv0;
};

static void SaveBakeState(ID3D11DeviceContext* pCtx, BakeSavedState_t& s)
{
	pCtx->OMGetRenderTargets(4, s.rtvs, &s.dsv);
	pCtx->RSGetState(&s.rs);
	s.numVp = 1;
	pCtx->RSGetViewports(&s.numVp, &s.vp);
	pCtx->OMGetDepthStencilState(&s.dss, &s.stencilRef);
	pCtx->OMGetBlendState(&s.bs, s.blendFactor, &s.sampleMask);
	pCtx->IAGetInputLayout(&s.il);
	pCtx->IAGetPrimitiveTopology(&s.topo);
	pCtx->IAGetVertexBuffers(0, 1, &s.vb0, &s.vbStride, &s.vbOffset);
	pCtx->IAGetIndexBuffer(&s.ib, &s.ibFmt, &s.ibOffset);
	pCtx->VSGetShader(&s.vs, nullptr, nullptr);
	pCtx->PSGetShader(&s.ps, nullptr, nullptr);
	pCtx->GSGetShader(&s.gs, nullptr, nullptr);
	pCtx->HSGetShader(&s.hs, nullptr, nullptr);
	pCtx->DSGetShader(&s.ds, nullptr, nullptr);
	pCtx->VSGetConstantBuffers(0, 1, &s.vsCb0);
	pCtx->VSGetShaderResources(0, 1, &s.vsSrv0);
}

static void RestoreBakeState(ID3D11DeviceContext* pCtx, BakeSavedState_t& s)
{
	ID3D11ShaderResourceView* pNullSrv = nullptr;
	pCtx->VSSetShaderResources(0, 1, &pNullSrv);

	pCtx->OMSetRenderTargets(4, s.rtvs, s.dsv.Get());
	for (ID3D11RenderTargetView* pRtv : s.rtvs)
	{
		if (pRtv)
			pRtv->Release();
	}
	pCtx->RSSetState(s.rs.Get());
	if (s.numVp > 0)
		pCtx->RSSetViewports(1, &s.vp);
	pCtx->OMSetDepthStencilState(s.dss.Get(), s.stencilRef);
	pCtx->OMSetBlendState(s.bs.Get(), s.blendFactor, s.sampleMask);
	pCtx->IASetInputLayout(s.il.Get());
	pCtx->IASetPrimitiveTopology(s.topo);
	ID3D11Buffer* pVb0 = s.vb0.Get();
	pCtx->IASetVertexBuffers(0, 1, &pVb0, &s.vbStride, &s.vbOffset);
	pCtx->IASetIndexBuffer(s.ib.Get(), s.ibFmt, s.ibOffset);
	pCtx->VSSetShader(s.vs.Get(), nullptr, 0);
	pCtx->PSSetShader(s.ps.Get(), nullptr, 0);
	pCtx->GSSetShader(s.gs.Get(), nullptr, 0);
	pCtx->HSSetShader(s.hs.Get(), nullptr, 0);
	pCtx->DSSetShader(s.ds.Get(), nullptr, 0);
	ID3D11Buffer* pVsCb0 = s.vsCb0.Get();
	pCtx->VSSetConstantBuffers(0, 1, &pVsCb0);
	ID3D11ShaderResourceView* pVsSrv0 = s.vsSrv0.Get();
	pCtx->VSSetShaderResources(0, 1, &pVsSrv0);
}

static void BakeWholeMapStaticSunShadow(ID3D11Device* pDevice, ID3D11DeviceContext* pCtx, const std::string& svMap, const float sunDir[3])
{
	LARGE_INTEGER freq{}, tStart{}, tEnd{};
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&tStart);

	std::vector<float> worldVerts;
	std::vector<uint16> worldIndices;
	std::vector<ShadowMeshDisk_t> worldMeshes;
	float mins[3]{}, maxs[3]{};
	if (!ReadBspShadowMeshes(svMap, worldVerts, worldIndices, worldMeshes, mins, maxs))
	{
		s_Shadow.svBakedMap = svMap;
		s_Shadow.bBaked = false;
		return;
	}

	// Pad playable world bounds modestly; clamp to avoid skybox outliers if any.
	constexpr float PAD = 512.0f;
	for (int a = 0; a < 3; ++a)
	{
		mins[a] -= PAD;
		maxs[a] += PAD;
	}

	// Build orthonormal sun basis: sunDir points TOWARD the sun.
	const float ref[3] = { 0.0f, fabsf(sunDir[2]) < 0.95f ? 0.0f : 1.0f, fabsf(sunDir[2]) < 0.95f ? 1.0f : 0.0f };
	float right[3] = {
		ref[1] * sunDir[2] - ref[2] * sunDir[1],
		ref[2] * sunDir[0] - ref[0] * sunDir[2],
		ref[0] * sunDir[1] - ref[1] * sunDir[0]
	};
	const float rLen = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
	if (rLen < 1e-5f)
		return;
	right[0] /= rLen; right[1] /= rLen; right[2] /= rLen;

	const float up[3] = {
		sunDir[1] * right[2] - sunDir[2] * right[1],
		sunDir[2] * right[0] - sunDir[0] * right[2],
		sunDir[0] * right[1] - sunDir[1] * right[0]
	};

	float minX = FLT_MAX, maxX = -FLT_MAX;
	float minY = FLT_MAX, maxY = -FLT_MAX;
	float minS = FLT_MAX, maxS = -FLT_MAX;
	for (int c = 0; c < 8; ++c)
	{
		const float px = (c & 1) ? maxs[0] : mins[0];
		const float py = (c & 2) ? maxs[1] : mins[1];
		const float pz = (c & 4) ? maxs[2] : mins[2];
		const float lx = px * right[0] + py * right[1] + pz * right[2];
		const float ly = px * up[0] + py * up[1] + pz * up[2];
		const float ls = px * sunDir[0] + py * sunDir[1] + pz * sunDir[2];
		minX = (std::min)(minX, lx); maxX = (std::max)(maxX, lx);
		minY = (std::min)(minY, ly); maxY = (std::max)(maxY, ly);
		minS = (std::min)(minS, ls); maxS = (std::max)(maxS, ls);
	}
	// Expand depth span slightly so near/far geometry never clips at 0 or 1.
	minS -= 1024.0f;
	maxS += 1024.0f;

	const float spanX = (std::max)(maxX - minX, 1.0f);
	const float spanY = (std::max)(maxY - minY, 1.0f);
	const float spanS = (std::max)(maxS - minS, 1.0f);

	UINT nRes = static_cast<UINT>(std::clamp(r2port_static_sun_shadow_res.GetInt(), 1024, 8192));
	// Snap to power-of-two / multiple of 256.
	nRes = (nRes + 255u) & ~255u;

	if (!s_Shadow.depthTex || s_Shadow.nRes != nRes)
	{
		ReleaseBakedTarget();
		D3D11_TEXTURE2D_DESC texDesc{};
		texDesc.Width = nRes;
		texDesc.Height = nRes;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_R32_TYPELESS;
		texDesc.SampleDesc.Count = 1;
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;

		D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
		dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
		dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;

		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
		srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;

		if (FAILED(pDevice->CreateTexture2D(&texDesc, nullptr, &s_Shadow.depthTex))
			|| FAILED(pDevice->CreateDepthStencilView(s_Shadow.depthTex.Get(), &dsvDesc, &s_Shadow.depthDsv))
			|| FAILED(pDevice->CreateShaderResourceView(s_Shadow.depthTex.Get(), &srvDesc, &s_Shadow.depthSrv)))
		{
			Warning(eDLL_T::MS, "r2port_static_sun_shadow: failed to create %ux%u R32_FLOAT shadow map\n", nRes, nRes);
			ReleaseBakedTarget();
			s_Shadow.bFailed = true;
			return;
		}
		s_Shadow.nRes = nRes;
	}

	// Exact shared projection rows used by BOTH the bake VS and the sampling PS:
	//   u = dot(wp, row0.xyz) + row0.w    (ndcX = 2*u - 1)
	//   v = dot(wp, row1.xyz) + row1.w    (ndcY = 1 - 2*v; D3D11 top=0, bottom=1)
	//   z = dot(wp, row2.xyz) + row2.w    (0 = closest to sun, 1 = farthest)
	StaticShadowCB_t cb{};
	cb.row0[0] = right[0] / spanX;
	cb.row0[1] = right[1] / spanX;
	cb.row0[2] = right[2] / spanX;
	cb.row0[3] = -minX / spanX;

	cb.row1[0] = -up[0] / spanY;
	cb.row1[1] = -up[1] / spanY;
	cb.row1[2] = -up[2] / spanY;
	cb.row1[3] = maxY / spanY;

	cb.row2[0] = -sunDir[0] / spanS;
	cb.row2[1] = -sunDir[1] / spanS;
	cb.row2[2] = -sunDir[2] / spanS;
	cb.row2[3] = maxS / spanS;

	cb.params[0] = 1.0f / static_cast<float>(nRes);
	cb.params[1] = r2port_static_sun_shadow_normal_bias.GetFloat();
	cb.params[2] = r2port_static_sun_shadow_z_bias.GetFloat();
	cb.params[3] = 1.0f;

	// Transient GPU buffers for BSP LUMP 0x7C/0x7E world shadow meshes.
	ComPtr<ID3D11Buffer> worldVb, worldIb;
	{
		D3D11_BUFFER_DESC vbd{};
		vbd.ByteWidth = static_cast<UINT>(worldVerts.size() * sizeof(float));
		vbd.Usage = D3D11_USAGE_IMMUTABLE;
		vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		D3D11_SUBRESOURCE_DATA initV{ worldVerts.data(), 0, 0 };

		D3D11_BUFFER_DESC ibd{};
		ibd.ByteWidth = static_cast<UINT>(worldIndices.size() * sizeof(uint16));
		ibd.Usage = D3D11_USAGE_IMMUTABLE;
		ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
		D3D11_SUBRESOURCE_DATA initI{ worldIndices.data(), 0, 0 };

		if (FAILED(pDevice->CreateBuffer(&vbd, &initV, &worldVb))
			|| FAILED(pDevice->CreateBuffer(&ibd, &initI, &worldIb)))
		{
			Warning(eDLL_T::MS, "r2port_static_sun_shadow: failed to upload world shadow buffers\n");
			return;
		}
	}

	// Unbind SRV t29 before writing to depthDsv to avoid D3D11 hazard.
	if (s_Shadow.bBound)
	{
		ID3D11ShaderResourceView* pNull = nullptr;
		pCtx->PSSetShaderResources(STATIC_SHADOW_SRV_SLOT, 1, &pNull);
		s_Shadow.bBound = false;
	}

	BakeSavedState_t saved{};
	SaveBakeState(pCtx, saved);

	pCtx->UpdateSubresource(s_Shadow.bakeCb.Get(), 0, nullptr, &cb, 0, 0);
	pCtx->UpdateSubresource(s_Shadow.psCb.Get(), 0, nullptr, &cb, 0, 0);

	ID3D11RenderTargetView* nullRtvs[4]{};
	pCtx->OMSetRenderTargets(0, nullRtvs, s_Shadow.depthDsv.Get());
	pCtx->ClearDepthStencilView(s_Shadow.depthDsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

	D3D11_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(nRes), static_cast<float>(nRes), 0.0f, 1.0f };
	pCtx->RSSetViewports(1, &vp);
	pCtx->RSSetState(s_Shadow.raster.Get());
	pCtx->OMSetDepthStencilState(s_Shadow.depthState.Get(), 0);
	pCtx->IASetInputLayout(s_Shadow.inputLayout.Get());
	pCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	pCtx->PSSetShader(nullptr, nullptr, 0);
	pCtx->GSSetShader(nullptr, nullptr, 0);
	pCtx->HSSetShader(nullptr, nullptr, 0);
	pCtx->DSSetShader(nullptr, nullptr, 0);

	ID3D11Buffer* pBakeCb = s_Shadow.bakeCb.Get();
	pCtx->VSSetConstantBuffers(0, 1, &pBakeCb);

	// Pass A: BSP world opaque shadow meshes (LUMP 0x7C / 0x7E / 0x7F).
	pCtx->VSSetShader(s_Shadow.vsWorld.Get(), nullptr, 0);
	ID3D11Buffer* pWvb = worldVb.Get();
	const UINT wStride = 12;
	const UINT wOff = 0;
	pCtx->IASetVertexBuffers(0, 1, &pWvb, &wStride, &wOff);
	pCtx->IASetIndexBuffer(worldIb.Get(), DXGI_FORMAT_R16_UINT, 0);

	uint32 nTriCursor = 0;
	uint32 nOpaqueTrisDrawn = 0;
	for (const ShadowMeshDisk_t& sm : worldMeshes)
	{
		if ((sm.flags & 0xFFFFu) == 1u && sm.numTris > 0)
		{
			pCtx->DrawIndexed(sm.numTris * 3u, nTriCursor * 3u, static_cast<INT>(sm.firstVert));
			nOpaqueTrisDrawn += sm.numTris;
		}
		nTriCursor += sm.numTris;
	}

	// Pass B: All shadow-casting wide static props (cliffs, rock pillars, buildings, towers, trees).
	PropBakeContext_t propCtx{ pCtx };
	if (WideStaticProps_IsLoaded())
	{
		pCtx->VSSetShader(s_Shadow.vsInstanced.Get(), nullptr, 0);
		ID3D11ShaderResourceView* pInstSrv = s_Shadow.instSrv.Get();
		pCtx->VSSetShaderResources(0, 1, &pInstSrv);

		WideStaticProps_EnumerateShadowCasters(
			r2port_static_sun_shadow_min_radius.GetFloat(),
			mins, maxs,
			&DrawPropBatchForStaticShadow,
			&propCtx);
	}

	RestoreBakeState(pCtx, saved);

	QueryPerformanceCounter(&tEnd);
	s_Shadow.activeCb = cb;
	s_Shadow.svBakedMap = svMap;
	memcpy(s_Shadow.bakedSunDir, sunDir, sizeof(s_Shadow.bakedSunDir));
	memcpy(s_Shadow.worldMins, mins, sizeof(s_Shadow.worldMins));
	memcpy(s_Shadow.worldMaxs, maxs, sizeof(s_Shadow.worldMaxs));
	s_Shadow.orthoSpan[0] = spanX;
	s_Shadow.orthoSpan[1] = spanY;
	s_Shadow.orthoSpan[2] = spanS;
	s_Shadow.nWorldTris = nOpaqueTrisDrawn;
	s_Shadow.nPropModels = propCtx.nModelsDrawn;
	s_Shadow.nPropInstances = propCtx.nInstancesDrawn;
	s_Shadow.flBakeMs = 1000.0 * static_cast<double>(tEnd.QuadPart - tStart.QuadPart) / static_cast<double>(freq.QuadPart);
	s_Shadow.bBaked = true;

	Msg(eDLL_T::MS,
		"r2port_static_sun_shadow: baked %ux%u R32_FLOAT map for '%s' in %.1f ms "
		"(worldTris=%u, wideProps=%u across %u models, ortho=%.0fx%.0fx%.0f, %.1f u/texel)\n",
		nRes, nRes, svMap.c_str(), s_Shadow.flBakeMs,
		nOpaqueTrisDrawn, propCtx.nInstancesDrawn, propCtx.nModelsDrawn,
		spanX, spanY, spanS, (std::max)(spanX, spanY) / static_cast<float>(nRes));
}

static void EnsureBoundInner()
{
	if (!g_ppD3DDevice || !*g_ppD3DDevice || !g_ppD3DImmediateContext || !*g_ppD3DImmediateContext)
		return;

	ID3D11Device* const pDevice = *g_ppD3DDevice;
	ID3D11DeviceContext* const pCtx = *g_ppD3DImmediateContext;

	if (s_bLevelResetPending.exchange(false, std::memory_order_acq_rel))
	{
		UnbindStaticShadow(pCtx);
		ReleaseBakedTarget();
	}

	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	const int nShadowMode = r2port_static_sun_shadow.GetInt();
	if (!pPack || nShadowMode <= 0 || !CModelLoader::IsConvertedLevel() || s_Shadow.bFailed)
	{
		UnbindStaticShadow(pCtx);
		return;
	}

	char szLevel[CModelLoader::LEVEL_NAME_SIZE]{};
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));
	if (!szLevel[0] || (nShadowMode < 2 && !R5Provider_IsApexMap(szLevel)))
	{
		UnbindStaticShadow(pCtx);
		return;
	}
	const std::string svMap = szLevel;

	// Read live unit sun direction from TFO's cb2[13].xyz CPU shadow.
	const float* const pCb2 = g_MaterialSystemDll.Offset(MATSYS_CB2_SHADOW_RVA).RCast<const float*>();
	float sunDir[3] = { pCb2[13 * 4 + 0], pCb2[13 * 4 + 1], pCb2[13 * 4 + 2] };
	const float sunLen = sqrtf(sunDir[0] * sunDir[0] + sunDir[1] * sunDir[1] + sunDir[2] * sunDir[2]);
	if (sunLen < 0.5f || !std::isfinite(sunLen))
		return;
	sunDir[0] /= sunLen; sunDir[1] /= sunLen; sunDir[2] /= sunLen;

	if (!EnsurePipeline(pDevice))
		return;

	const UINT nWantedRes = (static_cast<UINT>(std::clamp(r2port_static_sun_shadow_res.GetInt(), 1024, 8192)) + 255u) & ~255u;
	const float sunDot = sunDir[0] * s_Shadow.bakedSunDir[0] + sunDir[1] * s_Shadow.bakedSunDir[1] + sunDir[2] * s_Shadow.bakedSunDir[2];
	const bool bNeedBake = !s_Shadow.bBaked
		|| s_Shadow.svBakedMap != svMap
		|| s_Shadow.nRes != nWantedRes
		|| sunDot < 0.999f
		|| s_bRebakeRequested.exchange(false, std::memory_order_acq_rel);

	if (bNeedBake)
		BakeWholeMapStaticSunShadow(pDevice, pCtx, svMap, sunDir);

	if (!s_Shadow.bBaked || !s_Shadow.depthSrv || !s_Shadow.psCb)
	{
		UnbindStaticShadow(pCtx);
		return;
	}

	// Update live bias parameters if changed via ConVar.
	const float flNBias = r2port_static_sun_shadow_normal_bias.GetFloat();
	const float flZBias = r2port_static_sun_shadow_z_bias.GetFloat();
	if (fabsf(s_Shadow.activeCb.params[1] - flNBias) > 1e-4f || fabsf(s_Shadow.activeCb.params[2] - flZBias) > 1e-6f)
	{
		s_Shadow.activeCb.params[1] = flNBias;
		s_Shadow.activeCb.params[2] = flZBias;
		pCtx->UpdateSubresource(s_Shadow.psCb.Get(), 0, nullptr, &s_Shadow.activeCb, 0, 0);
	}

	// Keep PS t29 and PS b5 bound across frames.
	ID3D11ShaderResourceView* pSrv = s_Shadow.depthSrv.Get();
	ID3D11Buffer* pCb = s_Shadow.psCb.Get();
	pCtx->PSSetShaderResources(STATIC_SHADOW_SRV_SLOT, 1, &pSrv);
	pCtx->PSSetConstantBuffers(STATIC_SHADOW_CB_SLOT, 1, &pCb);
	s_Shadow.bBound = true;
}

static void R2LookStaticShadow_Rebake_f(const CCommand&)
{
	s_bRebakeRequested.store(true, std::memory_order_release);
	Msg(eDLL_T::MS, "r2port_static_sun_shadow: rebake scheduled for next frame\n");
}

static void R2LookStaticShadow_Status_f(const CCommand&)
{
	const float uPerTexel = s_Shadow.nRes > 0 ? (std::max)(s_Shadow.orthoSpan[0], s_Shadow.orthoSpan[1]) / static_cast<float>(s_Shadow.nRes) : 0.0f;
	Msg(eDLL_T::MS,
		"r2port_static_sun_shadow: enabled=%d baked=%d bound=%d map='%s' res=%u worldTris=%u wideProps=%u (%u models) "
		"ortho=%.0fx%.0fx%.0f (%.1f u/texel) bakeMs=%.1f sun=(%.3f,%.3f,%.3f) nBias=%.1f zBias=%.5f failed=%d\n",
		r2port_static_sun_shadow.GetBool() ? 1 : 0,
		s_Shadow.bBaked ? 1 : 0,
		s_Shadow.bBound ? 1 : 0,
		s_Shadow.svBakedMap.empty() ? "-" : s_Shadow.svBakedMap.c_str(),
		s_Shadow.nRes, s_Shadow.nWorldTris, s_Shadow.nPropInstances, s_Shadow.nPropModels,
		s_Shadow.orthoSpan[0], s_Shadow.orthoSpan[1], s_Shadow.orthoSpan[2], uPerTexel,
		s_Shadow.flBakeMs,
		s_Shadow.bakedSunDir[0], s_Shadow.bakedSunDir[1], s_Shadow.bakedSunDir[2],
		r2port_static_sun_shadow_normal_bias.GetFloat(),
		r2port_static_sun_shadow_z_bias.GetFloat(),
		s_Shadow.bFailed ? 1 : 0);
}

static ConCommand r2port_static_sun_shadow_rebake("r2port_static_sun_shadow_rebake", R2LookStaticShadow_Rebake_f,
	"Force rebake of the whole-map static sun shadow map on the next frame.", FCVAR_CLIENTDLL);
static ConCommand r2port_static_sun_shadow_status("r2port_static_sun_shadow_status", R2LookStaticShadow_Status_f,
	"Print status of the whole-map static sun shadow map.", FCVAR_CLIENTDLL);

} // namespace

void R2LookStaticShadow_EnsureBound()
{
	if (s_Shadow.bFailed)
		return;
	__try
	{
		EnsureBoundInner();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		s_Shadow.bFailed = true;
		Warning(eDLL_T::MS, "r2port_static_sun_shadow: faulted (0x%08lX); disabled for this session\n",
			static_cast<unsigned long>(GetExceptionCode()));
	}
}

void R2LookStaticShadow_Release()
{
	ID3D11DeviceContext* const pCtx = g_ppD3DImmediateContext ? *g_ppD3DImmediateContext : nullptr;
	UnbindStaticShadow(pCtx);
	s_Shadow = StaticShadowState_t{};
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VR2LookStaticShadowBindings, [](CModule& module)
{
	s_pppVbPages = module.Offset(MATSYS_VB_PAGES_RVA).RCast<uint8***>();
	s_pVbConfig = module.Offset(MATSYS_VB_CONFIG_RVA).RCast<const uint32*>();
	s_pppIbPages = module.Offset(MATSYS_IB_PAGES_RVA).RCast<uint8***>();
	s_pIbConfig = module.Offset(MATSYS_IB_CONFIG_RVA).RCast<const uint32*>();

	ShaderDevice_AddShutdownCallback([]
	{
		R2LookStaticShadow_Release();
	});

	CModelLoader::AddLevelCallback([](const char* /*pszMapName*/, bool /*bConverted*/)
	{
		s_bLevelResetPending.store(true, std::memory_order_release);
	});
});
