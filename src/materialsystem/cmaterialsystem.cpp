//=============================================================================//
//
// Purpose: Material system startup, render thread and frame lifecycle fixes.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "core/limitstats.h"
#include "materialsystem/graphics_flight_recorder.h"
#include "materialsystem/cmaterialsystem.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/shaderapidx11/gfx_textures.h"
#include "filesystem/titanfall2_install.h"
#include "filesystem/r2cache.h"
#include "materialsystem/r2_material_convert.h"
#include "engine/modelloader.h"
#include "game/client/mapoverview.h"
#include "particles/particles.h"
#include "rtech/pakfile.h"
#include "rtech/bsp/bsp_materials.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <unordered_set>


static int64(*CMaterialSystem__OnLevelShutdown)(CMaterialSystem* thisptr);
static int64(*v_CMaterialSystem__EndFrame)(CMaterialSystem* thisptr);

// Native render ring state consumed by CMaterialSystem::EndFrame.
static const uint32* g_pRenderRingWriteCounter;
static const uint32* g_pRenderRingFrame;
static const uint32* g_pRenderRingRetiredCounter;
static const uint32* g_pRenderRingNextRetireFrame;
static const uint64* g_pRenderRingBaseAndSize;
IMaterialSystem *g_pMaterialSystem = nullptr;

//-----------------------------------------------------------------------------
// Purpose: the TFO data tables ship only in the TFO .pkg fileset, which this
//          game does not mount, and a table file that fails to open is a fatal
//          error. Leaving the reader closed makes the caller see a table with
//          no rows. The engine's copy of this reader is removed by
//          'r1delta.wpatch'; this removes the material system's copy.
//-----------------------------------------------------------------------------
DECLARE_HOOK(MaterialSystem_DataCsvReaderOpen, "materialsystem_dx11.dll + 0x58340 : 48 89 5C 24 08 57 48 83 EC 30 48 8B D9",
	[](auto& /*hook*/, void* /*thisptr*/, void* /*pFileSystem*/) -> unsigned char
{
	return false;
});

ON_DLL_LOAD("materialsystem_dx11.dll", VMaterialSystemBindings, [](CModule&)
{
	g_pMaterialSystem = Module_CheckedRVA(g_MaterialSystemDll, 0x96220, "48 8D 05 59 C4 20 00 C3").ResolveRelativeAddress(3, 7).RCast<CMaterialSystem*>();
	LogVarAdr("g_pMaterialSystem", g_pMaterialSystem);
	g_pRenderThreadWorkerCheck = Module_CheckedRVA(g_MaterialSystemDll, 0xBEC2F, "74 37 48 8D 15 ?? ?? ?? ?? 8D 4B FF");
	LogVarAdr("g_pRenderThreadWorkerCheck", g_pRenderThreadWorkerCheck);
});


ON_DLL_LOAD_RELIESON("materialsystem_dx11.dll", VMaterialSystemPatches, VMaterialSystemBindings, [](CModule&)
{
	// The engine's end-of-frame render sync (engine.dll+0xD5720) sleeps
	// the main thread in WT_DoStuffOrSleepUntil until a call it queued to
	// the render thread advances a counter. Only worker-thread code wakes
	// such sleepers, and the render thread loop
	// (materialsystem_dx11.dll+0xBEB50) runs that code only while the
	// 'rt_worker' convar is set. At its default of 0 the main thread can
	// sleep forever on a condition that is already true. The 'jz' that
	// skips the worker path is removed, so the loop always takes it.
	g_pRenderThreadWorkerCheck.Patch({ 0x66, 0x90 }); // 2-byte nop
});

int64 CMaterialSystem::OnLevelShutdown(CMaterialSystem* thisptr)
{
	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::LevelShutdownBegin, reinterpret_cast<uintp>(thisptr));
	const int64 nResult = CMaterialSystem__OnLevelShutdown(thisptr);
	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::LevelShutdownEnd, reinterpret_cast<uintp>(thisptr));
	ShaderPacks_OnLevelShutdown();
	return nResult;
}

// Source OnLevelShutdown: primary material-system slot 89.
DECLARE_HOOK(VGraphicsFlightRecorder_CMaterialSystem__CallLevelShutdownCallbacks_Hook, "materialsystem_dx11.dll + 0x99870 : 48 89 74 24 10 57 48 83 EC 20 48 63 B9 68 09 00 00 48 8B F1", &CMaterialSystem__OnLevelShutdown, static_cast<int64 (*)(CMaterialSystem*)>(&CMaterialSystem::OnLevelShutdown), [] { return !IsDedicated(); });

// RegisterModelMaterials (+0x9D290) keeps a copy of each model instance's
// material list in a std::map<uint64, { IMaterial**, int }> at
// CMaterialSystem+0x18; UnregisterModelMaterials (+0x9D2E0) frees it. The
// lists hold no references: a material deleted while its list is still
// registered stays in it. RecomputeAllStateSnapshots (+0x9CFE0) walks the
// lists with a dynamic_cast to IMaterialInternal, which throws
// std::__non_rtti_object ("Access violation - no RTTI data!") on a deleted
// one and stops the game. R1Delta's shader packs reload the materials at
// level boundaries (ReloadMaterials, whose restore callbacks recompute the
// snapshots), right where such lists are left behind.
constexpr ptrdiff_t MATERIALSYSTEM_MODEL_MATERIALS_OFFSET = 0x18;

struct ModelMaterialsNode_t
{
	ModelMaterialsNode_t* m_pLeft;
	ModelMaterialsNode_t* m_pParent;
	ModelMaterialsNode_t* m_pRight;
	char m_nColor;
	bool m_bIsNil;
	uint64 m_nModelKey;
	IMaterial** m_ppMaterials;
	int m_nCount;
};
static_assert(offsetof(ModelMaterialsNode_t, m_bIsNil) == 0x19);
static_assert(offsetof(ModelMaterialsNode_t, m_nModelKey) == 0x20);
static_assert(offsetof(ModelMaterialsNode_t, m_ppMaterials) == 0x28);
static_assert(offsetof(ModelMaterialsNode_t, m_nCount) == 0x30);

//-----------------------------------------------------------------------------
// Purpose: clears the registered model material entries that are no longer
//          materials of the material dictionary; the snapshot pass skips
//          null entries
// Output : number of entries cleared
//-----------------------------------------------------------------------------
static int MaterialSystem_ClearDeletedModelMaterials(CMaterialSystem* const thisptr)
{
	const IMaterialSystem* const pMaterials = thisptr;
	std::vector<const IMaterial*> liveMaterials;
	for (MaterialHandle_t h = pMaterials->FirstMaterial(); h != pMaterials->InvalidMaterial(); h = pMaterials->NextMaterial(h))
		liveMaterials.push_back(pMaterials->GetMaterial(h));
	std::sort(liveMaterials.begin(), liveMaterials.end());

	const ModelMaterialsNode_t* const pHead = *reinterpret_cast<ModelMaterialsNode_t* const*>(
		reinterpret_cast<const uint8*>(thisptr) + MATERIALSYSTEM_MODEL_MATERIALS_OFFSET);

	int nCleared = 0;
	// In-order walk of the tree (the head is the nil sentinel; its left is the first node).
	for (const ModelMaterialsNode_t* pNode = pHead->m_pLeft; pNode != pHead;)
	{
		for (int i = 0; i < pNode->m_nCount; i++)
		{
			IMaterial*& pMaterial = pNode->m_ppMaterials[i];
			if (pMaterial && !std::binary_search(liveMaterials.begin(), liveMaterials.end(), pMaterial))
			{
				pMaterial = nullptr;
				nCleared++;
			}
		}

		if (!pNode->m_pRight->m_bIsNil)
		{
			pNode = pNode->m_pRight;
			while (!pNode->m_pLeft->m_bIsNil)
				pNode = pNode->m_pLeft;
		}
		else
		{
			const ModelMaterialsNode_t* pParent = pNode->m_pParent;
			while (!pParent->m_bIsNil && pNode == pParent->m_pRight)
			{
				pNode = pParent;
				pParent = pNode->m_pParent;
			}
			pNode = pParent;
		}
	}

	return nCleared;
}

DECLARE_HOOK(CMaterialSystem_RecomputeAllStateSnapshots, "materialsystem_dx11.dll + 0x9CFE0 : 40 55 56 57 41 56 41 57 48 83 EC 40 48 C7 44 24 30 FE FF FF FF",
	[](auto& hook, CMaterialSystem* thisptr) -> void
{
	// Taken by the native pass too, after it queues its render thread work;
	// released before it so that work never waits on this thread.
	IMaterialSystem* const pMaterials = thisptr;
	_RTL_CRITICAL_SECTION* const pReloadMutex = *pMaterials->GetMaterialReloadMutex();
	EnterCriticalSection(pReloadMutex);
	const int nCleared = MaterialSystem_ClearDeletedModelMaterials(thisptr);
	LeaveCriticalSection(pReloadMutex);

	if (nCleared > 0)
		Warning(eDLL_T::MS, "RecomputeAllStateSnapshots: skipped %d deleted materials of registered model material lists\n", nCleared);

	hook.Original(thisptr);
}, [] { return !IsDedicated(); });

// The ring is 32 MiB allocated by +0xBE9C0 (base and size at +0x1CCBC0).
// Allocations (+0xBF040, +0xBF090, +0xBF0D0) advance a 32-bit write counter
// (+0x3A28F0) and wrap with the mask 0x1FFFFFF; nothing stops the writer from
// passing data the render thread has not consumed yet. At the end of each frame
// +0x9F440 stores the counter for that frame (+0x3A28F8[frame & 63]),
// increments the frame number (+0x3A28F4) and retires the frame through
// +0xBF160, which the render thread runs when it reaches that point of the
// queue: the counter of the newest fully retired frame goes to +0x3A28EC (the
// engine writes it and never reads it) and the next frame to retire to +0x3A28E8.

constexpr size_t RENDER_RING_SIZE_INDEX = 1; // Base and size are two qwords.

//-----------------------------------------------------------------------------
// Purpose: at the end of a frame, before it is queued for retirement, records
//          the bytes written since the newest frame the render thread has
//          finished, and how many frames it is behind
//-----------------------------------------------------------------------------
int64 CMaterialSystem::EndFrame(CMaterialSystem* thisptr)
{
	const uint64 nRingBytes = g_pRenderRingBaseAndSize[RENDER_RING_SIZE_INDEX];

	// Before the first frame is retired the retired counter is still its initial 0.
	if (nRingBytes && *g_pRenderRingNextRetireFrame != 0)
	{
		// Both counters only grow (mod 2^32); the difference is what is in flight.
		const uint32 nInFlight = *g_pRenderRingWriteCounter - *g_pRenderRingRetiredCounter;
		const uint32 nFramesBehind = *g_pRenderRingFrame - *g_pRenderRingNextRetireFrame;

		LimitStats_Record(LimitStat_t::RENDER_RING_IN_FLIGHT, nInFlight, static_cast<int64>(nRingBytes), static_cast<int>(nFramesBehind));
		LimitStats_Record(LimitStat_t::RENDER_RING_FRAMES_BEHIND, nFramesBehind, 0, 0);
	}

	return v_CMaterialSystem__EndFrame(thisptr);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("materialsystem_dx11.dll", VLimitStatsRenderRingBindings, [](CModule&)
{
	// +0xBF093 mov ecx, [counter] (allocator +0xBF090)
	g_pRenderRingWriteCounter = Module_CheckedRVA(g_MaterialSystemDll, 0xBF093, "8B 0D 57 38 2E 00").ResolveRelativeAddress(2, 6).RCast<const uint32*>();
	// +0x9F472 mov eax, [frame] (+0x9F440)
	g_pRenderRingFrame = Module_CheckedRVA(g_MaterialSystemDll, 0x9F472, "8B 05 7C 34 30 00").ResolveRelativeAddress(2, 6).RCast<const uint32*>();
	// +0xBF212 mov [retired counter], eax (+0xBF160)
	g_pRenderRingRetiredCounter = Module_CheckedRVA(g_MaterialSystemDll, 0xBF212, "89 05 D4 36 2E 00").ResolveRelativeAddress(2, 6).RCast<const uint32*>();
	// +0xBF1BF mov eax, [next frame to retire] (+0xBF160)
	g_pRenderRingNextRetireFrame = Module_CheckedRVA(g_MaterialSystemDll, 0xBF1BF, "8B 05 23 37 2E 00").ResolveRelativeAddress(2, 6).RCast<const uint32*>();
	// +0xBE9E0 mov [base], rax (+0xBE9C0)
	g_pRenderRingBaseAndSize = Module_CheckedRVA(g_MaterialSystemDll, 0xBE9E0, "48 89 05 D9 E1 10 00").ResolveRelativeAddress(3, 7).RCast<const uint64*>();
	LogVarAdr("g_pRenderRingWriteCounter", g_pRenderRingWriteCounter);
	LogVarAdr("g_pRenderRingFrame", g_pRenderRingFrame);
	LogVarAdr("g_pRenderRingRetiredCounter", g_pRenderRingRetiredCounter);
	LogVarAdr("g_pRenderRingNextRetireFrame", g_pRenderRingNextRetireFrame);
	LogVarAdr("g_pRenderRingBaseAndSize", g_pRenderRingBaseAndSize);
});

DECLARE_HOOK(VLimitStatsRenderRing_CMaterialSystem__EndFrame, "materialsystem_dx11.dll + 0x9F440 : 48 89 5C 24 08 57 48 83 EC 20 8B 15 ?? ?? ?? ?? 48 8B F9", &v_CMaterialSystem__EndFrame, static_cast<int64 (*)(CMaterialSystem*)>(&CMaterialSystem::EndFrame), [] { return LimitStats_Enabled(); });

// Converted R2 material/texture bytes, cache and prefetch owned by the material system.
namespace
{
namespace R2MaterialNames
{
inline constexpr std::string_view kWorldMaterialNamespace = "r2w/";
inline constexpr std::string_view kModelMaterialNamespace = "r2m/";
inline constexpr std::string_view kTextureNamespace = "r2t/";
inline constexpr std::string_view kSyntheticTexturePrefix = "r2tex/";

//-----------------------------------------------------------------------------
// Purpose: if svAssetName (a material name without "materials/" and extension)
//          is in the world namespace, stores the R2 name behind it
//-----------------------------------------------------------------------------
inline bool StripWorldMaterialNamespace(std::string_view svAssetName, std::string_view& svSource)
{
	if (svAssetName.size() <= kWorldMaterialNamespace.size()
		|| svAssetName.compare(0, kWorldMaterialNamespace.size(), kWorldMaterialNamespace) != 0)
		return false;
	svSource = svAssetName.substr(kWorldMaterialNamespace.size());
	return true;
}

inline bool IsModelMaterialName(std::string_view svAssetName)
{
	return svAssetName.size() > kModelMaterialNamespace.size()
		&& svAssetName.compare(0, kModelMaterialNamespace.size(), kModelMaterialNamespace) == 0;
}

//-----------------------------------------------------------------------------
// Purpose: the R2 material behind a model (r2m/) or world (r2w/) name, or the
//          name itself
//-----------------------------------------------------------------------------
inline std::string_view MaterialSourceName(std::string_view svAssetName)
{
	std::string_view svSource;
	if (StripWorldMaterialNamespace(svAssetName, svSource))
		return svSource;
	if (IsModelMaterialName(svAssetName))
		return svAssetName.substr(kModelMaterialNamespace.size());
	return svAssetName;
}

//-----------------------------------------------------------------------------
// Purpose: if svAssetName (a texture name without "materials/" and ".vtf") is
//          in the texture namespace, stores the R2 texture name behind it
//-----------------------------------------------------------------------------
inline bool StripTextureNamespace(std::string_view svAssetName, std::string_view& svSource)
{
	if (svAssetName.size() <= kTextureNamespace.size()
		|| svAssetName.compare(0, kTextureNamespace.size(), kTextureNamespace) != 0)
		return false;
	svSource = svAssetName.substr(kTextureNamespace.size());
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the name the engine is told for a source texture of a converted
//          VMT: r2tex's synthetic textures keep theirs, every other texture
//          moves into the texture namespace
//-----------------------------------------------------------------------------
inline std::string NamespacedTextureName(std::string_view svTextureName)
{
	if (svTextureName.compare(0, kSyntheticTexturePrefix.size(), kSyntheticTexturePrefix) == 0)
		return std::string(svTextureName);
	std::string svName(kTextureNamespace);
	svName.append(svTextureName);
	return svName;
}

//-----------------------------------------------------------------------------
// Purpose: moves one texture of a converted VMT into the texture namespace:
//          every quoted occurrence of its name (r2tex writes it lower case with
//          backslashes) is replaced. Returns the number of replacements.
//-----------------------------------------------------------------------------
inline size_t NamespaceVmtTexture(std::string& svVmt, std::string_view svTextureName)
{
	if (svTextureName.empty() || svTextureName.compare(0, kSyntheticTexturePrefix.size(), kSyntheticTexturePrefix) == 0)
		return 0;
	std::string svPlain(svTextureName);
	std::string svRenamed(kTextureNamespace);
	svRenamed.append(svTextureName);
	for (char& c : svPlain)
		if (c == '/')
			c = '\\';
	for (char& c : svRenamed)
		if (c == '/')
			c = '\\';
	const std::string svNeedle = "\"" + svPlain + "\"";
	const std::string svReplacement = "\"" + svRenamed + "\"";
	size_t nCount = 0;
	for (size_t nAt = svVmt.find(svNeedle); nAt != std::string::npos; nAt = svVmt.find(svNeedle, nAt + svReplacement.size()))
	{
		svVmt.replace(nAt, svNeedle.size(), svReplacement);
		++nCount;
	}
	return nCount;
}

//-----------------------------------------------------------------------------
// Purpose: what a world material the R2 packages do not carry resolves to: a
//          patch including the same name outside the namespace, so whatever R1
//          has under that name (debug/debugempty, world/dev/...) still answers
//-----------------------------------------------------------------------------
inline std::string WorldMaterialFallbackVmt(std::string_view svSource)
{
	std::string svVmt = "\"patch\"\r\n{\r\n\t\"include\"\t\t\"materials/";
	svVmt.append(svSource);
	svVmt.append(".vmt\"\r\n}\r\n");
	return svVmt;
}

//-----------------------------------------------------------------------------
// Purpose: a converted model is drawn by studiorender, which crashes with a
//          world shader; the model namespace forces VertexLitGeneric
//-----------------------------------------------------------------------------
inline void ForceModelShader(std::string& svVmt)
{
	static constexpr std::string_view svWorld = "\"LightmappedGeneric\"";
	const size_t nAt = svVmt.find(svWorld);
	if (nAt != std::string::npos && svVmt.find('{') > nAt)
		svVmt.replace(nAt, svWorld.size(), "\"VertexLitGeneric\"");
}
} // namespace R2MaterialNames

// Bump when the material loader's use of r2tex changes the files it writes. 2: layer masks carry the R2 layer blend ramp. 3 (withdrawn): layer-2
// env constants. 4: the mp_homestead river (water body and tint, foam fade by opacity map). 5: the river's env gain marker
// ($envmapSharpnessBias -300, read by the uber shaders) replaces the F0 x4 carrier suffix. 6: BC7 passthrough (VTF format 67;
// the directory also carries R2MATERIAL_BC7_CACHE_TAG while it is on).
// 7: native VMTs by default; opt-in packed carriers have a separate request/cache key.
constexpr char R2MATERIAL_CACHE_REVISION[] = "7";
constexpr char R2MATERIAL_BC7_CACHE_TAG[] = "-bc7";
constexpr uint64 R2MATERIAL_DEFAULT_MEMORY_MB = 1536;
constexpr unsigned int R2MATERIAL_MAX_WORKERS = 6;
constexpr size_t R2MATERIAL_MAX_FAILURE_LOGS = 200;
// A cold index build takes tens of seconds; a read waits at most this long.
constexpr std::chrono::minutes R2MATERIAL_INDEX_WAIT{ 5 };

static ConVar r2port_tex_cache_mb("r2port_tex_cache_mb", "4096", FCVAR_NONE, "Decoded Titanfall 2 texture package data retained in memory (MiB)");

struct R2MaterialPending_t
{
	std::condition_variable m_Ready;
	bool m_bDone = false;
	FileBytes_t m_pData;
};

struct R2MaterialRequest_t
{
	std::string m_svPath;
	bool m_bPacked;
};

enum class R2MaterialState_t { Cold, Opening, Ready, Failed };

struct R2MaterialCacheEntry_t
{
	FileBytes_t m_pData;
	std::list<std::string>::iterator m_LruPosition;
};

struct R2MaterialFadeMask_t
{
	float m_flRamp = 0.0f;
	uint32 m_nWidth = 0, m_nHeight = 0;
	std::vector<uint8> m_vecMask;
};

static bool R2Material_CopyFade(const R2MaterialFadeMask_t* pFade, float& flRamp, std::vector<uint8>& vecMask, uint32& nWidth, uint32& nHeight);
static std::string R2Material_ConvertedWorldName(const std::string& svSource);
static std::string R2Material_PakFingerprint(const std::filesystem::path& pakDir);
static bool R2Material_Bc7PassthroughActive();
static void R2Material_StartIndex();
static void R2Material_OpenIndex();
static bool R2Material_WaitForIndex();
static void R2Material_StartWorkers();
static bool R2Material_PackedMaterialsActive();
static std::string R2Material_MaterialCacheKey(const std::string& svPath, const bool bPacked);
static size_t R2Material_Queue(const std::vector<std::string>& vecPaths, const bool bPacked);
static void R2Material_WorkerLoop();
static std::filesystem::path R2Material_CacheFile(const std::string& svPath);
static FileBytes_t R2Material_GetOrConvert(const std::string& svPath, const bool bPacked);
static FileBytes_t R2Material_LoadCached(const std::string& svPath, const bool bMaterial, std::vector<std::string>& vecDependencies);
static void R2Material_StoreCached(const std::string& svPath, const FileBytes_t& pData, const std::vector<std::string>* pDependencies);
static void R2Material_LogFailure(const std::string& svPath, const std::string& svError);
static FileBytes_t R2Material_Convert(const std::string& svPath, const std::string& svCacheKey, const bool bMaterial,
	const bool bPacked, std::vector<std::string>& vecDependencies);
static void R2Material_Insert(const std::string& svPath, const FileBytes_t& pData);
static uint64 R2Material_MemoryLimit();
static bool R2Material_IsConvertedPath(std::string_view svPath);

static std::atomic<R2MaterialState_t> s_eR2MaterialState{ R2MaterialState_t::Cold };
static std::string s_svR2MaterialFailure; // guarded by s_R2MaterialMutex; set when the index fails to open
static std::condition_variable s_R2MaterialStateChanged;
static std::atomic<bool> s_bR2MaterialIndexTimeoutLogged{ false };
static std::filesystem::path s_R2MaterialConvertedRoot;
static bool s_bR2MaterialBc7Passthrough = false; // set by R2Material_OpenIndex before the index is published (s_eR2MaterialState release store)
static unsigned int s_nR2MaterialWorkers = 0;

static std::mutex s_R2MaterialMutex;
static std::condition_variable s_R2MaterialWorkAvailable;
static std::deque<R2MaterialRequest_t> s_R2MaterialQueue;
static std::unordered_set<std::string> s_R2MaterialQueued;
static std::unordered_set<std::string> s_R2MaterialUiPaths;
static std::unordered_map<std::string, std::shared_ptr<R2MaterialPending_t>> s_R2MaterialPending;
static std::unordered_map<std::string, R2MaterialCacheEntry_t> s_R2MaterialCache;
static std::list<std::string> s_R2MaterialLru;
static uint64 s_nR2MaterialCachedBytes = 0;
static const uint64 s_nR2MaterialMemoryLimit = R2Material_MemoryLimit();

static std::atomic<uint64> s_nR2MaterialIndexMs{ 0 };
static std::atomic<uint64> s_nR2MaterialReads{ 0 };
static std::atomic<uint64> s_nR2MaterialMisses{ 0 };
static std::atomic<uint64> s_nR2MaterialConversions{ 0 };
static std::atomic<uint64> s_nR2MaterialConversionUs{ 0 };
static std::atomic<uint64> s_nR2MaterialFailures{ 0 };
static std::atomic<uint64> s_nR2MaterialDiskHits{ 0 };
static std::atomic<uint64> s_nR2MaterialDiskStores{ 0 };
static std::mutex s_R2MaterialFadeMutex;
static std::unordered_map<std::string, std::shared_ptr<R2MaterialFadeMask_t>> s_R2MaterialFadeMasks;

bool R2Material_IsConvertedPath(const std::string_view svPath)
{
	constexpr std::string_view svMaterials = "materials/";
	if (svPath.size() <= svMaterials.size() + 4 || svPath.compare(0, svMaterials.size(), svMaterials) != 0)
		return false;

	const std::string_view svExtension = svPath.substr(svPath.size() - 4);
	if (svExtension != ".vmt" && svExtension != ".vtf")
		return false;

	const std::string_view svAsset = svPath.substr(svMaterials.size());
	for (const std::string_view& svNamespace : { R2MaterialNames::kWorldMaterialNamespace, R2MaterialNames::kModelMaterialNamespace,
		R2MaterialNames::kTextureNamespace, R2MaterialNames::kSyntheticTexturePrefix })
	{
		if (svAsset.compare(0, svNamespace.size(), svNamespace) == 0)
			return true;
	}

	std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
	return s_R2MaterialUiPaths.count(std::string(svPath)) != 0;
}

bool R2Material_CopyFade(const R2MaterialFadeMask_t* pFade, float& flRamp, std::vector<uint8>& vecMask, uint32& nWidth, uint32& nHeight)
{
	if (!pFade)
		return false;
	flRamp = pFade->m_flRamp;
	vecMask = pFade->m_vecMask;
	nWidth = pFade->m_nWidth;
	nHeight = pFade->m_nHeight;
	return true;
}

// The texdata name the converted BSP carries for a name of the R2 source
// BSP (bspdown rule 25): lowercase, '/', behind r2w/ except under tools/.
std::string R2Material_ConvertedWorldName(const std::string& svSource)
{
	std::string svName(svSource);
	for (char& c : svName)
		c = c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));

	if (svName.compare(0, 6, "tools/") == 0 || svName.compare(0, R2MaterialNames::kWorldMaterialNamespace.size(), R2MaterialNames::kWorldMaterialNamespace) == 0)
		return svName;
	return std::string(R2MaterialNames::kWorldMaterialNamespace) + svName;
}

// "<install>|<pak name>|<size>|<time>..." of every rpak, hashed.
std::string R2Material_PakFingerprint(const std::filesystem::path& pakDir)
{
	std::vector<std::string> vecPaks;
	std::error_code error;
	for (std::filesystem::directory_iterator it(pakDir, error), end; !error && it != end; it.increment(error))
	{
		std::string svExtension = it->path().extension().string();
		for (char& c : svExtension)
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		if (svExtension == ".rpak")
			vecPaks.push_back(R2Cache_FileSignature(it->path()));
	}
	if (vecPaks.empty())
		return {};

	std::sort(vecPaks.begin(), vecPaks.end());
	std::string svKey = VPK_PathToString(pakDir) + '\n';
	for (const std::string& svPak : vecPaks)
		svKey += svPak + '\n';
	return R2Cache_HexDigest(R2Cache_Sha256(svKey.data(), svKey.size()));
}

// R2PORT_BC7=0 turns the passthrough off; otherwise it is on when the material system can take it. Decided once per
// session, before the converted directory is named, so a directory never holds both kinds of texture.
bool R2Material_Bc7PassthroughActive()
{
	char szValue[8] = {};
	if (GetEnvironmentVariableA("R2PORT_BC7", szValue, sizeof(szValue)) && szValue[0] == '0')
	{
		Msg(eDLL_T::MS, "R2 textures: BC7 passthrough off (R2PORT_BC7=0), BC7 is decoded to RGBA8\n");
		return false;
	}

	const char* pszReason = nullptr;
	if (!ShaderAPI_IsBc7SrgbUsable(&pszReason))
	{
		Msg(eDLL_T::MS, "R2 textures: BC7 passthrough unavailable (%s), BC7 is decoded to RGBA8\n", pszReason);
		return false;
	}

	Msg(eDLL_T::MS, "R2 textures: BC7 passthrough on (VTF format 67, sRGB BC7 patched in the material system)\n");
	return true;
}

void R2Material_StartIndex()
{
	R2MaterialState_t eExpected = R2MaterialState_t::Cold;
	if (!s_eR2MaterialState.compare_exchange_strong(eExpected, R2MaterialState_t::Opening))
		return;

	std::thread([]() { R2Material_OpenIndex(); }).detach();
}

void R2Material_OpenIndex()
{
	const auto started = std::chrono::steady_clock::now();
	const std::filesystem::path r2Dir = R2Install_GetRoot() / "r2";
	const std::string svFingerprint = R2Material_PakFingerprint(r2Dir / "paks" / "Win64");

	s_bR2MaterialBc7Passthrough = R2Material_Bc7PassthroughActive();

	std::string svError;
	bool bOpened = false;
	bool bCacheHit = false;
	std::filesystem::path indexDir;

	if (svFingerprint.empty())
	{
		svError = "the RPak inventory could not be read";
	}
	else
	{
		// The index lives in the disk cache; with the cache off it is rebuilt
		// in a temporary directory every session.
		const std::filesystem::path& root = R2Cache_GetRoot();
		std::error_code error;
		indexDir = (root.empty() ? std::filesystem::temp_directory_path(error) / "r1delta_r2tex" : root / "r2tex") / svFingerprint;
		std::filesystem::create_directories(indexDir, error);

		if (!root.empty())
		{
			// Source conversion options are process-wide. Optional packed-carrier
			// VMTs are partitioned again per request, not decided by an environment preset.
			s_R2MaterialConvertedRoot = root / "materials" / (std::string(R2MATERIAL_CACHE_REVISION) + "-" + R2Cache_GetBuildKey() + "-" + svFingerprint.substr(0, 16) +
				r2tex::EnvCacheTag() + (s_bR2MaterialBc7Passthrough ? R2MATERIAL_BC7_CACHE_TAG : ""));
			R2Cache_RemoveStale(root / "materials", s_R2MaterialConvertedRoot.filename().string());
		}

		rtech::SetFamilyCacheLimitMiB(static_cast<uint32>((std::max)(r2port_tex_cache_mb.GetInt(), 0)));
		try
		{
			bOpened = rtech::Open(r2Dir, indexDir, &svError, &bCacheHit, {});
		}
		catch (const std::exception& e)
		{
			svError = e.what();
		}
	}

	s_nR2MaterialIndexMs.store(static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
	if (bOpened)
	{
		Msg(eDLL_T::MS, "R2 texture index ready install=%s index=%s source=%s time=%llu ms family-cache=%d MiB\n",
			VPK_PathToString(r2Dir).c_str(), VPK_PathToString(indexDir).c_str(), bCacheHit ? "warm" : "built",
			static_cast<unsigned long long>(s_nR2MaterialIndexMs.load()), r2port_tex_cache_mb.GetInt());

		const std::vector<std::string> vecProblems = rtech::IndexProblems();
		if (!vecProblems.empty())
			Warning(eDLL_T::MS, "R2 textures: %zu texture packs could not be read (first: %s); their textures are missing\n",
				vecProblems.size(), vecProblems.front().c_str());

		R2Material_StartWorkers();
	}
	else
	{
		Warning(eDLL_T::MS, "R2 textures unavailable: %s. Verify the Titanfall 2 files and restart the game.\n",
			svError.empty() ? "index initialization failed" : svError.c_str());
	}

	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		s_svR2MaterialFailure = bOpened ? std::string() : "The Titanfall 2 texture files cannot be read: " + (svError.empty() ? std::string("index initialization failed") : svError)
			+ ". Verify that Titanfall 2 is installed correctly (Steam: Verify integrity of game files, EA app: Repair).";
		s_eR2MaterialState.store(bOpened ? R2MaterialState_t::Ready : R2MaterialState_t::Failed);
	}
	s_R2MaterialStateChanged.notify_all();
}

bool R2Material_WaitForIndex()
{
	R2Material_StartIndex();
	if (s_eR2MaterialState.load() == R2MaterialState_t::Opening)
	{
		std::unique_lock<std::mutex> lock(s_R2MaterialMutex);
		if (!s_R2MaterialStateChanged.wait_for(lock, R2MATERIAL_INDEX_WAIT, []() { return s_eR2MaterialState.load() != R2MaterialState_t::Opening; }))
		{
			if (!s_bR2MaterialIndexTimeoutLogged.exchange(true))
				Warning(eDLL_T::MS, "R2 textures: the texture index was not ready after 5 minutes; textures of this map are missing\n");
			return false;
		}
	}
	return s_eR2MaterialState.load() == R2MaterialState_t::Ready;
}

void R2Material_StartWorkers()
{
	unsigned int nWorkers = (std::max)(std::thread::hardware_concurrency(), 2u) - 1;
	nWorkers = (std::min)(nWorkers, R2MATERIAL_MAX_WORKERS);

	char szWorkers[16] = {};
	if (GetEnvironmentVariableA("R2PORT_CONV_WORKERS", szWorkers, sizeof(szWorkers)))
		nWorkers = static_cast<unsigned int>(std::clamp(atoi(szWorkers), 1, 32));

	s_nR2MaterialWorkers = nWorkers;
	for (unsigned int i = 0; i < nWorkers; ++i)
	{
		std::thread([]()
		{
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
			R2Material_WorkerLoop();
		}).detach();
	}
}

bool R2Material_PackedMaterialsActive()
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	return pPack && pPack->bWorld && pPack->bPackedMaterials;
}

std::string R2Material_MaterialCacheKey(const std::string& svPath, const bool bPacked)
{
	return bPacked && svPath.ends_with(".vmt") ? "packed5/" + svPath : svPath;
}

// Queues material paths not queued or converted yet (tools/ and other
// R1 names of a BSP are left to R1); returns how many.
size_t R2Material_Queue(const std::vector<std::string>& vecPaths, const bool bPacked)
{
	std::vector<const std::string*> vecOwn;
	for (const std::string& svPath : vecPaths)
	{
		if (R2Material_IsConvertedPath(svPath))
			vecOwn.push_back(&svPath);
	}

	size_t nQueued = 0;
	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		for (const std::string* pPath : vecOwn)
		{
			const std::string& svPath = *pPath;
			const std::string svCacheKey = R2Material_MaterialCacheKey(svPath, bPacked);
			if (s_R2MaterialCache.count(svCacheKey) || !s_R2MaterialQueued.insert(svCacheKey).second)
				continue;
			s_R2MaterialQueue.push_back({ svPath, bPacked && svPath.ends_with(".vmt") });
			++nQueued;
		}
	}
	if (nQueued)
		s_R2MaterialWorkAvailable.notify_all();
	return nQueued;
}

void R2Material_WorkerLoop()
{
	for (;;)
	{
		R2MaterialRequest_t request;
		{
			std::unique_lock<std::mutex> lock(s_R2MaterialMutex);
			s_R2MaterialWorkAvailable.wait(lock, []() { return !s_R2MaterialQueue.empty(); });
			request = std::move(s_R2MaterialQueue.front());
			s_R2MaterialQueue.pop_front();
		}
		R2Material_GetOrConvert(request.m_svPath, request.m_bPacked);
	}
}

std::filesystem::path R2Material_CacheFile(const std::string& svPath)
{
	return s_R2MaterialConvertedRoot.empty() ? std::filesystem::path() : s_R2MaterialConvertedRoot / (svPath + ".r2cz");
}

//-------------------------------------------------------------------------
// Purpose: memory, then disk, then conversion; one conversion per path
//-------------------------------------------------------------------------
FileBytes_t R2Material_GetOrConvert(const std::string& svPath, const bool bPacked)
{
	// The read/queue captured selection before dispatch. Finishing work for
	// an old level never publishes packed bytes under a native request key.
	const bool bMaterial = svPath.ends_with(".vmt");
	const std::string svCacheKey = R2Material_MaterialCacheKey(svPath, bPacked);
	std::shared_ptr<R2MaterialPending_t> pPending;
	{
		std::unique_lock<std::mutex> lock(s_R2MaterialMutex);
		const auto cached = s_R2MaterialCache.find(svCacheKey);
		if (cached != s_R2MaterialCache.end())
		{
			s_R2MaterialLru.splice(s_R2MaterialLru.end(), s_R2MaterialLru, cached->second.m_LruPosition);
			return cached->second.m_pData;
		}

		const auto pending = s_R2MaterialPending.find(svCacheKey);
		if (pending != s_R2MaterialPending.end())
		{
			const std::shared_ptr<R2MaterialPending_t> pOther = pending->second;
			pOther->m_Ready.wait(lock, [&]() { return pOther->m_bDone; });
			return pOther->m_pData;
		}

		pPending = std::make_shared<R2MaterialPending_t>();
		s_R2MaterialPending.emplace(svCacheKey, pPending);
	}

	std::vector<std::string> vecDependencies;
	FileBytes_t pData = R2Material_LoadCached(svCacheKey, bMaterial, vecDependencies);
	if (!pData)
		pData = R2Material_Convert(svPath, svCacheKey, bMaterial, bPacked, vecDependencies);

	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		if (pData)
			R2Material_Insert(svCacheKey, pData);
		pPending->m_pData = pData;
		pPending->m_bDone = true;
		s_R2MaterialPending.erase(svCacheKey);
	}
	pPending->m_Ready.notify_all();

	// The engine reads a material's textures right after the VMT.
	if (!vecDependencies.empty())
		R2Material_Queue(vecDependencies, bPacked);
	return pData;
}

// VMT cache entries: u32 VMT length, VMT text, then one texture path per line.
FileBytes_t R2Material_LoadCached(const std::string& svPath, const bool bMaterial, std::vector<std::string>& vecDependencies)
{
	std::vector<uint8> vecFile;
	if (!R2Cache_Load(R2Material_CacheFile(svPath), vecFile))
		return nullptr;

	s_nR2MaterialDiskHits.fetch_add(1, std::memory_order_relaxed);
	if (!bMaterial)
		return std::make_shared<const std::vector<uint8>>(std::move(vecFile));

	uint32 nVmtLength;
	if (vecFile.size() < sizeof(nVmtLength))
		return nullptr;
	memcpy(&nVmtLength, vecFile.data(), sizeof(nVmtLength));
	if (nVmtLength > vecFile.size() - sizeof(nVmtLength))
		return nullptr;

	const char* const pszDeps = reinterpret_cast<const char*>(vecFile.data()) + sizeof(nVmtLength) + nVmtLength;
	const std::string_view svDeps(pszDeps, vecFile.size() - sizeof(nVmtLength) - nVmtLength);
	for (size_t nAt = 0; nAt < svDeps.size();)
	{
		size_t nEnd = svDeps.find('\n', nAt);
		if (nEnd == std::string_view::npos)
			nEnd = svDeps.size();
		if (nEnd > nAt)
			vecDependencies.emplace_back(svDeps.substr(nAt, nEnd - nAt));
		nAt = nEnd + 1;
	}

	return std::make_shared<const std::vector<uint8>>(vecFile.begin() + sizeof(nVmtLength), vecFile.begin() + sizeof(nVmtLength) + nVmtLength);
}

void R2Material_StoreCached(const std::string& svPath, const FileBytes_t& pData, const std::vector<std::string>* pDependencies)
{
	const std::filesystem::path file = R2Material_CacheFile(svPath);
	if (file.empty())
		return;

	bool bStored;
	if (!pDependencies)
	{
		bStored = R2Cache_Store(file, pData->data(), pData->size());
	}
	else
	{
		std::vector<uint8> vecBlob(sizeof(uint32));
		const uint32 nVmtLength = static_cast<uint32>(pData->size());
		memcpy(vecBlob.data(), &nVmtLength, sizeof(nVmtLength));
		vecBlob.insert(vecBlob.end(), pData->begin(), pData->end());
		for (const std::string& svDependency : *pDependencies)
		{
			vecBlob.insert(vecBlob.end(), svDependency.begin(), svDependency.end());
			vecBlob.push_back('\n');
		}
		bStored = R2Cache_Store(file, vecBlob.data(), vecBlob.size());
	}

	if (bStored)
		s_nR2MaterialDiskStores.fetch_add(1, std::memory_order_relaxed);
}

void R2Material_LogFailure(const std::string& svPath, const std::string& svError)
{
	if (s_nR2MaterialFailures.fetch_add(1, std::memory_order_relaxed) < R2MATERIAL_MAX_FAILURE_LOGS)
		Msg(eDLL_T::MS, "R2 textures: conversion failed %s: %s\n", svPath.c_str(), svError.empty() ? "<no error string>" : svError.c_str());
}

FileBytes_t R2Material_Convert(const std::string& svPath, const std::string& svCacheKey, const bool bMaterial,
	const bool bPacked, std::vector<std::string>& vecDependencies)
{
	const auto started = std::chrono::steady_clock::now();
	// "materials/" ... ".vmt" / ".vtf"
	const std::string svAsset = svPath.substr(10, svPath.size() - 14);
	std::string svError;
	FileBytes_t pData;
	// Textures built from permanent mips only (missing starpak) must not be
	// persisted to the disk cache, so restoring the starpak restores full res.
	const uint64 nLowResBefore = r2tex::ThreadLowResConversions();

	try
	{
		if (bMaterial)
		{
			const bool bModel = R2MaterialNames::IsModelMaterialName(svAsset);
			std::string_view svWorldSource;
			const bool bWorld = !bModel && R2MaterialNames::StripWorldMaterialNamespace(svAsset, svWorldSource);
			const std::string svSource(R2MaterialNames::MaterialSourceName(svAsset));

			r2tex::Material material;
			r2tex::MaterialOptions options;
			options.forModel = bModel;
			options.uberPack = bPacked;
			if (!r2tex::ConvertMaterial(svSource, material, options, &svError) || material.vmt.empty())
			{
				if (!bWorld)
				{
					R2Material_LogFailure(svPath, svError);
					return nullptr;
				}

				// Not an R2 package material (debug/debugempty, map pack or R1
				// files): an include of the plain name answers it.
				const std::string svFallback = R2MaterialNames::WorldMaterialFallbackVmt(svSource);
				Msg(eDLL_T::FS, "R2 world material %s is not an R2 package material (%s); served as an include of materials/%s.vmt\n",
					svAsset.c_str(), svError.c_str(), svSource.c_str());
				pData = std::make_shared<const std::vector<uint8>>(svFallback.begin(), svFallback.end());
			}
			else
			{
				if (bModel)
					R2MaterialNames::ForceModelShader(material.vmt);
				for (const r2tex::TextureRef& texture : material.textures)
				{
					if (texture.name.empty())
						continue;
					R2MaterialNames::NamespaceVmtTexture(material.vmt, texture.name);
					vecDependencies.push_back("materials/" + R2MaterialNames::NamespacedTextureName(texture.name) + ".vtf");
				}
				pData = std::make_shared<const std::vector<uint8>>(material.vmt.begin(), material.vmt.end());
			}
		}
		else
		{
			std::string_view svTextureSource;
			const std::string svSource(R2MaterialNames::StripTextureNamespace(svAsset, svTextureSource) ? svTextureSource : std::string_view(svAsset));
			std::vector<uint8> vecVtf;
			r2tex::TextureOptions textureOptions;
			textureOptions.bc7Passthrough = s_bR2MaterialBc7Passthrough;
			if (!r2tex::ConvertTexture(svSource, vecVtf, textureOptions, &svError) || vecVtf.empty())
			{
				R2Material_LogFailure(svPath, svError);
				return nullptr;
			}
			pData = std::make_shared<const std::vector<uint8>>(std::move(vecVtf));
		}
	}
	catch (const std::exception& e)
	{
		R2Material_LogFailure(svPath, e.what());
		return nullptr;
	}

	const bool bLowResolution = r2tex::ThreadLowResConversions() != nLowResBefore;
	s_nR2MaterialConversions.fetch_add(1, std::memory_order_relaxed);
	s_nR2MaterialConversionUs.fetch_add(static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count()),
		std::memory_order_relaxed);
	if (!bLowResolution)
		R2Material_StoreCached(svCacheKey, pData, bMaterial ? &vecDependencies : nullptr);
	return pData;
}

// s_R2MaterialMutex held.
void R2Material_Insert(const std::string& svPath, const FileBytes_t& pData)
{
	if (s_R2MaterialCache.count(svPath))
		return;

	s_R2MaterialLru.push_back(svPath);
	s_R2MaterialCache.emplace(svPath, R2MaterialCacheEntry_t{ pData, std::prev(s_R2MaterialLru.end()) });
	s_nR2MaterialCachedBytes += pData->size();

	while (s_nR2MaterialCachedBytes > s_nR2MaterialMemoryLimit && s_R2MaterialLru.size() > 1)
	{
		const auto oldest = s_R2MaterialCache.find(s_R2MaterialLru.front());
		s_nR2MaterialCachedBytes -= oldest->second.m_pData->size();
		s_R2MaterialCache.erase(oldest);
		s_R2MaterialLru.pop_front();
	}
}

uint64 R2Material_MemoryLimit()
{
	char szValue[16] = {};
	uint64 nMegabytes = R2MATERIAL_DEFAULT_MEMORY_MB;
	if (GetEnvironmentVariableA("R2PORT_MEM_CACHE_MB", szValue, sizeof(szValue)))
		nMegabytes = strtoull(szValue, nullptr, 10);
	return nMegabytes << 20;
}

} // namespace

FileBytes_t CMaterialSystem::ReadR2File(const std::string_view svPath)
{
	if (R2Material_IsConvertedPath(svPath) && R2Material_WaitForIndex())
	{
		const std::string svName(svPath);
		FileBytes_t pData = R2Material_GetOrConvert(svName, svName.ends_with(".vmt") && R2Material_PackedMaterialsActive());
		s_nR2MaterialReads.fetch_add(1, std::memory_order_relaxed);
		if (pData)
			return pData;
		s_nR2MaterialMisses.fetch_add(1, std::memory_order_relaxed);
	}
	if (FileBytes_t pData = CParticleSystemMgr::ReadR2Material(svPath))
		return pData;
	if (FileBytes_t pData = MapOverview_ReadR2File(svPath))
		return pData;
	return CModelLoader::ReadR2MapMaterial(svPath);
}

void CMaterialSystem::AddR2UiTexture(const std::string& svPath)
{
	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		s_R2MaterialUiPaths.insert(svPath);
	}
	R2Material_Queue({ svPath }, false);
}

void CMaterialSystem::PrefetchR2Map(const std::string_view svMapName, const FileBytes_t& pBsp, const bool bFromSource)
{
	if (!pBsp)
		return;

	R2Material_StartIndex();
	std::thread([svMap = std::string(svMapName), pBsp, bFromSource]()
	{
		if (!R2Material_WaitForIndex())
			return;

		std::vector<std::string> vecNames;
		std::string svError;
		try
		{
			if (!rtech::bsp::ListMapMaterials(pBsp->data(), pBsp->size(), vecNames, &svError))
			{
				Warning(eDLL_T::FS, "R2 texture prefetch could not read the materials of %s: %s\n", svMap.c_str(), svError.c_str());
				return;
			}
		}
		catch (const std::exception& e)
		{
			Warning(eDLL_T::FS, "R2 texture prefetch could not read the materials of %s: %s\n", svMap.c_str(), e.what());
			return;
		}

		std::vector<std::string> vecPaths;
		vecPaths.reserve(vecNames.size() + 1);
		for (const std::string& svMaterial : vecNames)
			vecPaths.push_back("materials/" + (bFromSource ? R2Material_ConvertedWorldName(svMaterial) : svMaterial) + ".vmt");

		// The minimap image (materials/vgui/minimaps/<map>.vmt names it).
		const std::string svOverview = "materials/overviews/" + svMap + ".vtf";
		{
			std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
			s_R2MaterialUiPaths.insert(svOverview);
		}
		vecPaths.push_back(svOverview);

		const bool bPacked = ShaderPacks_ExpectsPackedMaterials(svMap.c_str());
		const size_t nQueued = R2Material_Queue(vecPaths, bPacked);
		Msg(eDLL_T::FS, "R2 texture prefetch queued map=%s source=%d packed=%d material-names=%zu queued=%zu\n",
			svMap.c_str(), bFromSource ? 1 : 0, bPacked ? 1 : 0, vecNames.size(), nQueued);
	}).detach();
}

void CMaterialSystem::PrefetchR2Materials(const std::vector<std::string>& vecNames)
{
	if (vecNames.empty())
		return;

	R2Material_StartIndex();
	std::vector<std::string> vecPaths;
	vecPaths.reserve(vecNames.size());
	for (const std::string& svName : vecNames)
		vecPaths.push_back("materials/" + svName + ".vmt");
	R2Material_Queue(vecPaths, R2Material_PackedMaterialsActive());
}

void CMaterialSystem::ReleaseR2MapState()
{
	size_t nFiles;
	uint64 nBytes;
	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		s_R2MaterialQueue.clear();
		s_R2MaterialQueued.clear();
		nFiles = s_R2MaterialCache.size();
		nBytes = s_nR2MaterialCachedBytes;
		s_R2MaterialCache.clear();
		s_R2MaterialLru.clear();
		s_nR2MaterialCachedBytes = 0;
	}

	if (s_eR2MaterialState.load() != R2MaterialState_t::Ready)
		return;

	const size_t nFamiliesBefore = rtech::ResidentFamilyBytes();
	rtech::ReleaseUnpinnedFamilies();
	Msg(eDLL_T::MS, "R2 textures released converted-files=%zu converted-mib=%llu decoded-families-mib=%zu->%zu\n",
		nFiles, static_cast<unsigned long long>(nBytes >> 20), nFamiliesBefore >> 20, rtech::ResidentFamilyBytes() >> 20);
}

void CMaterialSystem::LogR2LowResSummary()
{
	if (s_eR2MaterialState.load() != R2MaterialState_t::Ready)
		return;

	uint64 nTextures = 0;
	std::vector<std::string> vecStarpaks;
	r2tex::GetLowResTextureStats(nTextures, vecStarpaks);

	static std::atomic<uint64> s_nReported{ 0 };
	if (nTextures == 0 || s_nReported.exchange(nTextures) == nTextures)
		return;

	std::string svNames;
	for (size_t i = 0; i < vecStarpaks.size() && i < 3; ++i)
	{
		if (i > 0)
			svNames.append(", ");
		svNames.append(vecStarpaks[i]);
	}
	if (vecStarpaks.size() > 3)
		svNames.append(", and " + std::to_string(vecStarpaks.size() - 3) + " more");

	const std::filesystem::path pakDir = R2Install_GetRoot() / "r2" / "paks" / "Win64";
	Warning(eDLL_T::FS,
		"R2 textures: %llu textures use low resolution because starpaks are missing (%zu starpak file(s) not found in %s: %s). "
		"Verify the Titanfall 2 game files (Steam: Verify integrity of game files, EA app: Repair) to restore the full resolution.\n",
		static_cast<unsigned long long>(nTextures), vecStarpaks.size(), VPK_PathToString(pakDir).c_str(), svNames.c_str());
}

void CMaterialSystem::LogR2Stats()
{
	size_t nQueued;
	uint64 nCached;
	{
		std::lock_guard<std::mutex> lock(s_R2MaterialMutex);
		nQueued = s_R2MaterialQueue.size();
		nCached = s_nR2MaterialCachedBytes;
	}

	static const char* const s_pszStates[] = { "cold", "opening", "ready", "failed" };
	Msg(eDLL_T::MS, "R2 textures: index=%s index-ms=%llu reads=%llu misses=%llu conversions=%llu failed=%llu disk-hits=%llu disk-stores=%llu "
		"conversion-ms=%llu queued=%zu workers=%u memory-mib=%llu decoded-families-mib=%zu\n",
		s_pszStates[static_cast<int>(s_eR2MaterialState.load())], static_cast<unsigned long long>(s_nR2MaterialIndexMs.load()),
		static_cast<unsigned long long>(s_nR2MaterialReads.load()), static_cast<unsigned long long>(s_nR2MaterialMisses.load()),
		static_cast<unsigned long long>(s_nR2MaterialConversions.load()), static_cast<unsigned long long>(s_nR2MaterialFailures.load()),
		static_cast<unsigned long long>(s_nR2MaterialDiskHits.load()), static_cast<unsigned long long>(s_nR2MaterialDiskStores.load()),
		static_cast<unsigned long long>(s_nR2MaterialConversionUs.load() / 1000), nQueued, s_nR2MaterialWorkers,
		static_cast<unsigned long long>(nCached >> 20), s_eR2MaterialState.load() == R2MaterialState_t::Ready ? rtech::ResidentFamilyBytes() >> 20 : 0);
	CMaterialSystem::LogR2LowResSummary();
}

// Layer mask (red, at most 512 texels a side) and ramp of a blend-to-transparent overlay drawn on a converted model
// (r2tex::Material::fadeMaskGuid); false for any other material. The model converter writes the overlay's opacity into the
// vertex alpha from it (modelconv::ModelInput::fadeMaterial). Results are kept for the session.
bool CMaterialSystem::GetR2FadeMask(const std::string& svMaterial, float& flRamp, std::vector<uint8>& vecMask, uint32& nWidth, uint32& nHeight)
{
	{
		std::lock_guard<std::mutex> lock(s_R2MaterialFadeMutex);
		const auto it = s_R2MaterialFadeMasks.find(svMaterial);
		if (it != s_R2MaterialFadeMasks.end())
			return R2Material_CopyFade(it->second.get(), flRamp, vecMask, nWidth, nHeight);
	}

	std::shared_ptr<R2MaterialFadeMask_t> pFade;
	if (R2Material_WaitForIndex())
	{
		r2tex::Material material;
		r2tex::MaterialOptions options;
		options.forModel = true;
		std::string svError;
		if (r2tex::ConvertMaterial(svMaterial, material, options, &svError) && material.fadeMaskGuid)
		{
			auto pNew = std::make_shared<R2MaterialFadeMask_t>();
			pNew->m_flRamp = static_cast<float>(material.fadeRampMilli) / 1000.0f;
			if (r2tex::DecodeMaskPlane(material.fadeMaskGuid, 512, pNew->m_vecMask, pNew->m_nWidth, pNew->m_nHeight, &svError))
				pFade = std::move(pNew);
			else
				Warning(eDLL_T::FS, "R2 model overlay %s: layer mask unreadable (%s); the overlay keeps its vertex alpha\n",
					svMaterial.c_str(), svError.c_str());
		}
	}

	std::lock_guard<std::mutex> lock(s_R2MaterialFadeMutex);
	const auto it = s_R2MaterialFadeMasks.emplace(svMaterial, std::move(pFade)).first;
	return R2Material_CopyFade(it->second.get(), flRamp, vecMask, nWidth, nHeight);
}

// True once the index failed to open (the texture files cannot be read at all); 'svText' is a sentence a player can act on.
bool CMaterialSystem::GetR2Failure(std::string& svText)
{
	std::lock_guard<std::mutex> lock(s_R2MaterialMutex);

	if (s_eR2MaterialState.load() != R2MaterialState_t::Failed)
		return false;

	svText = s_svR2MaterialFailure;
	return true;
}
