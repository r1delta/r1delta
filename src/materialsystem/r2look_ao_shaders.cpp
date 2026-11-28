//=============================================================================//
//
// Purpose: Pixel shader twins for r2port_sso and r2port_lm_bicubic.
//
// Direct VCS chunk-load and combo-resolution hooks leave D3D's COM tables
// untouched. After a successful native pixel load, replay its chunks to create
// the accepted SSO/bicubic twins, while the engine keeps every stock object.
// The native combo resolver selects the live twin before its caller binds it.
//
// The device-lifetime cache owns its twins and releases them before native
// device shutdown. No private-data references tie native shaders to twins.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/modelloader.h"
#include "materialsystem/r2look_ao_internal.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_dxbcpatch.h"
#include "materialsystem/shaderpacks.h"
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

constexpr size_t SHADER_MIN_DXBC_BYTES = 64;

// Twin index = live mask - 1.
constexpr unsigned TWIN_SSO = 1u;
constexpr unsigned TWIN_LIGHTMAP = 2u;
constexpr int TWIN_COUNT = 3;

constexpr uint32 VCS_CHUNK_KIND_MASK = 0xC0000000u;
constexpr uint32 VCS_CHUNK_SIZE_MASK = 0x3FFFFFFFu;
constexpr size_t VCS_LOADER_BUFFER_BYTES = 0x60000;
constexpr uint32 VCS_BZIP2_OUTPUT_BYTES = 0x20000;

// Native BZip2's x64 bz_stream layout; the codec owns its state and allocator.
struct ShaderChunkBzip2Stream_t
{
	const uint8* next_in;
	uint32 avail_in;
	uint32 total_in_lo32;
	uint32 total_in_hi32;
	uint8* next_out;
	uint32 avail_out;
	uint32 total_out_lo32;
	uint32 total_out_hi32;
	void* state;
	void* (*bzalloc)(void*, int, int);
	void (*bzfree)(void*, void*);
	void* opaque;
};
static_assert(offsetof(ShaderChunkBzip2Stream_t, next_out) == 0x18);
static_assert(offsetof(ShaderChunkBzip2Stream_t, opaque) == 0x48);
static_assert(sizeof(ShaderChunkBzip2Stream_t) == 0x50);

// Specialized native codec entries used by the original VCS loader.
static int (*v_ShaderChunk_Bzip2Init)(ShaderChunkBzip2Stream_t*);
static int (*v_ShaderChunk_Bzip2Decode)(ShaderChunkBzip2Stream_t*);
static int (*v_ShaderChunk_Bzip2End)(ShaderChunkBzip2Stream_t*);
static uint32 (*v_ShaderChunk_LzmaDecode)(void*, const uint8*, uint8*);
static ID3D11PixelShader** g_ppCurrentPixelShader;

struct ShaderTwins_t
{
	ComPtr<ID3D11PixelShader> pTwin[TWIN_COUNT];
	unsigned nApplied;                      // TWIN_* masks that have a twin
};

static bool s_bShaderDeviceReady = false;
static std::atomic<unsigned> s_nLiveMask = TWIN_SSO | TWIN_LIGHTMAP;

static SRWLOCK s_TwinsLock = SRWLOCK_INIT;
static std::unordered_map<ID3D11PixelShader*, ShaderTwins_t> s_Twins;
static std::unordered_map<ID3D11PixelShader*, ID3D11PixelShader*> s_StockByTwin;

static std::atomic<unsigned> s_nCreated = 0;          // native pixel shader objects observed
static std::atomic<unsigned> s_nSsoPatched = 0;       // shaders with an SSO twin
static std::atomic<unsigned> s_nSsoUnpatched = 0;     // no env cube sample at t5 / not SM5 / t31 in use
static std::atomic<unsigned> s_nLightmapPatched = 0;  // shaders with a bicubic twin
static std::atomic<unsigned> s_nTwinsCreated = 0;
static std::atomic<unsigned> s_nTwinCreateFailed = 0; // patched bytes rejected by CreatePixelShader
static std::atomic<unsigned long long> s_nTwinBinds = 0;
static std::atomic<long long> s_nPatchTicks = 0;


void R2LookAo_SetLiveShaderPatches(const bool bSso, const bool bLightmapBicubic)
{
	s_nLiveMask = (bSso ? TWIN_SSO : 0u) | (bLightmapBicubic ? TWIN_LIGHTMAP : 0u);
}

//-----------------------------------------------------------------------------
// Purpose: create one patch combination owned by the device-lifetime cache
//-----------------------------------------------------------------------------
static bool ShaderTwins_Create(ID3D11Device* pDevice, const std::vector<uint8>& dxbc, ComPtr<ID3D11PixelShader>& pTwin)
{
	if (FAILED(pDevice->CreatePixelShader(dxbc.data(), dxbc.size(), nullptr, pTwin.GetAddressOf())) || !pTwin)
	{
		s_nTwinCreateFailed.fetch_add(1, std::memory_order_relaxed);
		return false;
	}

	s_nTwinsCreated.fetch_add(1, std::memory_order_relaxed);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: attach patched twins to one successfully created native pixel shader
//-----------------------------------------------------------------------------
static void ShaderTwins_Register(ID3D11Device* pDevice, ID3D11PixelShader* pStock, const uint8* pBytes, const uint32 nLength)
{
	s_nCreated.fetch_add(1, std::memory_order_relaxed);
	ShaderTwins_t twins = {};

	bool bPrepareSso = false, bPrepareLightmap = false;
	ShaderPacks_GetPatchCapabilities(bPrepareSso, bPrepareLightmap);
	if (pBytes && nLength > SHADER_MIN_DXBC_BYTES)
	{
		LARGE_INTEGER start, end;
		QueryPerformanceCounter(&start);

		const std::vector<uint8> stock(pBytes, pBytes + nLength);
		std::vector<uint8> lightmap, sso, both;
		bool bLightmap = false, bSso = false;

		if (bPrepareLightmap)
		{
			dxbc::LightmapBicubicReport report;
			bLightmap = dxbc::PatchLightmapBicubic(stock, lightmap, report);
		}

		if (bPrepareSso)
		{
			dxbc::PatchOptions options;
			options.aoSlot = R2LOOKAO_OCCLUSION_SLOT;
			options.aoWeight = 1.0f;
			options.occlusionInput = true;
			dxbc::PatchReport report;
			bSso = dxbc::PatchDxbc(stock, sso, report, options);

			if (bSso && bLightmap)
			{
				dxbc::PatchReport bothReport;
				if (!dxbc::PatchDxbc(lightmap, both, bothReport, options))
					both.clear();
			}

			(bSso ? s_nSsoPatched : s_nSsoUnpatched).fetch_add(1, std::memory_order_relaxed);
		}

		if (bLightmap)
			s_nLightmapPatched.fetch_add(1, std::memory_order_relaxed);

		if (bSso && ShaderTwins_Create(pDevice, sso, twins.pTwin[TWIN_SSO - 1]))
			twins.nApplied |= TWIN_SSO;

		if (bLightmap && ShaderTwins_Create(pDevice, lightmap, twins.pTwin[TWIN_LIGHTMAP - 1]))
			twins.nApplied |= TWIN_LIGHTMAP;

		constexpr int nBoth = (TWIN_SSO | TWIN_LIGHTMAP) - 1;
		if (!both.empty())
			ShaderTwins_Create(pDevice, both, twins.pTwin[nBoth]);

		QueryPerformanceCounter(&end);
		s_nPatchTicks.fetch_add(end.QuadPart - start.QuadPart, std::memory_order_relaxed);
	}

	AcquireSRWLockExclusive(&s_TwinsLock);
	const auto previous = s_Twins.find(pStock);
	if (previous != s_Twins.end())
	{
		for (const auto& twin : previous->second.pTwin)
			if (twin)
				s_StockByTwin.erase(twin.Get());
	}
	for (const auto& twin : twins.pTwin)
		if (twin)
			s_StockByTwin[twin.Get()] = pStock;
	if (twins.nApplied)
		s_Twins[pStock] = std::move(twins);
	else
		s_Twins.erase(pStock);
	ReleaseSRWLockExclusive(&s_TwinsLock);

}

//-----------------------------------------------------------------------------
// Purpose: choose the live twin before native callers issue PSSetShader
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderTwins_ResolveShaderCombo, "materialsystem_dx11.dll + 0x71140 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 20",
	[](auto& hook, int nStage, int nDynamicCombo, uint8* pVertexSignature) -> bool
{
	if (nStage != 0 || !s_bShaderDeviceReady)
		return hook.Original(nStage, nDynamicCombo, pVertexSignature);
	R2LookAo_ReconcilePack();

	ID3D11PixelShader* const pPrevious = *g_ppCurrentPixelShader;
	hook.Original(nStage, nDynamicCombo, pVertexSignature);
	ID3D11PixelShader* pShader = *g_ppCurrentPixelShader;
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	const unsigned nDeclared = pPack ? ((pPack->bSso ? TWIN_SSO : 0u) | (pPack->bBicubic ? TWIN_LIGHTMAP : 0u)) : 0u;
	const unsigned nLive = nDeclared & s_nLiveMask.load(std::memory_order_relaxed);

	if (pShader)
	{
		AcquireSRWLockShared(&s_TwinsLock);
		// Native combo caches can retain the last pointer instead of writing a
		// fresh one. Normalize our twin before selecting this frame's style.
		const auto stock = s_StockByTwin.find(pShader);
		if (stock != s_StockByTwin.end())
			pShader = stock->second;
		const auto it = nLive ? s_Twins.find(pShader) : s_Twins.end();

		if (it != s_Twins.end())
		{
			const unsigned nMask = nLive & it->second.nApplied;
			ID3D11PixelShader* const pTwin = nMask ? it->second.pTwin[nMask - 1].Get() : nullptr;

			// A missing combined twin (patcher refused the second pass) falls back to the SSO twin.
			ID3D11PixelShader* const pUse = pTwin ? pTwin : ((nMask & TWIN_SSO) ? it->second.pTwin[TWIN_SSO - 1].Get() : nullptr);

			if (pUse)
			{
				pShader = pUse;
				s_nTwinBinds.fetch_add(1, std::memory_order_relaxed);
			}
		}

		ReleaseSRWLockShared(&s_TwinsLock);
	}

	*g_ppCurrentPixelShader = pShader;
	return pShader != pPrevious;
	}, [] { return !IsDedicated(); });


//-----------------------------------------------------------------------------
// Purpose: replay the native codecs without copying already-stored chunks
//-----------------------------------------------------------------------------
static const uint8* ShaderTwins_DecodeChunk(const uint32 nTag, const uint8* pInput, uint32& nOutputBytes)
{
	const uint32 nKind = nTag & VCS_CHUNK_KIND_MASK;
	nOutputBytes = nTag & VCS_CHUNK_SIZE_MASK;
	if (nKind == 0x80000000u)
		return pInput;

	// Allocate once per shader-loading thread, only for compressed chunks.
	static thread_local std::unique_ptr<uint8[]> buffer;
	if (!buffer)
		buffer.reset(new uint8[VCS_LOADER_BUFFER_BYTES]);

	if (nKind == 0x40000000u)
	{
		nOutputBytes = v_ShaderChunk_LzmaDecode(nullptr, pInput, buffer.get());
	}
	else if (nKind == 0)
	{
		ShaderChunkBzip2Stream_t stream{};
		if (v_ShaderChunk_Bzip2Init(&stream) != 0)
			Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Cannot replay native shader BZip2 initialization\n");
		stream.next_in = pInput;
		stream.avail_in = nOutputBytes;
		stream.next_out = buffer.get();
		stream.avail_out = VCS_BZIP2_OUTPUT_BYTES;
		const int nResult = v_ShaderChunk_Bzip2Decode(&stream);
		nOutputBytes = VCS_BZIP2_OUTPUT_BYTES - stream.avail_out;
		v_ShaderChunk_Bzip2End(&stream);
		if (nResult != 4) // BZ_STREAM_END, as required by the native loader
			Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Cannot replay native shader BZip2 data (error %d)\n", nResult);
	}
	else
	{
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Cannot replay native shader compression 0x%X\n", nKind);
	}
	if (!nOutputBytes || nOutputBytes > VCS_LOADER_BUFFER_BYTES)
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Invalid replayed native shader chunk size %u\n", nOutputBytes);
	return buffer.get();
}

//-----------------------------------------------------------------------------
// Purpose: observe the unchanged native loader's completed pixel shader objects
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderTwins_LoadShaderChunk, "materialsystem_dx11.dll + 0x700A0 : 48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 80 00 00 00",
	[](auto& hook, uint16* pRecord, const uint32* pChunks) -> bool
{
	const bool bResult = hook.Original(pRecord, pChunks);
	bool bPrepareSso = false, bPrepareLightmap = false;
	ShaderPacks_GetPatchCapabilities(bPrepareSso, bPrepareLightmap);
	if (!bResult || !s_bShaderDeviceReady || (!bPrepareSso && !bPrepareLightmap))
		return bResult;

	// The loader's paged 0xC8-byte metadata records identify the shader stage.
	const uint32 nConfig = *g_MaterialSystemDll.Offset(0x2A236C).RCast<uint32*>();
	uint8** const pPages = *g_MaterialSystemDll.Offset(0x2A2360).RCast<uint8***>();
	const uint8* const pMetadata = pPages[pRecord[0] >> (nConfig >> 27)]
		+ (pRecord[0] & (nConfig & 0x07FFFFFFu)) * 0xC8;
	if (*reinterpret_cast<const int*>(pMetadata + 0x20) != 0)
		return bResult;

	ID3D11Device* const pDevice = *g_ppD3DDevice;
	ID3D11PixelShader** const ppShaders = *reinterpret_cast<ID3D11PixelShader***>(reinterpret_cast<uint8*>(pRecord) + 8);
	const uint8* pInput = reinterpret_cast<const uint8*>(pChunks);
	for (;;)
	{
		uint32 nTag;
		memcpy(&nTag, pInput, sizeof(nTag));
		pInput += sizeof(nTag);
		if (nTag == 0xFFFFFFFFu)
			break;
		uint32 nBytes;
		const uint8* pChunk = ShaderTwins_DecodeChunk(nTag, pInput, nBytes);
		pInput += nTag & VCS_CHUNK_SIZE_MASK;
		while (nBytes)
		{
			uint32 nId, nLength;
			if (nBytes < 8)
				Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Incomplete replayed native shader record\n");
			memcpy(&nId, pChunk, sizeof(nId));
			memcpy(&nLength, pChunk + 4, sizeof(nLength));
			pChunk += 8;
			nBytes -= 8;
			if (nId >= pRecord[1] || nLength > nBytes)
				Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Invalid replayed native shader record %u, size %u\n", nId, nLength);
			if (ppShaders[nId])
				ShaderTwins_Register(pDevice, ppShaders[nId], pChunk, nLength);
			pChunk += nLength;
			nBytes -= nLength;
		}
	}
	return bResult;
	}, [] { return !IsDedicated(); });

static void ShaderTwins_OnDeviceReady(ID3D11Device*)
{
	s_bShaderDeviceReady = true;
}

void R2LookAo_ClearShaderTwins()
{
	// Invalidate both the actual binding and native cached pointer. Otherwise
	// the next combo can compare equal and leave a retired twin bound.
	if (ID3D11DeviceContext* const pContext = ShaderDevice_GetImmediateContext())
		pContext->PSSetShader(nullptr, nullptr, 0);
	if (g_ppCurrentPixelShader)
		*g_ppCurrentPixelShader = nullptr;
	AcquireSRWLockExclusive(&s_TwinsLock);
	s_Twins.clear();
	s_StockByTwin.clear();
	ReleaseSRWLockExclusive(&s_TwinsLock);
}

static void ShaderTwins_OnDeviceShutdown()
{
	s_bShaderDeviceReady = false;
	R2LookAo_ClearShaderTwins();
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", ShaderTwinsBindings, [](CModule&)
{
	Module_CheckedRVA(g_MaterialSystemDll, 0xF6D30, "40 53 48 83 EC 20 48 8B D9 48 85 C9").GetPtr(v_ShaderChunk_Bzip2Init);
	Module_CheckedRVA(g_MaterialSystemDll, 0xF79B0, "40 53 48 83 EC 20 48 8B 59 30 48 85 DB").GetPtr(v_ShaderChunk_Bzip2Decode);
	Module_CheckedRVA(g_MaterialSystemDll, 0xF7B50, "48 89 5C 24 08 57 48 83 EC 20 48 8B 79 30").GetPtr(v_ShaderChunk_Bzip2End);
	Module_CheckedRVA(g_MaterialSystemDll, 0x100C10, "48 89 5C 24 10 48 89 74 24 18 4C 89 4C 24 20").GetPtr(v_ShaderChunk_LzmaDecode);
	g_ppCurrentPixelShader = g_MaterialSystemDll.Offset(0x2A2240).RCast<ID3D11PixelShader**>();
	ShaderDevice_AddReadyCallback(&ShaderTwins_OnDeviceReady);
	ShaderDevice_AddShutdownCallback(&ShaderTwins_OnDeviceShutdown);
});

void R2LookAo_PrintShaderStatus(void)
{
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);

	AcquireSRWLockShared(&s_TwinsLock);
	const size_t nTracked = s_Twins.size();
	ReleaseSRWLockShared(&s_TwinsLock);

	bool bPrepareSso = false, bPrepareLightmap = false;
	ShaderPacks_GetPatchCapabilities(bPrepareSso, bPrepareLightmap);
	Msg(eDLL_T::MS, "r2port shader twins: declared sso=%d lm_bicubic=%d device ready=%d created=%u sso patched=%u unpatched=%u "
		"lm patched=%u twins=%u twin create failed=%u tracked=%zu patch time=%.0f ms twin binds=%llu converted level=%d\n",
		bPrepareSso ? 1 : 0, bPrepareLightmap ? 1 : 0, s_bShaderDeviceReady ? 1 : 0,
		s_nCreated.load(), s_nSsoPatched.load(), s_nSsoUnpatched.load(), s_nLightmapPatched.load(), s_nTwinsCreated.load(),
		s_nTwinCreateFailed.load(), nTracked, 1000.0 * static_cast<double>(s_nPatchTicks.load()) / static_cast<double>(frequency.QuadPart),
		s_nTwinBinds.load(), CModelLoader::IsConvertedLevel() ? 1 : 0);
}
