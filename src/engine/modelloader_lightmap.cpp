//=============================================================================//
//
// Purpose: Real-time light lump (0x69) loader with the wide layout
//
// See engine/modelloader.h and docs/re/rtl_lights.md.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/modelloader.h"
#include "engine/host_transition_trace.h"
#include "engine/zone.h"
#include "public/filesystem.h"
#include "materialsystem/cmaterialsystem.h"
#include "materialsystem/shaderapidx11/gfx_textures.h"

constexpr int LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS = 0x69;
static worldbrushdata_t** s_ppLoadWorldBrushData;
static worldbrushdata_t** s_ppActiveWorldBrushData;
static IFileSystem** s_ppEngineFileSystem;
static void (*s_pMapLoadHelperConstruct)(CMapLoadHelper*, int);
constexpr uint8 LIGHTMAP_TYPE_REAL_TIME_LIGHTS = 1;


constexpr int RTL_STOCK_MAX_BYTES_PER_TEXEL = 4;

// Wide list data of the loaded map; replaced when the next map's lump loads
// (the material system reads it again when it re-uploads the lightmaps).
static std::unique_ptr<uint16[]> s_pWideData;
static worldbrushdata_t* s_pWideOwnerBrush = nullptr;

CMapLoadHelper::CMapLoadHelper(int nLump)
{
	s_pMapLoadHelperConstruct(this, nLump);
}

CMapLoadHelper::~CMapLoadHelper()
{
	if (m_pRawData)
		(*s_ppEngineFileSystem)->FreeOptimalReadBuffer(m_pRawData);
}

byte* CMapLoadHelper::LumpBase() { return m_pData; }
int CMapLoadHelper::LumpSize() { return m_nLumpSize; }

//-----------------------------------------------------------------------------
// Purpose: frees the wide real-time light list and forgets the borrowed
//          shader pointer; the level's world brush data keeps only Hunk memory
//-----------------------------------------------------------------------------
void Mod_ReleaseR2LightmapData()
{
	const void* const pOld = s_pWideData.get();
	if (pOld)
	{
		// Clear every worldbrushdata_t still holding the wide heap pointer
		// BEFORE freeing s_pWideData: ShaderPacks_OnLevelShutdown() triggers
		// ReloadMaterials() -> engine's lightmap restore (0xD27A0), which
		// reads host_state.worldbrush->lightmapRealTimeLights (+0x160).
		auto clearBrush = [pOld](worldbrushdata_t* pBrush)
		{
			if (pBrush && pBrush->lightmapRealTimeLights == pOld)
				pBrush->lightmapRealTimeLights = nullptr;
		};
		clearBrush(s_pWideOwnerBrush);
		if (s_ppLoadWorldBrushData)
			clearBrush(*s_ppLoadWorldBrushData);
		if (s_ppActiveWorldBrushData)
			clearBrush(*s_ppActiveWorldBrushData);

		// Flush and detach CLightmapManager (+0x438, pRtlData at +0x498) before
		// releasing the backing buffer so no in-flight RenderThread upload
		// (sub_1800A8330 -> CreateTexture2D) reads freed memory.
		if (!IsDedicated() && g_pMaterialSystem)
		{
			uint8* const pMatsys = reinterpret_cast<uint8*>(g_pMaterialSystem);
			if (*reinterpret_cast<const void* const*>(pMatsys + 0x498) == pOld)
			{
				auto** const pVtbl = *reinterpret_cast<void***>(g_pMaterialSystem);
				auto pfnReleaseLightmaps = reinterpret_cast<void(__fastcall*)(void*)>(pVtbl[0x438 / sizeof(void*)]);
				pfnReleaseLightmaps(g_pMaterialSystem);
			}
		}
	}
	s_pWideOwnerBrush = nullptr;
	ShaderAPI_SetWideLightLevelData(nullptr, 0);
	s_pWideData.reset();
}

//-----------------------------------------------------------------------------
// Purpose: stock layout, as the engine loads it: 1..4 bytes per texel widened
//          to 4 with 0xFF in hunk memory
//-----------------------------------------------------------------------------
static void* RtlLump_LoadStock(const uint8* const pLump, const int nLumpSize, const uint32 nTotalSize)
{
	// 32-bit arithmetic as in the engine (lump size * 4 against 4 bytes per texel)
	const uint32 nScaledLumpSize = 4u * static_cast<uint32>(nLumpSize);
	const int nBytesPerTexel = static_cast<int>(nScaledLumpSize / nTotalSize);
	if (static_cast<uint32>(nBytesPerTexel) * nTotalSize != nScaledLumpSize)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "Odd LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS lump size %d for totalSizeNeed %d.\n", nLumpSize, nTotalSize);
	if (nBytesPerTexel < 1 || nBytesPerTexel > RTL_STOCK_MAX_BYTES_PER_TEXEL)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "Odd LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS need to have between 1 and 4 lights per texel %d.\n", nBytesPerTexel);

	uint8* const pOut = static_cast<uint8*>(Hunk_AllocName(nTotalSize, "Mod_LoadLightmapDataRealTimeLights", false));
	if (!pOut)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "Mod_LoadLightmapDataRealTimeLights: hunk allocation of %u bytes failed\n", nTotalSize);

	const size_t nTexels = nTotalSize / RTL_STOCK_BYTES_PER_TEXEL;
	for (size_t t = 0; t < nTexels; ++t)
	{
		uint8* const pTexel = pOut + t * RTL_STOCK_BYTES_PER_TEXEL;
		memcpy(pTexel, pLump + t * nBytesPerTexel, nBytesPerTexel);
		memset(pTexel + nBytesPerTexel, 0xFF, RTL_STOCK_BYTES_PER_TEXEL - nBytesPerTexel);
	}
	return pOut;
}

//-----------------------------------------------------------------------------
// Purpose: wide layout: four uint16 per texel, each 255 (end) or a GPU light
//          slot the shaders can address
//-----------------------------------------------------------------------------
static void* RtlLump_LoadWide(const uint8* const pLump, const size_t nTexels)
{
	const size_t nValues = nTexels * (RTL_WIDE_BYTES_PER_TEXEL / sizeof(uint16));
	s_pWideData.reset(new uint16[nValues]);
	memcpy(s_pWideData.get(), pLump, nValues * sizeof(uint16));

	size_t nLists = 0, nEntries = 0;
	uint16 nMaxValue = 0;
	for (size_t t = 0; t < nTexels; ++t)
	{
		const uint16* const pList = &s_pWideData[t * 4];
		for (size_t k = 0; k < 4; ++k)
		{
			const uint16 nValue = pList[k];
			if (nValue == RTL_LIST_END)
				break;
			if (nValue > RTL_MAX_LIGHT_VALUE)
			{
				Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS (wide): texel %zu slot %zu holds light %u, the GPU light table ends at %u\n",
					t, k, nValue, RTL_MAX_LIGHT_VALUE);
			}
			nMaxValue = std::max(nMaxValue, nValue);
			nLists += k == 0;
			++nEntries;
		}
	}

	Msg(eDLL_T::ENGINE, "Real-time light lump 0x69: wide layout, %zu texels, %zu lit, %zu entries, highest light slot %u\n",
		nTexels, nLists, nEntries, nMaxValue);
	ShaderAPI_SetWideLightLevelData(s_pWideData.get(), nValues * sizeof(uint16));
	return s_pWideData.get();
}

//-----------------------------------------------------------------------------
// Purpose: loads lump 0x69 of the map being loaded
//-----------------------------------------------------------------------------
DECLARE_HOOK(Mod_LoadLightmapDataRealTimeLights, "engine.dll + 0xE1040 : 48 8B C4 41 56 48 81 EC 70 01 00 00 48 C7 44 24 20 FE FF FF FF 48 89 58",
	[](auto& /*hook*/) -> void
{
	HostTransition_ProfileMark("rtl-lightmap-begin");
	alignas(16) CMapLoadHelper helper(LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS);

	// Neither the previous map's wide data nor its pointer outlives this load.
	Mod_ReleaseR2LightmapData();

	worldbrushdata_t* const pBrush = *s_ppLoadWorldBrushData;
	void*& pRtlData = pBrush->lightmapRealTimeLights;
	pRtlData = nullptr;

	const int nLumpSize = helper.LumpSize();
	if (nLumpSize != 0)
	{
		// 4 bytes per texel of the pages with real-time light lists, summed in 32 bits as the engine does
		const uint8* const pTypes = pBrush->lightmapTypes;
		const uint16* const pSizes = pBrush->lightmapSizes;
		const uint32 nPages = pBrush->numlightmaps;
		uint32 nTotalSize = 0;
		for (uint32 i = 0; i < nPages; ++i)
		{
			if (pTypes[i] == LIGHTMAP_TYPE_REAL_TIME_LIGHTS)
				nTotalSize += static_cast<uint32>(RTL_STOCK_BYTES_PER_TEXEL) * pSizes[i * 2] * pSizes[i * 2 + 1];
		}
		// The engine divides by this sum unchecked.
		if (nTotalSize == 0)
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "LUMP_LIGHTMAP_DATA_REAL_TIME_LIGHTS has %d bytes but no lightmap page has real-time lights\n", nLumpSize);

		const uint8* const pLump = helper.LumpBase();
		const size_t nTexels = nTotalSize / RTL_STOCK_BYTES_PER_TEXEL;
		if (static_cast<size_t>(nLumpSize) == nTexels * RTL_WIDE_BYTES_PER_TEXEL)
		{
			if (IsDedicated())
				Msg(eDLL_T::ENGINE, "Real-time light lump 0x69: wide layout, not kept on a dedicated server\n");
			else
			{
				pRtlData = RtlLump_LoadWide(pLump, nTexels);
				s_pWideOwnerBrush = pBrush;
			}
		}
		else
		{
			pRtlData = RtlLump_LoadStock(pLump, nLumpSize, nTotalSize);
		}
	}

	HostTransition_ProfileMark("rtl-lightmap-end");
});

ON_DLL_LOAD("engine.dll", ModelLightmapBindings, [](CModule& module)
{
	s_ppLoadWorldBrushData = module.Offset(0x22ED188).RCast<worldbrushdata_t**>();
	s_ppActiveWorldBrushData = Module_CheckedRVA(module, 0xD27B4, "48 8B 15 45 64 60 00")
		.ResolveRelativeAddress(3, 7).RCast<worldbrushdata_t**>();
	s_ppEngineFileSystem = module.Offset(0x22EFB68).RCast<IFileSystem**>();
	Module_CheckedRVA(module, 0xE0370, "40 53 57 48 83 EC 48 48 8B 05 02 5E 99 02").GetPtr(s_pMapLoadHelperConstruct);
});
// Forget the borrowed shader data before freeing the owning map allocation.
ON_DLL_UNLOAD("engine.dll", ModelLightmapCleanup, [](CModule&)
{
	Mod_ReleaseR2LightmapData();
});
