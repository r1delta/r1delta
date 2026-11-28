#include "core/stdafx.h"
#include "core/init.h"
#include <d3d11.h>
#include <typeinfo>
#include "materialsystem/ctexture.h"
#include "materialsystem/graphics_flight_recorder_hooks.h"
#include "materialsystem/shaderapidx11/gfxglobalsdx11.h"
#include "materialsystem/shaderapidx11/gfx_textures.h"
#include "materialsystem/shaderapidx11/texturealias.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "security/guard.h"
#include <atomic>
#include <mutex>

static TextureAlias::CTextureAliasTracker s_TextureAliases;
static std::atomic<unsigned> s_nTextureAliasLoggedEvents{ 0 };
static void (*ShaderAPI__WriteTextureAlias)(int16, int16);
static std::mutex s_WideLightDataMutex;
static const uint8* s_pWideLightData;
static size_t s_nWideLightBytes;
static std::atomic<bool> s_bBc7SrgbPatched{ false };

static void LogTextureAliasEvent(const char* pszAction, int16 nAliasHandle, int16 nSourceHandle)
{
	if (s_nTextureAliasLoggedEvents.fetch_add(1, std::memory_order_relaxed) < 32)
		DevMsg(eDLL_T::MS, "R1Delta: materialsystem_dx11 %s texture alias %d of handle %d\n",
			pszAction, static_cast<int>(nAliasHandle), static_cast<int>(nSourceHandle));
}

static const void* LookupTextureResource(int16 nHandle)
{
	if (nHandle <= 0 || !g_ppTextureBuckets || !g_pnTextureBucketCount)
		return nullptr;
	const uint32 nIndex = static_cast<uint32>(nHandle - 1);
	const uint32 nBucket = nIndex / TextureAlias::kTextureRecordsPerBucket;
	const uint32 nSlot = nIndex % TextureAlias::kTextureRecordsPerBucket;
	const auto ppBuckets = reinterpret_cast<const TextureAlias::TextureBucket* const*>(*g_ppTextureBuckets);
	if (!ppBuckets || nBucket >= *g_pnTextureBucketCount)
		return nullptr;
	const TextureAlias::TextureBucket* pBucket = ppBuckets[nBucket];
	if (!pBucket || !(pBucket->allocatedSlots[nSlot >> 6] & (uint64{ 1 } << (nSlot & 63))))
		return nullptr;
	return pBucket->records[nSlot].pResource;
}

static void ClearTextureAliases(int16 nHandle)
{
	if (Sec_GuardDisabled("texture_alias"))
		return;
	s_TextureAliases.ClearAliasesOf(nHandle, &LookupTextureResource,
		[nHandle](int16 nAliasHandle, int16 nAliasSlot)
	{
		ShaderAPI__WriteTextureAlias(nAliasSlot, 0);
		LogTextureAliasEvent("cleared", nAliasHandle, nHandle);
	});
}

static void RestoreTextureAliases(int16 nHandle)
{
	if (Sec_GuardDisabled("texture_alias"))
		return;
	s_TextureAliases.RestoreAliasesOf(nHandle, [nHandle](int16 nAliasHandle, int16 nAliasSlot)
	{
		ShaderAPI__WriteTextureAlias(nAliasSlot, nHandle);
		LogTextureAliasEvent("restored", nAliasHandle, nHandle);
	});
}

DECLARE_HOOK(WriteTextureAlias, "materialsystem_dx11.dll + 0x691C0 : 48 83 EC 08 83 3D C9 82 24 00 00 44 0F B7 D2 0F 84 2E 01 00 00",
	&ShaderAPI__WriteTextureAlias, [](int16 nAliasSlot, int16 nSourceHandle) -> void
{
	s_TextureAliases.OnNativeWriteAlias(nAliasSlot, nSourceHandle);
	ShaderAPI__WriteTextureAlias(nAliasSlot, nSourceHandle);
}, [] { return !IsDedicated() && !Sec_GuardDisabled("texture_alias"); });

DECLARE_HOOK(ReleaseTextures, "materialsystem_dx11.dll + 0x69450 : 4C 8B DC 49 89 4B 08 55 41 55 48 83 EC 48 FF 05 5C AA 15 00",
	[](auto& hook, const int16* pHandles, uint32 nCount) -> uint64
{
	if (pHandles)
		for (uint32 i = 0; i < nCount; ++i)
			ClearTextureAliases(pHandles[i]);
	return hook.Original(pHandles, nCount);
}, [] { return !IsDedicated() && !Sec_GuardDisabled("texture_alias"); });

void ShaderAPI_SetWideLightLevelData(const void* pData, size_t nBytes)
{
	std::lock_guard<std::mutex> lock(s_WideLightDataMutex);
	s_pWideLightData = static_cast<const uint8*>(pData);
	s_nWideLightBytes = pData ? nBytes : 0;
}

static bool MapWideLightPage(const D3D11_SUBRESOURCE_DATA* pInitial, D3D11_SUBRESOURCE_DATA& wide)
{
	std::lock_guard<std::mutex> lock(s_WideLightDataMutex);
	const uintp nPage = reinterpret_cast<uintp>(pInitial->pSysMem);
	const uintp nBase = reinterpret_cast<uintp>(s_pWideLightData);
	if (!s_pWideLightData || nPage < nBase || nPage - nBase >= s_nWideLightBytes)
		return false;
	constexpr size_t nScale = RTL_WIDE_BYTES_PER_TEXEL / RTL_STOCK_BYTES_PER_TEXEL;
	const size_t nOffset = static_cast<size_t>(nPage - nBase);
	const size_t nSlice = pInitial->SysMemSlicePitch;
	if (nOffset > s_nWideLightBytes / nScale
		|| nSlice > (s_nWideLightBytes - nOffset * nScale) / nScale)
	{
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Real-time light page at byte %zu (%zu bytes) is past the map's wide lump 0x69 data (%zu bytes)\n",
			nOffset * nScale, nSlice * nScale, s_nWideLightBytes);
		return false;
	}
	wide.pSysMem = s_pWideLightData + nOffset * nScale;
	wide.SysMemPitch = static_cast<UINT>(pInitial->SysMemPitch * nScale);
	wide.SysMemSlicePitch = static_cast<UINT>(nSlice * nScale);
	return true;
}

DECLARE_HOOK(CreateTextureHandle, "materialsystem_dx11.dll + 0x6A5A0 : 48 8B C4 44 89 48 20 44 89 40 18 89 50 10 66 89 48 08 53 55 56 57 48 81",
	[](auto& hook, int16 hTexture, uint nWidth, uint nHeight, uint nDepth, int nImageFormat,
		uint nMips, uint nCount, uint nFlags, const D3D11_SUBRESOURCE_DATA* pInitial,
		int nSourceFormat, const char* pszName, char bFlag) -> void
{
	constexpr uint nRtlUint8Flag = 0x8000000;
	constexpr int nWideImageFormat = 7; // Unused P8 mapping, patched below.
	D3D11_SUBRESOURCE_DATA wide;
	if ((nFlags & nRtlUint8Flag) && pInitial && MapWideLightPage(pInitial, wide))
	{
		hook.Original(hTexture, nWidth, nHeight, nDepth, nWideImageFormat, nMips, nCount,
			nFlags & ~nRtlUint8Flag, &wide, nWideImageFormat, pszName, bFlag);
		RestoreTextureAliases(hTexture);
		Msg(eDLL_T::MS, "Real-time light page %s: %ux%u R16G16B16A16_UINT (wide lump 0x69)\n",
			pszName ? pszName : "", nWidth, nHeight);
		return;
	}
	hook.Original(hTexture, nWidth, nHeight, nDepth, nImageFormat, nMips, nCount,
		nFlags, pInitial, nSourceFormat, pszName, bFlag);
	RestoreTextureAliases(hTexture);
}, [] { return !IsDedicated(); });

bool ShaderAPI_IsBc7SrgbPatched()
{
	return s_bBc7SrgbPatched.load(std::memory_order_acquire);
}

bool ShaderAPI_IsBc7SrgbUsable(const char** ppszReason)
{
	const char* pszReason = nullptr;
	if (!ShaderAPI_IsBc7SrgbPatched())
		pszReason = "the material system's sRGB switch is not patched";
	else if (ID3D11Device* pDevice = ShaderDevice_GetDevice())
	{
		constexpr UINT nRequired = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_MIP | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
		for (DXGI_FORMAT format : { DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_BC7_UNORM_SRGB })
		{
			UINT nSupport = 0;
			if (FAILED(pDevice->CheckFormatSupport(format, &nSupport)) || (nSupport & nRequired) != nRequired)
			{
				pszReason = "the GPU does not sample BC7 textures (below D3D feature level 11)";
				break;
			}
		}
	}
	else
		pszReason = "the D3D11 device does not exist yet";
	if (ppszReason)
		*ppszReason = pszReason;
	return !pszReason;
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", ShaderTextureFormatPatches, [](CModule& module)
{
	// All five UNORM formats have an adjacent SRGB twin; replace the native
	// 54-byte 28/71/74/77 switch with one shared increment including BC7 (98).
	Module_CheckedRVA(module, 0x6A7F2,
		"41 83 F8 1C 74 2A 41 83 F8 47 74 1C 41 83 F8 4A 74 0E 41 83 F8 4D 75 1E "
		"41 B8 4E 00 00 00 EB 16 41 B8 4B 00 00 00 EB 0E 41 B8 48 00 00 00 EB 06 41 B8 1D 00 00 00").Patch(SHADERAPI_BC7_SRGB_SWITCH_PATCH);
	// P8 is unused in the native mapping; wide light pages select it for the
	// R16G16B16A16_UINT format. Reverse mapping must report eight-byte texels
	// rather than -1 so native texture accounting never reads before its table.
	Module_CheckedRVA(module, 0x162B84, "3D 00 00 00 00 00 00 00 00 00 00 00 41 00 00 00").Offset(8).Patch({ 12, 0, 0, 0 });
	Module_CheckedRVA(module, 0x162568, "18 00 00 00 19 00 00 00 FF FF FF FF FF FF FF FF").Offset(8).Patch({ 25, 0, 0, 0 });
	s_bBc7SrgbPatched.store(true, std::memory_order_release);
});

ON_DLL_UNLOAD_CLIENT("materialsystem_dx11.dll", ShaderTextureStateCleanup, [](CModule&)
{
	s_TextureAliases.Reset();
	ShaderAPI_SetWideLightLevelData(nullptr, 0);
	s_bBc7SrgbPatched.store(false, std::memory_order_release);
});

// BindTextureHandleArrayMasked always fills four slots.
constexpr size_t MASKED_ARRAY_SLOTS = 4;

//=============================================================================//
//
// Purpose: Shader-resource binds of textures that were never built.
//
// The engine builds the per-instance lighting textures of models and static
// props from TFO map lumps. A map without those lumps leaves them unbuilt: the
// CTexture has no frames and its device texture handle is 0. The two
// shader-resource binders index their handle table with 'handle - 1', so
// handle 0 reads outside the table. Both bind the material system's default
// texture instead, which is what the lighting texture binder already does for
// a null texture.
//
//=============================================================================//
//-----------------------------------------------------------------------------
// Purpose: holds the views in pending slots 0 to nCount - 1
//-----------------------------------------------------------------------------
static void ShaderResourceHold_PendingRange(const uint64 nCount)
{
	const size_t nSlots = nCount < PENDING_SHADER_RESOURCE_SLOTS ? static_cast<size_t>(nCount) : PENDING_SHADER_RESOURCE_SLOTS;

	for (size_t i = 0; i < nSlots; ++i)
		ShaderResourceHold_Pending(static_cast<int>(i));
}
//-----------------------------------------------------------------------------
// Purpose: binds the default texture in place of a texture without a device
//          texture
//-----------------------------------------------------------------------------
DECLARE_HOOK(BindTextureHandle, "materialsystem_dx11.dll + 0x6B0A0 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC",
	[](auto& hook, int nSampler, ShaderAPITextureHandle_t hTexture) -> int64
{
	if (hTexture == INVALID_SHADERAPI_TEXTURE_HANDLE)
		hTexture = DEFAULT_SHADERAPI_TEXTURE_HANDLE;

	const int64 nResult = hook.Original(nSampler, hTexture);
	ShaderResourceHold_Pending(nSampler);
	return nResult;
});

//-----------------------------------------------------------------------------
// Purpose: binds the default texture in place of a texture without frames
//-----------------------------------------------------------------------------
DECLARE_HOOK(BindLightingTexture, "materialsystem_dx11.dll + 0x6B560 : 48 89 5C 24 10 57 48 83 EC 20 48 85 C9 74 0D 48 8B 01 33 D2",
	[](auto& hook, CTexture* pTexture) -> int64
{
	if (pTexture && typeid(*pTexture) == typeid(CTexture) && pTexture->GetFrameCount() == 0)
		pTexture = nullptr;

	return hook.Original(pTexture);
});
//-----------------------------------------------------------------------------
// Purpose: pending-slot binders
//-----------------------------------------------------------------------------
DECLARE_HOOK(BindTextureHandleArray, "materialsystem_dx11.dll + 0x6B210 : 48 89 5C 24 18 55 56 41 56 48 83 EC 20 33 ED 48 8B F2 4C 8B",
	[](auto& hook, const ShaderAPITextureHandle_t* const pHandles, const uint64 nCount) -> void
{
	hook.Original(pHandles, nCount);
	ShaderResourceHold_PendingRange(nCount);
});

DECLARE_HOOK(BindTextureHandleArrayMasked, "materialsystem_dx11.dll + 0x6B3A0 : 48 89 5C 24 10 48 89 6C 24 18 48 89 7C 24 20 41 54 41 56 41",
	[](auto& hook, const ShaderAPITextureHandle_t* const pHandles, const int64 nUnused, const uint64 nSamplerMask) -> int64
{
	const int64 nResult = hook.Original(pHandles, nUnused, nSamplerMask);
	ShaderResourceHold_PendingRange(MASKED_ARRAY_SLOTS);

	return nResult;
});

DECLARE_HOOK(BindShaderResourceViewSlot0, "materialsystem_dx11.dll + 0x6B4D0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 8B 02 48 8B",
	[](auto& hook, void* const pUnused, ID3D11ShaderResourceView* const pView) -> bool
{
	const bool bResult = hook.Original(pUnused, pView);
	ShaderResourceHold_Pending(0);

	return bResult;
});

// Texture creation flags that select the view layout (CreateTexture2D).
constexpr uint32 TEXFLAG_CUBEMAP = 0x1;
constexpr uint32 TEXFLAG_RENDERTARGET = 0x2;
constexpr uint32 TEXFLAG_DEPTHSTENCIL = 0x8;
constexpr uint32 TEXFLAG_SRV_RENDERTARGET = 0x400002;
constexpr uint32 TEXFLAG_SRV_DEPTHSTENCIL = 0x800008;
constexpr uint32 TEXFLAG_SRV_DEPTH_READ = 0x80000;
constexpr uint32 TEXFLAG_RENDERTARGET_ARRAY = 0x400000;
constexpr uint32 TEXFLAG_DEPTHSTENCIL_ARRAY = 0x800000;
constexpr uint32 TEXFLAG_FORCE_ARRAY_VIEW = 0x4000000;

//-----------------------------------------------------------------------------
// Purpose: view layout bits of a 2D texture, in the creator's branch order
//-----------------------------------------------------------------------------
static uint32 Gfr_Texture2DViewLayout(const uint32 nFlags, const uint32 nArraySize)
{
	const bool bShaderView = (nFlags & TEXFLAG_SRV_RENDERTARGET) != 0
		|| (nFlags & TEXFLAG_SRV_DEPTHSTENCIL) == 0 || (nFlags & TEXFLAG_SRV_DEPTH_READ) != 0;
	const uint32 nLayout = bShaderView && (nFlags & TEXFLAG_CUBEMAP) == 0
		&& (nArraySize != 1 || (nFlags & TEXFLAG_FORCE_ARRAY_VIEW) != 0) ? 1u : 0u;

	if ((nFlags & TEXFLAG_RENDERTARGET) != 0)
		return nLayout;
	if ((nFlags & TEXFLAG_RENDERTARGET_ARRAY) != 0)
		return nLayout | 2u;
	if ((nFlags & TEXFLAG_DEPTHSTENCIL) != 0)
		return nLayout | 4u;
	if ((nFlags & TEXFLAG_DEPTHSTENCIL_ARRAY) != 0)
		return nLayout | 2u | 4u;
	return nLayout;
}

DECLARE_HOOK(CreateTexture2D, "materialsystem_dx11.dll + 0x69DE0 : 48 89 5C 24 08 44 89 44 24 18 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E0 48 81 EC 20 01 00 00",
	[](auto& hook, int64* pRecord, int nWidth, int nHeight, int nFormat, int nMipCount,
		uint32 nArraySize, int nFlags, int64 pInitialData) -> int64
{
	GfrResourceDescription_t description;
	description.m_nWidth = static_cast<uint32>(nWidth);
	description.m_nHeight = static_cast<uint32>(nHeight);
	description.m_nDepth = 1;
	description.m_nFormat = static_cast<uint32>(nFormat);
	description.m_nMipCount = static_cast<uint32>(nMipCount);
	description.m_nArraySize = nArraySize;
	description.m_nFlags = static_cast<uint32>(nFlags);
	description.m_nViewLayout = Gfr_Texture2DViewLayout(description.m_nFlags, nArraySize);
	description.m_nDimension = 2;

	const uint64 nGeneration = Gfr_BeginCreation(pRecord, description, hook.ReturnAddress());
	const int64 nResult = hook.Original(pRecord, nWidth, nHeight, nFormat, nMipCount, nArraySize, nFlags, pInitialData);
	Gfr_EndCreation(pRecord, nGeneration, description, nResult);
	return nResult;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(CreateTexture1D, "materialsystem_dx11.dll + 0x69B60 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 6C 24 20 55 41 56 41 57 48 8D 6C 24 D1 48 81 EC C0 00 00 00",
	[](auto& hook, int64* pRecord, int nWidth, int nFormat, int nMipCount,
		uint32 nArraySize, int nFlags, int64 pInitialData) -> char*
{
	GfrResourceDescription_t description;
	description.m_nWidth = static_cast<uint32>(nWidth);
	description.m_nHeight = 1;
	description.m_nDepth = 1;
	description.m_nFormat = static_cast<uint32>(nFormat);
	description.m_nMipCount = static_cast<uint32>(nMipCount);
	description.m_nArraySize = nArraySize;
	description.m_nFlags = static_cast<uint32>(nFlags);
	description.m_nDimension = 1;
	// The 1D creator always writes a single shader view at record+8, even for
	// an array; its optional record+32 target view is a single view too.

	const uint64 nGeneration = Gfr_BeginCreation(pRecord, description, hook.ReturnAddress());
	char* const pResult = hook.Original(pRecord, nWidth, nFormat, nMipCount, nArraySize, nFlags, pInitialData);
	Gfr_EndCreation(pRecord, nGeneration, description, reinterpret_cast<intp>(pResult));
	return pResult;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(CreateTexture3D, "materialsystem_dx11.dll + 0x6A460 : 48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 41 56 48 81 EC 80 00 00 00",
	[](auto& hook, int64* pRecord, int nWidth, int nHeight, int64 nUnused, int nFormat,
		int nMipCount, int nArraySize, uint32 nFlags) -> int64
{
	GfrResourceDescription_t description;
	description.m_nWidth = static_cast<uint32>(nWidth);
	description.m_nHeight = static_cast<uint32>(nHeight);
	// The creator writes the height into both Height and Depth of the
	// D3D11_TEXTURE3D_DESC. 'nArraySize' only feeds the memory accounting.
	description.m_nDepth = static_cast<uint32>(nHeight);
	description.m_nFormat = static_cast<uint32>(nFormat);
	description.m_nMipCount = static_cast<uint32>(nMipCount);
	description.m_nArraySize = static_cast<uint32>(nArraySize);
	description.m_nFlags = nFlags;
	description.m_nDimension = 3;

	const uint64 nGeneration = Gfr_BeginCreation(pRecord, description, hook.ReturnAddress());
	const int64 nResult = hook.Original(pRecord, nWidth, nHeight, nUnused, nFormat, nMipCount, nArraySize, nFlags);
	Gfr_EndCreation(pRecord, nGeneration, description, nResult);
	return nResult;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(ReleaseTextureHandle, "materialsystem_dx11.dll + 0x68BF0 : 40 57 41 54 41 55 41 57 48 83 EC 28 FF 0D ?? ?? ?? ?? 45 33 ED 48 8B 05 ?? ?? ?? ??",
	[](auto& hook, int16 nHandle) -> uint64*
{
	ClearTextureAliases(nHandle);
	const uintp nKey = Gfr_TextureKey(nHandle);
	const uint64 nGeneration = GraphicsFlightRecorder_ResourceGeneration(nKey);
	const uintp nCaller = Gfr_CallerRva(hook.ReturnAddress());

	if (nKey)
		GraphicsFlightRecorder_ResourceReleaseBegin(nKey, nGeneration, nCaller);
	else
		GraphicsFlightRecorder_Record(GfrEventKind_t::TextureReleaseBegin, 0, 0, nCaller, static_cast<uint16>(nHandle));

	uint64* const pResult = hook.Original(nHandle);

	if (nKey)
		GraphicsFlightRecorder_ResourceReleaseEnd(nKey, nGeneration);
	else
		GraphicsFlightRecorder_Record(GfrEventKind_t::TextureReleaseEnd, 0, 0,
			static_cast<uint16>(nHandle), reinterpret_cast<uintp>(pResult));

	return pResult;
}, [] { return !IsDedicated(); });
