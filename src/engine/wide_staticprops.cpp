//=============================================================================//
//
// Purpose: R1Delta 32-bit-wide per-instance static prop renderer & collision
//          subsystem. Loads maps/<map>.wprops sidecars for maps that exceed
//          TFO's 16-bit / 40,960 static prop limits (e.g. Apex Kings Canyon
//          with ~448k static props), rendering every prop as a real per-instance
//          multi-LOD GPU-instanced static prop and serving full ray/hull/box/
//          sphere/point collision across all solid wide props via a flat BVH.
//
// Binary ABI references (TFO 2017 x64 DX11):
//   engine.dll:
//     0x6DD590  CStaticPropMgr singleton (+0x00 primary, +0x08 client, +0x10 server)
//     0x56B2F0  CStaticPropMgr primary vtable (16 slots)
//     0x56B228  CStaticPropMgr IStaticPropMgrClient vtable (14 slots)
//     0x56B378  CStaticPropMgr IStaticPropMgrServer vtable (6 slots)
//     0x56B2A0  CStaticProp IHandleEntity vtable (9 slots)
//     0x56B3B0  CStaticProp ICollideable vtable (23 slots)
//     0x6D8C00  world render data ptr (+0x178 probes 48B, +0x1C4/1C8 cubemaps 24B)
//     0x22FB690 MDLCache004 (+0xB0 GetStudioHdr, +0xB8 GetStudioHWData, +0xC0 GetVCollide)
//     0x22FB6A0 VMaterialSystem083 (+0x488 GetRenderContext, +0x4B0 GetShadowMaterials)
//     0x22FB6B0 VStudioRender026 (+0xF8 GetStaticPropMeshes)
//     0x22EF538 VPhysicsCollision007 (+0xC0 CollideGetAABB)
//     0x6DDFA0  r_staticprops_rt convar ref (+0x64 int)
//     0x6CB4B0  r_lod_switch_scale convar ref (+0x60 float)
//     0x6DDCC0  model_fadeRangeFraction convar ref (+0x60 float)
//     0x6DDA40  model_defaultFadeDistScale convar ref (+0x60 float)
//     0x6DE040  model_defaultFadeDistMin convar ref (+0x60 float)
//     0x22EC780 active dynamic lights bitmask (u32); 0x2496FC0 80-byte light records
//     0x2672B0  AngleMatrix(angles, out3x4)
//     0x267ED0  TransformAABB(mtx3x4, inMins, inMaxs, outMins, outMaxs)
//     0xD8C60   SetupLODCalc(studiohwdata, scale, outSteps[8])
//     0xE9320   UnpackLightProbe(probeIdx, scale, out80)
//     0x19A5A0  FindNearestCubemap(origin)
//     0x1BCAC0  CStaticProp::CreateVPhysicsRepresentation
//     0x1BD510  CStaticPropMgr::UnserializeFromGameLump
//     0x1BD830  CStaticPropMgr::LevelShutdown
//     0x1BD8D0  CStaticPropMgr::LevelInitClient
//     0x1BE910  DrawStaticPropsBatch_RT
//     0x1BFD50  DrawStaticPropsShadow_RT
//     0xD3050   UpdateDynamicLightStaticProps
//     0x1B9B70/C50/DA0/E70 CSpatialPartition::EnumerateElements{InBox,InSphere,AlongRay,AtPoint}
//   client.dll:
//     0xE62C00  viewOrigin (__m128); 0xE62C40 sidePlanes[4] (__m128[4])
//     0x26A450  MainViewCullWork
//     0x26DBE0  FrustumViewCullWork
//     0x26E0E0  CsmViewCullWork
//     0x26D7F0  TestBoxAgainstPlanes288(planes288, box32, &planeMask)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "filesystem/basefilesystem.h"
#include "engine/gl_model_private.h"
#include "engine/modelloader.h"
#include "engine/staticpropmgr.h"
#include "engine/wide_staticprops.h"
#include "engine/wide_staticprops_core.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <immintrin.h>
#include <intrin.h>
#include <mutex>
#include <set>
#include <string>
#include <vector>

using namespace wide_props;

//-----------------------------------------------------------------------------
// ConVars
//-----------------------------------------------------------------------------
static ConVar r_wideprops_draw("r_wideprops_draw", "1", FCVAR_NONE,
	"Render 32-bit-wide static props from maps/<map>.wprops (0 = disable wide static prop rendering)");
static ConVar r_wideprops_shadows("r_wideprops_shadows", "1", FCVAR_NONE,
	"Render CSM/depth shadows for 32-bit-wide static props");
static ConVar r_wideprops_budget("r_wideprops_budget", "16384", FCVAR_ARCHIVE,
	"Maximum wide static props drawn per main/frustum view via Apex-style distance bucketing (0 = unlimited)",
	true, 0.0f, true, 500000.0f);
static ConVar r_wideprops_shadow_budget("r_wideprops_shadow_budget", "16384", FCVAR_ARCHIVE,
	"Maximum wide static props drawn per CSM shadow cascade view (0 = unlimited)",
	true, 0.0f, true, 500000.0f);
static ConVar r_wideprops_max_scaled_dist("r_wideprops_max_scaled_dist", "2500.0", FCVAR_NONE,
	"Apex-style scaled distance ceiling for wide static prop bucket gathering",
	true, 1.0f, true, 1000000.0f);
static ConVar r_wideprops_size_weight("r_wideprops_size_weight", "5.0", FCVAR_NONE,
	"Apex-style bounding-box diagonal weight for wide static prop bucket priority",
	true, 0.01f, true, 1000.0f);
static ConVar r_wideprops_lod_scale_dist("r_wideprops_lod_scale_dist", "1", FCVAR_NONE,
	"Divide LOD switch distance squared by prop scale^2 (matches Apex, prevents large scaled props from dropping LOD prematurely)");
static ConVar r_wideprops_shadow_lod("r_wideprops_shadow_lod", "-1", FCVAR_NONE,
	"Shadow LOD policy for wide static props: -1 = coarsest valid LOD (Apex default), -2 = distance-selected LOD, >=0 = forced LOD index");
static ConVar r_wideprops_dlights("r_wideprops_dlights", "1", FCVAR_NONE,
	"Update dynamic light indices on wide static props each frame");
static ConVar r_wideprops_vphysics("r_wideprops_vphysics", "1", FCVAR_NONE,
	"Create VPhysics static colliders for wide solid static props (ragdoll/physics-prop collisions)");
static ConVar r_wideprops_vphysics_min_radius("r_wideprops_vphysics_min_radius", "200.0", FCVAR_NONE,
	"Minimum bounding radius for creating IVP VPhysics static colliders on wide solid props (movement/bullets always trace all solid props via BVH)",
	true, 0.0f, true, 65536.0f);

//-----------------------------------------------------------------------------
// Engine / Client bindings
//-----------------------------------------------------------------------------
namespace
{

template <typename Ret, typename... Args>
inline Ret CallVFunc(void* pObj, const size_t nByteOffset, Args... args)
{
	auto** pVtable = *reinterpret_cast<void***>(pObj);
	auto fn = reinterpret_cast<Ret(__fastcall*)(void*, Args...)>(pVtable[nByteOffset / sizeof(void*)]);
	return fn(pObj, args...);
}

// Engine globals
static void* s_pStaticPropMgrRaw = nullptr;          // engine+0x6DD590
static void** s_pOrigPrimaryVtable = nullptr;        // engine+0x56B2F0
static void** s_pOrigClientVtable = nullptr;         // engine+0x56B228
static void** s_pOrigServerVtable = nullptr;         // engine+0x56B378
static void* s_pStaticPropPrimaryVtable = nullptr;   // engine+0x56B2A0
static void* s_pStaticPropColVtable = nullptr;       // engine+0x56B3B0

static uintptr_t* s_ppWorldData = nullptr;           // engine+0x6D8C00
static void** s_ppMDLCache = nullptr;                // engine+0x22FB690
static void** s_ppMaterialSystem = nullptr;          // engine+0x22FB6A0
static void** s_ppStudioRender = nullptr;            // engine+0x22FB6B0
static void** s_ppPhysCollision = nullptr;           // engine+0x22EF538

static void** s_ppCvarStaticPropsRT = nullptr;       // engine+0x6DDFA0 (+0x64 int)
static void** s_ppCvarLodSwitchScale = nullptr;      // engine+0x6CB4B0 (+0x60 float)
static void** s_ppCvarFadeRangeFrac = nullptr;       // engine+0x6DDCC0 (+0x60 float)
static void** s_ppCvarDefaultFadeScale = nullptr;    // engine+0x6DDA40 (+0x60 float)
static void** s_ppCvarDefaultFadeMin = nullptr;      // engine+0x6DE040 (+0x60 float)

static uint32* s_pActiveDLightMask = nullptr;        // engine+0x22EC780
static const uint8* s_pDLightRecords = nullptr;      // engine+0x2496FC0 (stride 80B)

using FnAngleMatrix_t = void(__fastcall*)(const float* angles, float* out3x4);
using FnTransformAABB_t = void(__fastcall*)(const float* mtx3x4, const float* inMins, const float* inMaxs, float* outMins, float* outMaxs);
using FnSetupLodCalc_t = void(__fastcall*)(const void* hwdata, float scale, void* outSteps8);
using FnUnpackProbe_t = void(__fastcall*)(uint32 probeIdx, float scale, void* out80);
using FnNearestCubemap_t = uint16(__fastcall*)(const float* origin);
using FnCreatePropVPhys_t = int64(__fastcall*)(void* pProp, void* physenv, void* pDefaults, void* pGameData);

static FnAngleMatrix_t s_fnAngleMatrix = nullptr;
static FnTransformAABB_t s_fnTransformAABB = nullptr;
static FnSetupLodCalc_t s_fnSetupLodCalc = nullptr;
static FnUnpackProbe_t s_fnUnpackProbe = nullptr;
static FnNearestCubemap_t s_fnNearestCubemap = nullptr;
static FnCreatePropVPhys_t s_fnCreatePropVPhys = nullptr;

// Cloned CStaticPropMgr vtables (defeating MSVC speculative devirtualization of 0xFFFF0000 checks)
static constexpr size_t PRIMARY_VTABLE_SLOTS = 16;
static constexpr size_t CLIENT_VTABLE_SLOTS = 14;
static constexpr size_t SERVER_VTABLE_SLOTS = 6;

static void* s_ClonedPrimaryVtable[PRIMARY_VTABLE_SLOTS]{};
static void* s_ClonedClientVtable[CLIENT_VTABLE_SLOTS]{};
static void* s_ClonedServerVtable[SERVER_VTABLE_SLOTS]{};

// Client globals (bound only when !IsDedicated())
static const __m128* s_pClientViewOrigin = nullptr;  // client+0xE62C00
static const __m128* s_pClientSidePlanes = nullptr;  // client+0xE62C40
using FnClientBoxTest_t = int(__fastcall*)(void* planes288, const __m128* box32, uint32* pPlaneMask);
static FnClientBoxTest_t s_fnClientBoxTest = nullptr; // client+0x26D7F0
static std::atomic<bool> s_bClientBound{ false };

inline int GetEngineCvarInt(void** ppCvarRef, const int nFallback)
{
	if (!ppCvarRef || !*ppCvarRef)
		return nFallback;
	return *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(*ppCvarRef) + 0x64);
}

inline float GetEngineCvarFloat(void** ppCvarRef, const float flFallback)
{
	if (!ppCvarRef || !*ppCvarRef)
		return flFallback;
	return *reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(*ppCvarRef) + 0x60);
}

//-----------------------------------------------------------------------------
// Binary-compatible 288-byte CStaticProp storage for solid wide props
//-----------------------------------------------------------------------------
struct alignas(16) WideSolidProp_t
{
	void* vptrPrimary;            // +0x00 (engine+0x56B2A0)
	void* vptrCollideable;        // +0x08 (engine+0x56B3B0)
	float origin[3];              // +0x10
	float angles[3];              // +0x1C
	float scale;                  // +0x28
	uint32 pad2C;                 // +0x2C
	model_t* model;               // +0x30
	uint16 spatialHandle;         // +0x38 (0xFFFF)
	uint16 shadowInclude;         // +0x3A
	uint8 alphaByte;              // +0x3C (0xFF)
	uint8 solidType;              // +0x3D (6)
	uint8 skin;                   // +0x3E
	uint8 classFlags;             // +0x3F
	uint8 cpuGpu[4];              // +0x40
	uint32 contents;              // +0x44
	uint32 taggedIndex;           // +0x48 (MakeWidePropTag(solidIdx))
	uint32 pad4C;                 // +0x4C
	float modelToWorld[3][4];     // +0x50
	float worldMins[3];           // +0x80
	float worldMaxs[3];           // +0x8C
	float lightingOrigin[3];      // +0x98
	float diffuse[4];             // +0xA4
	uint8 padB4[12];              // +0xB4
	uint8 lightingBlock[80];      // +0xC0
	uint16 cubemap;               // +0x110
	uint16 pad112;                // +0x112
	float fadeDistSq;             // +0x114
	uint8 pad118[8];              // +0x118
};

static_assert(sizeof(WideSolidProp_t) == 288);
static_assert(offsetof(WideSolidProp_t, vptrCollideable) == 0x08);
static_assert(offsetof(WideSolidProp_t, origin) == 0x10);
static_assert(offsetof(WideSolidProp_t, angles) == 0x1C);
static_assert(offsetof(WideSolidProp_t, scale) == 0x28);
static_assert(offsetof(WideSolidProp_t, model) == 0x30);
static_assert(offsetof(WideSolidProp_t, solidType) == 0x3D);
static_assert(offsetof(WideSolidProp_t, contents) == 0x44);
static_assert(offsetof(WideSolidProp_t, taggedIndex) == 0x48);
static_assert(offsetof(WideSolidProp_t, modelToWorld) == 0x50);
static_assert(offsetof(WideSolidProp_t, worldMins) == 0x80);
static_assert(offsetof(WideSolidProp_t, worldMaxs) == 0x8C);
static_assert(offsetof(WideSolidProp_t, lightingBlock) == 0xC0);
static_assert(offsetof(WideSolidProp_t, cubemap) == 0x110);
static_assert(offsetof(WideSolidProp_t, fadeDistSq) == 0x114);

//-----------------------------------------------------------------------------
// Runtime render prop (compact SoA-friendly) & GPU submission structs
//-----------------------------------------------------------------------------
struct alignas(16) WideLightingBlock_t
{
	uint8 data[80]; // +0x00..0x3F 4x float4 probe rows, +0x40..0x4B probe tail, +0x4C..0x4F 4 dlight bytes
};
static_assert(sizeof(WideLightingBlock_t) == 80);

struct WideRenderProp_t
{
	float origin[3];
	float rcpScaleSq;
	float fadeDistSq;
	float invScaledSize;
	float modelToWorld[3][4];
	float diffuse[4];
	float lightingOrigin[3];
	uint32 probeIndex;
	uint16 modelIndex;
	uint16 cubemap;
	uint8 skin;
	uint8 classFlags;      // bit 0x40 (lump flag 4) | bit 0x20 (lump flag 8)
	uint8 shadowInclude;   // 1 unless lump flag 0x10 set
	uint8 shouldNeverFade;
};

struct alignas(16) WideDrawInstance_t
{
	float modelToWorld[3][4];  // +0x00..0x2F
	float diffuse[4];          // +0x30..0x3F
	const void* pLighting;     // +0x40..0x47
	uint64 pad48;              // +0x48..0x4F
};
static_assert(sizeof(WideDrawInstance_t) == 80);

struct WideMeshEntry_t
{
	void* pMaterial;           // +0x00
	void* pCubemapMaterial;    // +0x08
	void* pMeshData;           // +0x10
	void* pMeshDataPlus16;     // +0x18
};
static_assert(sizeof(WideMeshEntry_t) == 32);

struct WideDrawEntry_t
{
	uint32 propIndex;
	uint8 lod;
	uint8 fadeFlag;
	uint16 pad;
	float fadeAlpha;
};

struct WideDrawBatch_t
{
	uint16 modelIndex;
	uint16 cubemap;
	uint8 skin;
	uint8 lodMaskAll;
	uint8 lodMaskFading;
	uint8 pad;
	uint32 firstEntry;
	uint32 endEntry;
};

enum class WideViewKind_t : uint8
{
	CellMaskOnly = 0,
	Main4Planes = 1,
	Frustum288 = 2,
	Csm288 = 3,
};

struct alignas(16) WideViewSlot_t
{
	std::atomic<uintptr_t> pView{ 0 };
	std::atomic<bool> bReady{ false };
	WideViewKind_t eKind = WideViewKind_t::CellMaskOnly;

	// Captured cull state (immutable once published by Task 5)
	alignas(16) __m128 vOrigin{};
	alignas(16) __m128 vPlanes4[4]{};
	alignas(16) uint8 planes288[288]{};
	std::vector<uint64> cellMask;

	// Reusable per-slot build scratch (avoiding per-frame heap allocations)
	std::vector<uint64> seenBits;
	std::vector<GatherCandidate_t> candidates;
	GatherScratch_t gatherScratch;
	std::vector<uint32> selectedProps;

	// Built output consumed on render thread
	std::vector<WideDrawBatch_t> batches;
	std::vector<WideDrawEntry_t> entries;
	uint32 nCandidatesCount = 0;

	// Stable backing storage for non-RT queued render context (r_staticprops_rt 0),
	// where DrawInstancesUsingMeshes retains raw pointers until the RT flushes.
	std::deque<std::vector<WideDrawInstance_t>> nonRtOpaqueInsts;
	std::deque<std::vector<WideMeshEntry_t>> nonRtOpaqueMeshes;
	std::deque<std::vector<WideDrawInstance_t>> nonRtShadowInsts;
	std::deque<std::vector<WideMeshEntry_t>> nonRtShadowMeshes;
};

struct WideModelCache_t
{
	model_t* pModel = nullptr;
	uint16 nStudioHandle = 0xFFFFu;
	uint32 nModelFlags = 0;
	bool bValidStudio = false;
};

//-----------------------------------------------------------------------------
// Ray_t layout matching engine.dll 0x1801B8DE0
//-----------------------------------------------------------------------------
struct EngineRay_t
{
	float start[4];        // +0x00
	float delta[4];        // +0x10
	float startOffset[4];  // +0x20
	float extents[4];      // +0x30
	uint8 pad40[8];        // +0x40
	uint8 isRay;           // +0x48
	uint8 isSwept;         // +0x49
};

struct IPartitionEnumeratorRaw_t
{
	void** vtable; // slot 0: int (__fastcall*)(void* thisptr, void* pHandleEntity) -> 0=continue, 1=stop
};

//-----------------------------------------------------------------------------
// Global Wide Static Prop Manager
//-----------------------------------------------------------------------------
class CWideStaticPropMgr
{
public:
	static constexpr uint32 VIEW_RING_SIZE = 128;

	bool IsLoaded() const { return m_bLoaded.load(std::memory_order_acquire); }
	uint32 GetPropCount() const { return m_nProps; }
	uint32 GetSolidPropCount() const { return static_cast<uint32>(m_SolidProps.size()); }

	void Unload()
	{
		m_bLoaded.store(false, std::memory_order_release);
		std::lock_guard<std::mutex> lock(m_LoadMutex);

		auto ReleaseVec = [](auto& vec)
		{
			using VecT = std::remove_reference_t<decltype(vec)>;
			VecT().swap(vec);
		};

		for (uint32 i = 0; i < VIEW_RING_SIZE; ++i)
		{
			m_ViewSlots[i].pView.store(0, std::memory_order_relaxed);
			m_ViewSlots[i].bReady.store(false, std::memory_order_relaxed);
			ReleaseVec(m_ViewSlots[i].batches);
			ReleaseVec(m_ViewSlots[i].entries);
			ReleaseVec(m_ViewSlots[i].nonRtOpaqueInsts);
			ReleaseVec(m_ViewSlots[i].nonRtOpaqueMeshes);
			ReleaseVec(m_ViewSlots[i].nonRtShadowInsts);
			ReleaseVec(m_ViewSlots[i].nonRtShadowMeshes);
		}

		m_SolidBvh.Clear();
		ReleaseVec(m_SolidProps);
		ReleaseVec(m_SolidRadii);
		ReleaseVec(m_Props);
		ReleaseVec(m_Lighting);
		ReleaseVec(m_Bounds);
		ReleaseVec(m_Models);
		ReleaseVec(m_CellNodes);
		ReleaseVec(m_CellRefs);
		ReleaseVec(m_CsmNodes);
		ReleaseVec(m_CsmRefs);
		ReleaseVec(m_PerFrameMaterials);
		ReleaseVec(m_DirtyDLightProps);
		m_nProps = 0;
		m_nCells = 0;
		m_szLoadedMap[0] = '\0';
	}

	bool LoadForCurrentLevel()
	{
		Unload();

		if (!g_pFullFileSystem || !g_pModelLoader)
			return false;

		char szLevel[MAX_PATH]{};
		CModelLoader::GetLevelName(szLevel, sizeof(szLevel));
		if (!szLevel[0])
			return false;

		char szPath[MAX_PATH]{};
		snprintf(szPath, sizeof(szPath), "maps/%s.wprops", szLevel);

		IFileHandle* const pFile = g_pFullFileSystem->OpenEx(szPath, "rb", 0, "GAME", nullptr);
		if (!pFile)
			return false;

		const auto tStart = std::chrono::steady_clock::now();
		const int64 nFileSize = pFile->Size();
		if (nFileSize <= 0 || nFileSize > 512ll * 1024 * 1024)
		{
			Warning(eDLL_T::ENGINE, "WideStaticProps: '%s' has invalid size %lld\n", szPath, static_cast<long long>(nFileSize));
			g_pFullFileSystem->Close(pFile);
			return false;
		}

		std::vector<uint8> raw(static_cast<size_t>(nFileSize));
		const int64 nRead = pFile->Read(raw.data(), nFileSize, nFileSize);
		g_pFullFileSystem->Close(pFile);
		if (nRead != nFileSize)
		{
			Warning(eDLL_T::ENGINE, "WideStaticProps: short read on '%s' (%lld of %lld)\n",
				szPath, static_cast<long long>(nRead), static_cast<long long>(nFileSize));
			return false;
		}

		WPropsView_t view{};
		const char* pszErr = nullptr;
		if (!ParseWProps(raw.data(), raw.size(), view, &pszErr))
		{
			Warning(eDLL_T::ENGINE, "WideStaticProps: failed to parse '%s': %s\n", szPath, pszErr ? pszErr : "unknown");
			return false;
		}

		std::lock_guard<std::mutex> lock(m_LoadMutex);

		const uint32 nModels = view.header.numModels;
		const uint32 nProps = view.header.numProps;
		m_nCells = view.header.numCells;
		m_nProps = nProps;
		strncpy_s(m_szLoadedMap, szLevel, _TRUNCATE);

		// 1. Load each unique model ONCE through engine CModelLoader.
		m_Models.resize(nModels);
		uint32 nModelsOk = 0;
		for (uint32 m = 0; m < nModels; ++m)
		{
			char szName[WPROPS_MODEL_NAME_BYTES + 1]{};
			memcpy(szName, view.modelNames + static_cast<size_t>(m) * WPROPS_MODEL_NAME_BYTES, WPROPS_MODEL_NAME_BYTES);
			szName[WPROPS_MODEL_NAME_BYTES] = '\0';

			model_t* const pModel = g_pModelLoader->GetModelForName(szName, IModelLoader::FMODELLOADER_STATICPROP);
			WideModelCache_t& mc = m_Models[m];
			mc.pModel = pModel;
			if (pModel)
			{
				const auto* pBase = reinterpret_cast<const uint8*>(pModel);
				const int nType = *reinterpret_cast<const int*>(pBase + 0x110);
				mc.nModelFlags = *reinterpret_cast<const uint32*>(pBase + 0x114);
				if (nType == 3)
				{
					mc.nStudioHandle = *reinterpret_cast<const uint16*>(pBase + 0x140);
					mc.bValidStudio = (mc.nStudioHandle != 0xFFFFu);
					if (mc.bValidStudio)
						++nModelsOk;
				}
			}
		}

		// Copy AABB trees & world bounds
		m_Bounds.assign(view.bounds, view.bounds + nProps);
		m_CellNodes.assign(view.cellNodes, view.cellNodes + view.header.numCellNodes);
		m_CellRefs.assign(view.cellRefs, view.cellRefs + view.header.numCellRefs);
		m_CsmNodes.assign(view.csmNodes, view.csmNodes + view.header.numCsmNodes);
		m_CsmRefs.assign(view.csmRefs, view.csmRefs + view.header.numCsmRefs);

		// Per-model cached studio metadata (hull, fade, illum, contents, vcollide)
		struct ModelMeta_t
		{
			float hullMins[3]{};
			float hullMaxs[3]{};
			float illumPos[3]{};
			float modelFade = 0.0f;
			uint32 studioFlags = 0;
			uint32 contents = 1;
			uint32 numSkinFamilies = 1;
			void* pFirstSolidCollide = nullptr;
			bool hasHdr = false;
		};
		std::vector<ModelMeta_t> modelMeta(nModels);
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		for (uint32 m = 0; m < nModels; ++m)
		{
			const WideModelCache_t& mc = m_Models[m];
			if (!mc.bValidStudio || !pMDLCache)
				continue;
			const auto* pModelBytes = reinterpret_cast<const uint8*>(mc.pModel);
			memcpy(modelMeta[m].hullMins, pModelBytes + 0x118, 12);
			memcpy(modelMeta[m].hullMaxs, pModelBytes + 0x124, 12);

			const void* pHdr = CallVFunc<const void*>(pMDLCache, 176, static_cast<uint32>(mc.nStudioHandle));
			if (pHdr)
			{
				const auto* pH = reinterpret_cast<const uint8*>(pHdr);
				memcpy(modelMeta[m].illumPos, pH + 92, 12);
				modelMeta[m].studioFlags = *reinterpret_cast<const uint32*>(pH + 152);
				const int nSkinFam = *reinterpret_cast<const int*>(pH + 224);
				modelMeta[m].numSkinFamilies = (nSkinFam > 0) ? static_cast<uint32>(nSkinFam) : 1u;
				modelMeta[m].contents = *reinterpret_cast<const uint32*>(pH + 332);
				modelMeta[m].modelFade = *reinterpret_cast<const float*>(pH + 380);
				modelMeta[m].hasHdr = true;
			}
			const void* pVc = CallVFunc<const void*>(pMDLCache, 192, static_cast<uint32>(mc.nStudioHandle));
			if (pVc && (*reinterpret_cast<const uint16*>(pVc) & 0x7FFFu) != 0)
			{
				void** ppSolids = *reinterpret_cast<void** const*>(reinterpret_cast<const uint8*>(pVc) + 8);
				if (ppSolids)
					modelMeta[m].pFirstSolidCollide = ppSolids[0];
			}
		}

		// 2. Initialize all render props + solid collision CStaticProp objects.
		const float flDefaultFadeScale = GetEngineCvarFloat(s_ppCvarDefaultFadeScale, 1.8f);
		const float flDefaultFadeMin = GetEngineCvarFloat(s_ppCvarDefaultFadeMin, 1200.0f);
		const float flR2FadeScale = R2LookPropFade_GetAppliedScale();
		const float flR2FadeScaleSq = flR2FadeScale * flR2FadeScale;
		const float flSizeWeight = std::max(r_wideprops_size_weight.GetFloat(), 0.01f);
		void* const pPhysCol = s_ppPhysCollision ? *s_ppPhysCollision : nullptr;

		m_Props.resize(nProps);
		if (!IsDedicated())
			m_Lighting.resize(nProps);
		m_SolidProps.reserve(view.header.numSolidProps);
		m_SolidRadii.reserve(view.header.numSolidProps);
		std::vector<WPropBounds_t> solidBounds;
		solidBounds.reserve(view.header.numSolidProps);

		for (uint32 i = 0; i < nProps; ++i)
		{
			const WPropRecord_t& rec = view.props[i];
			const WideModelCache_t& mc = m_Models[rec.modelIndex];
			const ModelMeta_t& meta = modelMeta[rec.modelIndex];

			WideRenderProp_t& wp = m_Props[i];
			wp.origin[0] = rec.origin[0];
			wp.origin[1] = rec.origin[1];
			wp.origin[2] = rec.origin[2];
			const float flScale = (rec.scale > 0.0f && std::isfinite(rec.scale)) ? rec.scale : 1.0f;
			wp.rcpScaleSq = 1.0f / std::max(flScale * flScale, 1e-4f);

			// Build scaled 3x4 model-to-world matrix using engine's exact AngleMatrix.
			s_fnAngleMatrix(rec.angles, &wp.modelToWorld[0][0]);
			for (int r = 0; r < 3; ++r)
			{
				wp.modelToWorld[r][0] *= flScale;
				wp.modelToWorld[r][1] *= flScale;
				wp.modelToWorld[r][2] *= flScale;
				wp.modelToWorld[r][3] = rec.origin[r];
			}

			for (int c = 0; c < 4; ++c)
				wp.diffuse[c] = static_cast<float>(rec.diffuse[c]) * (1.0f / 255.0f);

			wp.modelIndex = rec.modelIndex;
			// Clamp skin index to studiohdr->numskinfamilies (matches stock CStaticProp::Init;
			// out-of-range skins read past the MDL skin table and crash studiorender+0x11ffa).
			wp.skin = (rec.skin < meta.numSkinFamilies) ? rec.skin : 0u;
			wp.cubemap = rec.cubemap;
			wp.probeIndex = rec.probeIndex;
			wp.classFlags = ((rec.flags & 0x04) ? 0x40u : 0u) | ((rec.flags & 0x08) ? 0x20u : 0u);
			wp.shadowInclude = ((rec.flags & 0x10) == 0) ? 1u : 0u;

			// Exact CStaticProp::Init (0x1BBE10) fade calculation
			float flFade = 0.0f;
			if (meta.hasHdr && (meta.studioFlags & 0x800u) != 0)
			{
				flFade = 113511.68f;
			}
			else if (rec.fade > 0.0f)
			{
				flFade = rec.fade;
			}
			else if (meta.hasHdr && meta.modelFade > 0.0f)
			{
				flFade = meta.modelFade * flScale;
			}
			else
			{
				const float dx = meta.hullMaxs[0] - meta.hullMins[0];
				const float dy = meta.hullMaxs[1] - meta.hullMins[1];
				const float dz = meta.hullMaxs[2] - meta.hullMins[2];
				const float flDiag = std::sqrt(dx * dx + dy * dy + dz * dz);
				flFade = std::max(flDiag * 0.5f * flScale * flDefaultFadeScale, flDefaultFadeMin);
			}
			flFade = std::max(flFade, 100.0f);
			wp.shouldNeverFade = (flFade >= 113000.0f) ? 1u : 0u;
			wp.fadeDistSq = (flFade * flFade) * flR2FadeScaleSq;

			// Apex gather metric: invScaledSize = (shouldNeverFade ? 0.7 : 1.0) / (bboxDiagSq * sizeWeight)
			const WPropBounds_t& wb = m_Bounds[i];
			const float bdx = wb.maxs[0] - wb.mins[0];
			const float bdy = wb.maxs[1] - wb.mins[1];
			const float bdz = wb.maxs[2] - wb.mins[2];
			const float flDiagSq = std::max(bdx * bdx + bdy * bdy + bdz * bdz, 16.0f);
			wp.invScaledSize = (wp.shouldNeverFade ? 0.7f : 1.0f) / (flDiagSq * flSizeWeight);

			// Lighting origin (flags & 2 uses explicit record lightingOrigin; else transformed illumPos)
			if (rec.flags & 0x02)
			{
				memcpy(wp.lightingOrigin, rec.lightingOrigin, 12);
			}
			else
			{
				for (int r = 0; r < 3; ++r)
				{
					wp.lightingOrigin[r] =
						wp.modelToWorld[r][0] * meta.illumPos[0] +
						wp.modelToWorld[r][1] * meta.illumPos[1] +
						wp.modelToWorld[r][2] * meta.illumPos[2] +
						wp.modelToWorld[r][3];
				}
			}

			// Default lighting block (overwritten in LevelInitClient with real probe data)
			if (!IsDedicated())
				SetDefaultLightingBlock(m_Lighting[i]);

			// Build binary-compatible CStaticProp for solid props (solidType == 6)
			if (rec.solid == 6 && mc.bValidStudio && meta.pFirstSolidCollide)
			{
				const uint32 nSolidIdx = static_cast<uint32>(m_SolidProps.size());
				WideSolidProp_t sp{};
				sp.vptrPrimary = s_pStaticPropPrimaryVtable;
				sp.vptrCollideable = s_pStaticPropColVtable;
				memcpy(sp.origin, rec.origin, 12);
				memcpy(sp.angles, rec.angles, 12);
				sp.scale = flScale;
				sp.model = mc.pModel;
				sp.spatialHandle = 0xFFFFu;
				sp.shadowInclude = wp.shadowInclude;
				sp.alphaByte = 0xFFu;
				sp.solidType = 6;
				sp.skin = wp.skin;
				sp.classFlags = wp.classFlags;

				uint32 nContents = meta.hasHdr ? meta.contents : 0xFFFFFFFFu;
				nContents &= ~rec.collisionRemove;
				nContents |= rec.collisionAdd;
				sp.contents = nContents;
				sp.taggedIndex = MakeWidePropTag(nSolidIdx);
				memcpy(sp.modelToWorld, wp.modelToWorld, sizeof(sp.modelToWorld));

				// Exact CStaticProp::Init + 0x1BC7B0 world AABB expansion (studio hull + scaled VCollide AABB)
				float wMins[3]{}, wMaxs[3]{};
				s_fnTransformAABB(&sp.modelToWorld[0][0], meta.hullMins, meta.hullMaxs, wMins, wMaxs);
				if (pPhysCol)
				{
					float vcMins[3]{}, vcMaxs[3]{};
					CallVFunc<void>(pPhysCol, 192, vcMins, vcMaxs, meta.pFirstSolidCollide, rec.origin, rec.angles);
					for (int a = 0; a < 3; ++a)
					{
						const float sMin = (vcMins[a] - rec.origin[a]) * flScale + rec.origin[a];
						const float sMax = (vcMaxs[a] - rec.origin[a]) * flScale + rec.origin[a];
						wMins[a] = std::min(wMins[a], sMin);
						wMaxs[a] = std::max(wMaxs[a], sMax);
					}
				}
				memcpy(sp.worldMins, wMins, 12);
				memcpy(sp.worldMaxs, wMaxs, 12);
				memcpy(sp.lightingOrigin, wp.lightingOrigin, 12);
				memcpy(sp.diffuse, wp.diffuse, 16);
				sp.cubemap = (rec.cubemap == 0xFFFFu) ? 0u : rec.cubemap;
				sp.fadeDistSq = wp.fadeDistSq;

				const float rx = 0.5f * (wMaxs[0] - wMins[0]);
				const float ry = 0.5f * (wMaxs[1] - wMins[1]);
				const float rz = 0.5f * (wMaxs[2] - wMins[2]);
				m_SolidRadii.push_back(std::sqrt(rx * rx + ry * ry + rz * rz));
				m_SolidProps.push_back(sp);

				WPropBounds_t sb{};
				memcpy(sb.mins, wMins, 12);
				memcpy(sb.maxs, wMaxs, 12);
				solidBounds.push_back(sb);
			}
		}

		// 3. Build flat BVH over all solid props for CSpatialPartition queries.
		const auto tBvhStart = std::chrono::steady_clock::now();
		m_SolidBvh.Build(solidBounds.data(), static_cast<uint32>(solidBounds.size()));
		const double flBvhMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tBvhStart).count();
		const double flTotalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();

		const size_t nCellNodesLog = m_CellNodes.size();
		const size_t nCellRefsLog = m_CellRefs.size();
		const size_t nCsmNodesLog = m_CsmNodes.size();
		const size_t nCsmRefsLog = m_CsmRefs.size();

		if (IsDedicated())
		{
			// Dedicated servers only serve collision (m_SolidProps + m_SolidBvh + VPhysics);
			// release client-only render/cull arrays to minimize server RSS.
			std::vector<WideRenderProp_t>().swap(m_Props);
			std::vector<WPropBounds_t>().swap(m_Bounds);
			std::vector<WAabbNode_t>().swap(m_CellNodes);
			std::vector<uint32>().swap(m_CellRefs);
			std::vector<WAabbNode_t>().swap(m_CsmNodes);
			std::vector<uint32>().swap(m_CsmRefs);
		}

		m_bLoaded.store(true, std::memory_order_release);

		Msg(eDLL_T::ENGINE,
			"WideStaticProps: loaded '%s' (%u props, %u/%u models, %zu solid props in %u-node BVH [%.1f ms], "
			"cell tree %zu nodes/%zu refs, CSM tree %zu nodes/%zu refs) in %.1f ms\n",
			szPath, nProps, nModelsOk, nModels, m_SolidProps.size(), m_SolidBvh.NodeCount(), flBvhMs,
			nCellNodesLog, nCellRefsLog, nCsmNodesLog, nCsmRefsLog, flTotalMs);
		return true;
	}

	void InitClientLighting()
	{
		if (!IsLoaded() || IsDedicated())
			return;

		const auto tStart = std::chrono::steady_clock::now();
		const uintptr_t pWorld = s_ppWorldData ? *s_ppWorldData : 0;
		const void* const pProbes = pWorld ? *reinterpret_cast<const void* const*>(pWorld + 376) : nullptr;
		const uint32 nCubemaps = pWorld ? *reinterpret_cast<const uint32*>(pWorld + 452) : 0;

		for (uint32 i = 0; i < m_nProps; ++i)
		{
			WideRenderProp_t& wp = m_Props[i];
			if (pProbes && wp.probeIndex != 0xFFFFFFFFu)
			{
				s_fnUnpackProbe(wp.probeIndex, 1.0f, m_Lighting[i].data);
			}
			else
			{
				SetDefaultLightingBlock(m_Lighting[i]);
			}

			if (wp.cubemap == 0xFFFFu)
			{
				const WideModelCache_t& mc = m_Models[wp.modelIndex];
				if ((mc.nModelFlags & 0x400u) != 0 && s_fnNearestCubemap && nCubemaps > 0)
					wp.cubemap = s_fnNearestCubemap(wp.lightingOrigin);
				else
					wp.cubemap = 0;
			}
			if (nCubemaps > 0 && wp.cubemap >= nCubemaps)
				wp.cubemap = 0;
		}

		// Collect materials requiring per-frame refresh (matching CStaticProp::Init 0x1BBE10 tail)
		m_PerFrameMaterials.clear();
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		if (pMDLCache)
		{
			std::set<void*> seenMats;
			for (const WideModelCache_t& mc : m_Models)
			{
				if (!mc.bValidStudio)
					continue;
				const auto* pHw = CallVFunc<const studiohwdata_t*>(pMDLCache, 184, static_cast<uint32>(mc.nStudioHandle));
				if (!pHw || !pHw->m_pLODs || pHw->m_NumLODs <= 0)
					continue;
				for (int l = pHw->m_RootLOD; l < pHw->m_NumLODs; ++l)
				{
					const auto* pLodBytes = reinterpret_cast<const uint8*>(pHw->m_pLODs) + static_cast<size_t>(l) * 64;
					const uint32 nMats = *reinterpret_cast<const uint32*>(pLodBytes + 28);
					void* const* ppMats = *reinterpret_cast<void* const* const*>(pLodBytes + 32);
					if (!ppMats)
						continue;
					for (uint32 m = 0; m < nMats; ++m)
					{
						void* pMat = ppMats[m];
						if (!pMat)
							continue;
						if (CallVFunc<uint8>(pMat, 200) != 0 && seenMats.insert(pMat).second)
							m_PerFrameMaterials.push_back(pMat);
					}
				}
			}
		}

		const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
		Msg(eDLL_T::ENGINE, "WideStaticProps: initialized lighting for %u props (%zu animated materials) in %.1f ms\n",
			m_nProps, m_PerFrameMaterials.size(), flMs);
	}

	void RescaleFade(const float flRatioSq)
	{
		if (!IsLoaded())
			return;
		for (uint32 i = 0; i < m_nProps; ++i)
			m_Props[i].fadeDistSq *= flRatioSq;
	}

	void RefreshPerFrameMaterials()
	{
		if (!IsLoaded())
			return;
		for (void* pMat : m_PerFrameMaterials)
			CallVFunc<void>(pMat, 0x1A0, 0);
	}

	//-------------------------------------------------------------------------
	// Solid prop collision helpers
	//-------------------------------------------------------------------------
	WideSolidProp_t* GetSolidPropBySolidIdx(const uint32 nSolidIdx)
	{
		if (!IsLoaded() || nSolidIdx >= m_SolidProps.size())
			return nullptr;
		return &m_SolidProps[nSolidIdx];
	}

	void CreateVPhysics(void* pPhysEnv, void* pDefaults, void* pGameData)
	{
		if (!IsLoaded() || !r_wideprops_vphysics.GetBool() || !s_fnCreatePropVPhys || !pPhysEnv)
			return;

		const auto tStart = std::chrono::steady_clock::now();
		const float flMinRad = r_wideprops_vphysics_min_radius.GetFloat();
		const size_t nCount = m_SolidProps.size();
		uint32 nCreated = 0;

		for (size_t i = 0; i < nCount; ++i)
		{
			if (m_SolidRadii[i] < flMinRad)
				continue;
			s_fnCreatePropVPhys(&m_SolidProps[i], pPhysEnv, pDefaults, pGameData);
			++nCreated;
		}

		const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
		Msg(eDLL_T::ENGINE, "WideStaticProps: created %u/%zu VPhysics static colliders (minRadius=%.1f) in %.1f ms\n",
			nCreated, nCount, flMinRad, flMs);
	}

	void EnumerateSolidBox(const float mins[3], const float maxs[3], IPartitionEnumeratorRaw_t* pIter)
	{
		if (!IsLoaded() || !pIter || m_SolidBvh.Empty())
			return;
		auto fnEnum = reinterpret_cast<int(__fastcall*)(void*, void*)>(pIter->vtable[0]);
		m_SolidBvh.QueryBox(mins, maxs, [&](const uint32 idx) -> bool {
			return fnEnum(pIter, &m_SolidProps[idx]) == 0;
		});
	}

	void EnumerateSolidSphere(const float center[3], const float flRadius, IPartitionEnumeratorRaw_t* pIter)
	{
		if (!IsLoaded() || !pIter || m_SolidBvh.Empty())
			return;
		auto fnEnum = reinterpret_cast<int(__fastcall*)(void*, void*)>(pIter->vtable[0]);
		m_SolidBvh.QuerySphere(center, flRadius, [&](const uint32 idx) -> bool {
			return fnEnum(pIter, &m_SolidProps[idx]) == 0;
		});
	}

	void EnumerateSolidRay(const EngineRay_t* pRay, IPartitionEnumeratorRaw_t* pIter)
	{
		if (!IsLoaded() || !pRay || !pIter || m_SolidBvh.Empty())
			return;
		auto fnEnum = reinterpret_cast<int(__fastcall*)(void*, void*)>(pIter->vtable[0]);
		m_SolidBvh.QueryRay(pRay->start, pRay->delta, pRay->extents, pRay->isSwept != 0, [&](const uint32 idx) -> bool {
			return fnEnum(pIter, &m_SolidProps[idx]) == 0;
		});
	}

	void EnumerateSolidPoint(const float pt[3], IPartitionEnumeratorRaw_t* pIter)
	{
		if (!IsLoaded() || !pIter || m_SolidBvh.Empty())
			return;
		auto fnEnum = reinterpret_cast<int(__fastcall*)(void*, void*)>(pIter->vtable[0]);
		m_SolidBvh.QueryPoint(pt, [&](const uint32 idx) -> bool {
			return fnEnum(pIter, &m_SolidProps[idx]) == 0;
		});
	}

	//-------------------------------------------------------------------------
	// Dynamic lights (client)
	//-------------------------------------------------------------------------
	void UpdateDynamicLights()
	{
		if (!IsLoaded() || IsDedicated() || !r_wideprops_dlights.GetBool())
			return;
		if (!s_pActiveDLightMask || !s_pDLightRecords)
			return;

		// Clear light bytes on props touched in the previous frame.
		for (const uint32 idx : m_DirtyDLightProps)
			*reinterpret_cast<uint32*>(m_Lighting[idx].data + 0x4C) = 0;
		m_DirtyDLightProps.clear();

		uint32 nMask = *s_pActiveDLightMask;
		if (nMask == 0 || m_CellNodes.empty())
			return;

		// For each active dynamic light (max 32), walk cell AABB roots within radius.
		unsigned long bitIdx = 0;
		while (_BitScanForward(&bitIdx, nMask))
		{
			nMask &= nMask - 1;
			const uint8* const pLight = s_pDLightRecords + static_cast<size_t>(bitIdx) * 80;
			if ((pLight[0] & 0x10u) != 0)
				continue;

			const float* const pOrigin = reinterpret_cast<const float*>(pLight + 4);
			const float flRadius = *reinterpret_cast<const float*>(pLight + 16);
			if (flRadius <= 0.0f)
				continue;

			const float flRadSq = flRadius * flRadius;
			const uint8 nLightByte = static_cast<uint8>(bitIdx | 0x80u);

			uint32 stack[256];
			for (uint32 c = 0; c < m_nCells; ++c)
			{
				const WAabbNode_t& root = m_CellNodes[c];
				if (root.totalRefs == 0 || WideSolidBvh::DistSqPointAabb(pOrigin, root.mins, root.maxs) >= flRadSq)
					continue;

				uint32 sp = 0;
				stack[sp++] = c;
				while (sp > 0)
				{
					const WAabbNode_t& node = m_CellNodes[stack[--sp]];
					if (node.numRefs > 0)
					{
						const uint32 nEnd = node.firstRef + node.numRefs;
						for (uint32 r = node.firstRef; r < nEnd; ++r)
						{
							const uint32 pidx = m_CellRefs[r];
							const WPropBounds_t& b = m_Bounds[pidx];
							if (WideSolidBvh::DistSqPointAabb(pOrigin, b.mins, b.maxs) < flRadSq)
								AddDLightByte(pidx, nLightByte);
						}
					}
					if (node.numChildren > 0)
					{
						for (uint32 k = 0; k < node.numChildren; ++k)
						{
							const uint32 childIdx = node.firstChild + k;
							const WAabbNode_t& ch = m_CellNodes[childIdx];
							if (ch.totalRefs > 0 && WideSolidBvh::DistSqPointAabb(pOrigin, ch.mins, ch.maxs) < flRadSq && sp < 256)
								stack[sp++] = childIdx;
						}
					}
				}
			}
		}
	}

	//-------------------------------------------------------------------------
	// Client view capture (called synchronously on Task 5 before WT_AsyncCall)
	//-------------------------------------------------------------------------
	void CaptureMainView(void* pView, const __m128 vOrigin, const __m128 planes4[4])
	{
		if (!IsLoaded() || !pView)
			return;
		WideViewSlot_t& slot = ClaimSlot();
		slot.eKind = WideViewKind_t::Main4Planes;
		slot.vOrigin = vOrigin;
		for (int i = 0; i < 4; ++i)
			slot.vPlanes4[i] = planes4[i];
		slot.pView.store(reinterpret_cast<uintptr_t>(pView), std::memory_order_release);
	}

	void CaptureCellMaskView(void* pView)
	{
		if (!IsLoaded() || !pView)
			return;
		WideViewSlot_t& slot = ClaimSlot();
		slot.eKind = WideViewKind_t::CellMaskOnly;
		slot.pView.store(reinterpret_cast<uintptr_t>(pView), std::memory_order_release);
	}

	void CaptureFrustumView(void* pView, const void* pPlanes288, const uint64* pCellNodeMask)
	{
		if (!IsLoaded() || !pView || !pPlanes288)
			return;
		WideViewSlot_t& slot = ClaimSlot();
		slot.eKind = WideViewKind_t::Frustum288;
		memcpy(slot.planes288, pPlanes288, 288);
		const uint32 nCellWords = (m_nCells + 63u) >> 6;
		slot.cellMask.resize(nCellWords);
		if (pCellNodeMask && nCellWords > 0)
			memcpy(slot.cellMask.data(), pCellNodeMask, nCellWords * sizeof(uint64));
		else if (nCellWords > 0)
			memset(slot.cellMask.data(), 0xFF, nCellWords * sizeof(uint64));
		slot.pView.store(reinterpret_cast<uintptr_t>(pView), std::memory_order_release);
	}

	void CaptureCsmView(void* pView, const void* pPlanes288)
	{
		if (!IsLoaded() || !pView || !pPlanes288)
			return;
		WideViewSlot_t& slot = ClaimSlot();
		slot.eKind = WideViewKind_t::Csm288;
		memcpy(slot.planes288, pPlanes288, 288);
		slot.pView.store(reinterpret_cast<uintptr_t>(pView), std::memory_order_release);
	}

	//-------------------------------------------------------------------------
	// Per-view builder (runs inside hooked engine!0x1BDDF0 on worker thread)
	//-------------------------------------------------------------------------
	void BuildViewDrawList(void* pView)
	{
		if (!IsLoaded() || !pView || !r_wideprops_draw.GetBool())
			return;

		WideViewSlot_t* pSlot = FindSlotForView(pView);
		if (!pSlot)
		{
			// Uncaptured view (e.g. 0x26DD40 external mask copy): fall back to cell bitmask in view.
			pSlot = &ClaimSlot();
			pSlot->eKind = WideViewKind_t::CellMaskOnly;
			pSlot->pView.store(reinterpret_cast<uintptr_t>(pView), std::memory_order_release);
		}
		WideViewSlot_t& slot = *pSlot;
		slot.bReady.store(false, std::memory_order_relaxed);
		slot.batches.clear();
		slot.entries.clear();
		slot.candidates.clear();
		slot.nonRtOpaqueInsts.clear();
		slot.nonRtOpaqueMeshes.clear();
		slot.nonRtShadowInsts.clear();
		slot.nonRtShadowMeshes.clear();
		slot.nCandidatesCount = 0;

		const bool bIsCsm = (slot.eKind == WideViewKind_t::Csm288);
		if (bIsCsm && !r_wideprops_shadows.GetBool())
		{
			slot.bReady.store(true, std::memory_order_release);
			return;
		}

		// Read fade origin & fade scale from TFO view struct (re_engine_draw.md 2.1):
		//   view+0x2C038..0x2C040 = fade origin float[3]
		//   view+0x2C044          = fade scale float
		const auto* const pViewBytes = reinterpret_cast<const uint8*>(pView);
		const float* const pFadeOrigin = reinterpret_cast<const float*>(pViewBytes + 0x2C038);
		const float flFadeScale = *reinterpret_cast<const float*>(pViewBytes + 0x2C044);
		const float flSafeScale = (std::fabs(flFadeScale) > 1e-4f) ? flFadeScale : 1.0f;
		const float flInvFadeScaleSq = 1.0f / (flSafeScale * flSafeScale);
		const float flLodSwitchScale = GetEngineCvarFloat(s_ppCvarLodSwitchScale, 1.0f);
		const float flFadeRangeFrac = GetEngineCvarFloat(s_ppCvarFadeRangeFrac, 0.25f);
		const float flLodScaleArg = flSafeScale * flLodSwitchScale;
		const float flInvFOV = flInvFadeScaleSq;

		const uint32 nSeenWords = (m_nProps + 63u) >> 6;
		if (slot.seenBits.size() != nSeenWords)
			slot.seenBits.resize(nSeenWords, 0);
		else if (nSeenWords > 0)
			memset(slot.seenBits.data(), 0, nSeenWords * sizeof(uint64));

		auto emitProp = [&](const uint32 nPropIdx) {
			const uint64 bit = 1ull << (nPropIdx & 63u);
			uint64& word = slot.seenBits[nPropIdx >> 6];
			if ((word & bit) != 0)
				return;
			word |= bit;

			const WideRenderProp_t& wp = m_Props[nPropIdx];
			const float dx = pFadeOrigin[0] - wp.origin[0];
			const float dy = pFadeOrigin[1] - wp.origin[1];
			const float dz = pFadeOrigin[2] - wp.origin[2];
			const float flDistSq = dx * dx + dy * dy + dz * dz;

			float flAlpha = 1.0f;
			uint8 nFading = 0;
			if (!ComputePropFade(flDistSq, flInvFadeScaleSq, wp.fadeDistSq, flFadeRangeFrac, flAlpha, nFading))
				return;

			const float flScaledDist = flInvFOV * wp.invScaledSize * flDistSq;
			slot.candidates.push_back({ nPropIdx, flDistSq, flScaledDist });
		};

		auto emitNodeSubtree = [&](const std::vector<uint32>& refs, const WAabbNode_t& node) {
			const uint32 nEnd = node.firstRef + node.totalRefs;
			for (uint32 r = node.firstRef; r < nEnd; ++r)
				emitProp(refs[r]);
		};

		// 1. Spatial tree culling
		if (bIsCsm)
		{
			if (!m_CsmNodes.empty() && s_fnClientBoxTest)
			{
				struct StackItem { uint32 nodeIdx; uint32 planeMask; };
				StackItem stack[256];
				uint32 sp = 0;
				stack[sp++] = { 0u, 0xFu };

				while (sp > 0)
				{
					const StackItem cur = stack[--sp];
					const WAabbNode_t& node = m_CsmNodes[cur.nodeIdx];
					if (node.totalRefs == 0)
						continue;

					alignas(16) __m128 box[2];
					box[0] = _mm_loadu_ps(node.mins);
					box[1] = _mm_loadu_ps(node.maxs);
					uint32 nPlaneMask = cur.planeMask;
					const int nClass = s_fnClientBoxTest(slot.planes288, box, &nPlaneMask);
					if (nClass == 0)
						continue;
					if (nClass == 2)
					{
						emitNodeSubtree(m_CsmRefs, node);
						continue;
					}
					if (node.numRefs > 0)
					{
						const uint32 nEnd = node.firstRef + node.numRefs;
						for (uint32 r = node.firstRef; r < nEnd; ++r)
							emitProp(m_CsmRefs[r]);
					}
					for (uint32 k = 0; k < node.numChildren; ++k)
					{
						if (sp < 256)
							stack[sp++] = { node.firstChild + k, nPlaneMask };
					}
				}
			}
		}
		else if (!m_CellNodes.empty())
		{
			// Visible cells bitmask: for Main4Planes/CellMaskOnly read from view+0x30080 + 8*view[0x30078];
			// for Frustum288 read from captured cellMask.
			const uint64* pCellBits = nullptr;
			uint32 nAvailCellWords = 0;
			if (slot.eKind == WideViewKind_t::Frustum288)
			{
				pCellBits = slot.cellMask.data();
				nAvailCellWords = static_cast<uint32>(slot.cellMask.size());
			}
			else
			{
				const uint32 nObjRenderWords = *reinterpret_cast<const uint32*>(pViewBytes + 0x30078);
				const uint32 nCellWords = *reinterpret_cast<const uint32*>(pViewBytes + 0x3007C);
				pCellBits = reinterpret_cast<const uint64*>(pViewBytes + 0x30080 + 8ull * nObjRenderWords);
				nAvailCellWords = nCellWords;
			}

			const uint32 nWordsToScan = std::min(nAvailCellWords, (m_nCells + 63u) >> 6);
			for (uint32 w = 0; w < nWordsToScan; ++w)
			{
				uint64 bits = pCellBits[w];
				unsigned long bIdx = 0;
				while (_BitScanForward64(&bIdx, bits))
				{
					bits &= bits - 1;
					const uint32 cell = (w << 6) + bIdx;
					if (cell >= m_nCells)
						break;

					if (slot.eKind == WideViewKind_t::CellMaskOnly)
					{
						emitNodeSubtree(m_CellRefs, m_CellNodes[cell]);
					}
					else if (slot.eKind == WideViewKind_t::Main4Planes)
					{
						uint32 stack[256];
						uint32 sp = 0;
						stack[sp++] = cell;
						while (sp > 0)
						{
							const uint32 nIdx = stack[--sp];
							const WAabbNode_t& node = m_CellNodes[nIdx];
							if (node.totalRefs == 0)
								continue;

							// Root cell bounds can enclose the camera; classify children & leaves against 4 frustum planes.
							const int nClass = ClassifyBox4Planes(slot.vOrigin, slot.vPlanes4, node.mins, node.maxs);
							if (nClass == 0)
								continue;
							if (nClass == 2)
							{
								emitNodeSubtree(m_CellRefs, node);
								continue;
							}
							if (node.numRefs > 0)
							{
								const uint32 nEnd = node.firstRef + node.numRefs;
								for (uint32 r = node.firstRef; r < nEnd; ++r)
								{
									const uint32 pidx = m_CellRefs[r];
									const WPropBounds_t& b = m_Bounds[pidx];
									if (ClassifyBox4Planes(slot.vOrigin, slot.vPlanes4, b.mins, b.maxs) != 0)
										emitProp(pidx);
								}
							}
							for (uint32 k = 0; k < node.numChildren; ++k)
							{
								if (sp < 256)
									stack[sp++] = node.firstChild + k;
							}
						}
					}
					else if (slot.eKind == WideViewKind_t::Frustum288 && s_fnClientBoxTest)
					{
						struct StackItem { uint32 nodeIdx; uint32 planeMask; };
						StackItem stack[256];
						uint32 sp = 0;
						stack[sp++] = { cell, 0xFu };
						while (sp > 0)
						{
							const StackItem cur = stack[--sp];
							const WAabbNode_t& node = m_CellNodes[cur.nodeIdx];
							if (node.totalRefs == 0)
								continue;

							alignas(16) __m128 box[2];
							box[0] = _mm_loadu_ps(node.mins);
							box[1] = _mm_loadu_ps(node.maxs);
							uint32 nPlaneMask = cur.planeMask;
							const int nClass = s_fnClientBoxTest(slot.planes288, box, &nPlaneMask);
							if (nClass == 0)
								continue;
							if (nClass == 2)
							{
								emitNodeSubtree(m_CellRefs, node);
								continue;
							}
							if (node.numRefs > 0)
							{
								const uint32 nEnd = node.firstRef + node.numRefs;
								for (uint32 r = node.firstRef; r < nEnd; ++r)
									emitProp(m_CellRefs[r]);
							}
							for (uint32 k = 0; k < node.numChildren; ++k)
							{
								if (sp < 256)
									stack[sp++] = { node.firstChild + k, nPlaneMask };
							}
						}
					}
				}
			}
		}

		slot.nCandidatesCount = static_cast<uint32>(slot.candidates.size());

		// 2. Apex-style 256-bucket gather + ascending prop-index sort (preserves model/skin/cubemap grouping!)
		const uint32 nBudget = static_cast<uint32>(std::max(0, bIsCsm ? r_wideprops_shadow_budget.GetInt() : r_wideprops_budget.GetInt()));
		GatherBucketedProps(slot.candidates, nBudget, r_wideprops_max_scaled_dist.GetFloat(), slot.gatherScratch, slot.selectedProps);

		// 3. Second pass: per-prop LOD selection, fade alpha, and contiguous (model, skin, cubemap) batching
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		const bool bScaleLodDist = r_wideprops_lod_scale_dist.GetBool();
		const int nShadowLodPolicy = r_wideprops_shadow_lod.GetInt();

		uint16 curModel = 0xFFFFu;
		uint16 curCubemap = 0xFFFFu;
		uint8 curSkin = 0xFFu;
		alignas(16) float lodSteps[8]{};
		int curRootLod = 0;
		int curValidLods = 1;
		bool curModelValid = false;

		slot.entries.reserve(slot.selectedProps.size());
		slot.batches.reserve(512);

		for (const uint32 nPropIdx : slot.selectedProps)
		{
			const WideRenderProp_t& wp = m_Props[nPropIdx];
			const uint16 nBatchCube = bIsCsm ? 0u : wp.cubemap;

			if (wp.modelIndex != curModel || wp.skin != curSkin || nBatchCube != curCubemap)
			{
				// Close previous batch
				if (!slot.batches.empty())
					slot.batches.back().endEntry = static_cast<uint32>(slot.entries.size());

				if (wp.modelIndex != curModel)
				{
					curModel = wp.modelIndex;
					curModelValid = false;
					const WideModelCache_t& mc = m_Models[curModel];
					if (mc.bValidStudio && pMDLCache)
					{
						const auto* pHw = CallVFunc<const studiohwdata_t*>(pMDLCache, 184, static_cast<uint32>(mc.nStudioHandle));
						if (pHw && pHw->m_pLODs && pHw->m_NumLODs > 0)
						{
							s_fnSetupLodCalc(pHw, flLodScaleArg, lodSteps);
							curRootLod = std::clamp(pHw->m_RootLOD, 0, pHw->m_NumLODs - 1);
							curValidLods = pHw->m_NumLODs;
							// Exclude last LOD if negative switch point (matching 0xD8C60)
							const auto* pLastLod = reinterpret_cast<const uint8*>(pHw->m_pLODs) + static_cast<size_t>(curValidLods - 1) * 64;
							if (curValidLods > 1 && *reinterpret_cast<const float*>(pLastLod + 24) < 0.0f)
								--curValidLods;
							curModelValid = true;
						}
					}
				}
				curSkin = wp.skin;
				curCubemap = nBatchCube;

				if (curModelValid)
				{
					WideDrawBatch_t batch{};
					batch.modelIndex = curModel;
					batch.cubemap = curCubemap;
					batch.skin = curSkin;
					batch.firstEntry = static_cast<uint32>(slot.entries.size());
					batch.endEntry = batch.firstEntry;
					slot.batches.push_back(batch);
				}
			}

			if (!curModelValid || slot.batches.empty())
				continue;

			const float dx = pFadeOrigin[0] - wp.origin[0];
			const float dy = pFadeOrigin[1] - wp.origin[1];
			const float dz = pFadeOrigin[2] - wp.origin[2];
			const float flDistSq = dx * dx + dy * dy + dz * dz;

			float flAlpha = 1.0f;
			uint8 nFading = 0;
			if (!ComputePropFade(flDistSq, flInvFadeScaleSq, wp.fadeDistSq, flFadeRangeFrac, flAlpha, nFading))
				continue;

			uint8 nLod = 0;
			if (bIsCsm && nShadowLodPolicy != -2)
			{
				if (nShadowLodPolicy == -1)
					nLod = static_cast<uint8>(std::max(curRootLod, curValidLods - 1));
				else
					nLod = static_cast<uint8>(std::clamp(nShadowLodPolicy, curRootLod, curValidLods - 1));
			}
			else
			{
				const float flEffDistSq = bScaleLodDist ? (flDistSq * wp.rcpScaleSq) : flDistSq;
				nLod = SelectPropLod(flEffDistSq, lodSteps, curRootLod, curValidLods);
			}

			const uint8 lodBit = static_cast<uint8>(1u << (nLod & 7u));
			WideDrawBatch_t& batch = slot.batches.back();
			batch.lodMaskAll |= lodBit;
			if (nFading)
				batch.lodMaskFading |= lodBit;

			slot.entries.push_back({ nPropIdx, nLod, nFading, 0, flAlpha });
		}

		if (!slot.batches.empty())
			slot.batches.back().endEntry = static_cast<uint32>(slot.entries.size());

		// Record telemetry for r_wideprops_status
		if (bIsCsm)
		{
			m_nLastCsmCandidates.store(slot.nCandidatesCount, std::memory_order_relaxed);
			m_nLastCsmDrawn.store(static_cast<uint32>(slot.entries.size()), std::memory_order_relaxed);
			m_nLastCsmBatches.store(static_cast<uint32>(slot.batches.size()), std::memory_order_relaxed);
		}
		else if (slot.eKind == WideViewKind_t::Main4Planes)
		{
			m_nLastMainCandidates.store(slot.nCandidatesCount, std::memory_order_relaxed);
			m_nLastMainDrawn.store(static_cast<uint32>(slot.entries.size()), std::memory_order_relaxed);
			m_nLastMainBatches.store(static_cast<uint32>(slot.batches.size()), std::memory_order_relaxed);
		}

		slot.bReady.store(true, std::memory_order_release);
	}

	//-------------------------------------------------------------------------
	// Opaque/Decal GPU-instanced draw (runs on render thread in 0x1BE910 or inline in 0x1BE3E0)
	//-------------------------------------------------------------------------
	void DrawViewOpaque(void* pView, const uint8 nClassMask, const bool bQueuedMainThread = false)
	{
		if (!IsLoaded() || !pView || !r_wideprops_draw.GetBool())
			return;

		WideViewSlot_t* const pSlot = FindReadySlotForViewMut(pView);
		if (!pSlot || pSlot->batches.empty() || pSlot->entries.empty())
			return;

		void* const pMatSys = s_ppMaterialSystem ? *s_ppMaterialSystem : nullptr;
		void* const pStudioRender = s_ppStudioRender ? *s_ppStudioRender : nullptr;
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		const uintptr_t pWorld = s_ppWorldData ? *s_ppWorldData : 0;
		if (!pMatSys || !pStudioRender || !pMDLCache || !pWorld)
			return;

		void* const pRenderCtx = CallVFunc<void*>(pMatSys, 1160);
		if (!pRenderCtx)
			return;

		CallVFunc<void>(pRenderCtx, 16);        // BeginRender
		CallVFunc<void>(pRenderCtx, 312, 2);    // PushRenderData(2)

		const uint32 nWorldCubemaps = *reinterpret_cast<const uint32*>(pWorld + 452);
		const uintptr_t pWorldCubemaps = *reinterpret_cast<const uintptr_t*>(pWorld + 456);

		// Thread-local scratch on RT: zero contention, dynamically sized with zero 40960/10276 cap!
		thread_local std::vector<WideDrawInstance_t> t_Instances;
		thread_local std::vector<WideMeshEntry_t> t_Meshes;
		if (t_Meshes.size() < 4096)
			t_Meshes.resize(4096);

		uint32 nDrawCalls = 0;

		// Two passes matching engine!0x1BE910: pass 0 = non-fading LODs, pass 1 = fading LODs
		for (uint32 pass = 0; pass < 2; ++pass)
		{
			const uint8 nXor = static_cast<uint8>(pass - 1u); // pass 0 -> 0xFF (all & ~fading), pass 1 -> 0x00 (all & fading)
			for (const WideDrawBatch_t& batch : pSlot->batches)
			{
				uint32 nLodBits = static_cast<uint32>(batch.lodMaskAll & (nXor ^ batch.lodMaskFading));
				if (nLodBits == 0 || batch.firstEntry >= batch.endEntry)
					continue;

				const WideModelCache_t& mc = m_Models[batch.modelIndex];
				if (!mc.bValidStudio)
					continue;

				const void* const pStudioHdr = CallVFunc<const void*>(pMDLCache, 176, static_cast<uint32>(mc.nStudioHandle));
				const void* const pHwData = CallVFunc<const void*>(pMDLCache, 184, static_cast<uint32>(mc.nStudioHandle));
				if (!pStudioHdr || !pHwData)
					continue;

				const uint32 nCmIdx = (batch.cubemap < nWorldCubemaps) ? batch.cubemap : 0u;
				void* const pCubemapMat = (pWorldCubemaps && nWorldCubemaps > 0)
					? *reinterpret_cast<void* const*>(pWorldCubemaps + 24ull * nCmIdx + 16)
					: nullptr;

				unsigned long lodIdx = 0;
				while (_BitScanForward(&lodIdx, nLodBits))
				{
					nLodBits &= nLodBits - 1;

					// Flags 0xAAAB = opaque/decal material pass mask (re_engine_draw.md 4.1)
					const uint32 nMeshes = CallVFunc<uint32>(
						pStudioRender, 248,
						pStudioHdr, pHwData,
						static_cast<uint32>(batch.skin), static_cast<int>(lodIdx),
						0xAAABu, t_Meshes.data(), static_cast<int>(t_Meshes.size()));
					if (nMeshes == 0)
						continue;

					for (uint32 m = 0; m < nMeshes; ++m)
						t_Meshes[m].pCubemapMaterial = pCubemapMat;

					t_Instances.clear();
					for (uint32 e = batch.firstEntry; e < batch.endEntry; ++e)
					{
						const WideDrawEntry_t& ent = pSlot->entries[e];
						if (ent.lod != static_cast<uint8>(lodIdx))
							continue;
						const WideRenderProp_t& wp = m_Props[ent.propIndex];
						if ((nClassMask & wp.classFlags) == 0)
							continue;

						WideDrawInstance_t inst{};
						memcpy(inst.modelToWorld, wp.modelToWorld, sizeof(inst.modelToWorld));
						inst.diffuse[0] = wp.diffuse[0];
						inst.diffuse[1] = wp.diffuse[1];
						inst.diffuse[2] = wp.diffuse[2];
						inst.diffuse[3] = wp.diffuse[3] * ent.fadeAlpha;
						inst.pLighting = m_Lighting[ent.propIndex].data;
						t_Instances.push_back(inst);
					}

					if (!t_Instances.empty())
					{
						if (bQueuedMainThread)
						{
							pSlot->nonRtOpaqueInsts.push_back(t_Instances);
							pSlot->nonRtOpaqueMeshes.emplace_back(t_Meshes.begin(), t_Meshes.begin() + nMeshes);
							CallVFunc<void>(
								pRenderCtx, 1416,
								static_cast<uint32>(pSlot->nonRtOpaqueInsts.back().size()),
								pSlot->nonRtOpaqueInsts.back().data(),
								nMeshes,
								pSlot->nonRtOpaqueMeshes.back().data());
						}
						else
						{
							CallVFunc<void>(
								pRenderCtx, 1416,
								static_cast<uint32>(t_Instances.size()),
								t_Instances.data(),
								nMeshes,
								t_Meshes.data());
						}
						++nDrawCalls;
					}
				}
			}
		}

		m_nLastOpaqueDrawCalls.store(nDrawCalls, std::memory_order_relaxed);

		CallVFunc<void>(pRenderCtx, 344, 2);    // PopRenderData(2)
		CallVFunc<void>(pRenderCtx, 24);        // EndRender
		CallVFunc<void>(pRenderCtx, 8);         // Release
	}

	//-------------------------------------------------------------------------
	// Shadow / Depth GPU-instanced draw (runs on render thread in 0x1BFD50 or inline in 0x1BF880)
	//-------------------------------------------------------------------------
	void DrawViewShadow(void* pView, const uint32 nFlags, const bool bQueuedMainThread = false)
	{
		if (!IsLoaded() || !pView || !r_wideprops_draw.GetBool() || !r_wideprops_shadows.GetBool())
			return;

		WideViewSlot_t* const pSlot = FindReadySlotForViewMut(pView);
		if (!pSlot || pSlot->batches.empty() || pSlot->entries.empty())
			return;

		void* const pMatSys = s_ppMaterialSystem ? *s_ppMaterialSystem : nullptr;
		void* const pStudioRender = s_ppStudioRender ? *s_ppStudioRender : nullptr;
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		if (!pMatSys || !pStudioRender || !pMDLCache)
			return;

		void* const pRenderCtx = CallVFunc<void*>(pMatSys, 1160);
		if (!pRenderCtx)
			return;

		CallVFunc<void>(pRenderCtx, 16); // BeginRender (no PushRenderData in 0x1BFD50)
		void* const* const ppShadowMats = CallVFunc<void* const*>(pMatSys, 1200);
		if (!ppShadowMats)
		{
			CallVFunc<void>(pRenderCtx, 24);
			CallVFunc<void>(pRenderCtx, 8);
			return;
		}

		const bool bForceShadowInclude = (nFlags & 8u) != 0;

		thread_local std::vector<WideDrawInstance_t> t_Instances;
		thread_local std::vector<WideMeshEntry_t> t_Meshes;
		if (t_Meshes.size() < 4096)
			t_Meshes.resize(4096);

		uint32 nDrawCalls = 0;

		for (uint32 pass = 0; pass < 2; ++pass)
		{
			const uint8 nXor = static_cast<uint8>(pass - 1u);
			for (const WideDrawBatch_t& batch : pSlot->batches)
			{
				uint32 nLodBits = static_cast<uint32>(batch.lodMaskAll & (nXor ^ batch.lodMaskFading));
				if (nLodBits == 0 || batch.firstEntry >= batch.endEntry)
					continue;

				const WideModelCache_t& mc = m_Models[batch.modelIndex];
				if (!mc.bValidStudio)
					continue;

				const void* const pStudioHdr = CallVFunc<const void*>(pMDLCache, 176, static_cast<uint32>(mc.nStudioHandle));
				const void* const pHwData = CallVFunc<const void*>(pMDLCache, 184, static_cast<uint32>(mc.nStudioHandle));
				if (!pStudioHdr || !pHwData)
					continue;

				unsigned long lodIdx = 0;
				while (_BitScanForward(&lodIdx, nLodBits))
				{
					nLodBits &= nLodBits - 1;

					// Flags 1 = shadow/depth material pass mask (re_engine_draw.md 3.3)
					const uint32 nMeshes = CallVFunc<uint32>(
						pStudioRender, 248,
						pStudioHdr, pHwData,
						static_cast<uint32>(batch.skin), static_cast<int>(lodIdx),
						1u, t_Meshes.data(), static_cast<int>(t_Meshes.size()));
					if (nMeshes == 0)
						continue;

					t_Instances.clear();
					for (uint32 e = batch.firstEntry; e < batch.endEntry; ++e)
					{
						const WideDrawEntry_t& ent = pSlot->entries[e];
						if (ent.lod != static_cast<uint8>(lodIdx))
							continue;
						const WideRenderProp_t& wp = m_Props[ent.propIndex];
						if (!bForceShadowInclude && wp.shadowInclude == 0)
							continue;

						WideDrawInstance_t inst{};
						memcpy(inst.modelToWorld, wp.modelToWorld, sizeof(inst.modelToWorld));
						inst.diffuse[0] = wp.diffuse[0];
						inst.diffuse[1] = wp.diffuse[1];
						inst.diffuse[2] = wp.diffuse[2];
						inst.diffuse[3] = wp.diffuse[3] * ent.fadeAlpha;
						inst.pLighting = m_Lighting[ent.propIndex].data;
						t_Instances.push_back(inst);
					}

					if (t_Instances.empty())
						continue;

					// Group consecutive meshes by shadow material / alpha-test cutout copy (exact 0x1BFD50 logic)
					uint32 nGroupStart = 0;
					while (nGroupStart < nMeshes)
					{
						void* pPrevCutoutMat = nullptr;
						uint32 m = nGroupStart;
						while (m < nMeshes)
						{
							void* const pOrigMat = t_Meshes[m].pMaterial;
							const uint32 nMatFlags = nFlags | CallVFunc<uint32>(pOrigMat, 184);
							void* const pShadowMat = ppShadowMats[nMatFlags];
							if ((nMatFlags & 2u) != 0 && pOrigMat != pPrevCutoutMat)
							{
								if (pPrevCutoutMat != nullptr)
									break;
								pPrevCutoutMat = pOrigMat;
								CallVFunc<void>(pShadowMat, 704, pOrigMat); // Copy alpha-test texture vars
							}
							t_Meshes[m].pMaterial = pShadowMat;
							t_Meshes[m].pCubemapMaterial = nullptr;
							++m;
						}

						if (bQueuedMainThread)
						{
							pSlot->nonRtShadowInsts.push_back(t_Instances);
							pSlot->nonRtShadowMeshes.emplace_back(
								t_Meshes.begin() + nGroupStart,
								t_Meshes.begin() + m);
							CallVFunc<void>(
								pRenderCtx, 1416,
								static_cast<uint32>(pSlot->nonRtShadowInsts.back().size()),
								pSlot->nonRtShadowInsts.back().data(),
								m - nGroupStart,
								pSlot->nonRtShadowMeshes.back().data());
						}
						else
						{
							CallVFunc<void>(
								pRenderCtx, 1416,
								static_cast<uint32>(t_Instances.size()),
								t_Instances.data(),
								m - nGroupStart,
								&t_Meshes[nGroupStart]);
						}
						++nDrawCalls;
						nGroupStart = m;
					}
				}
			}
		}

		m_nLastShadowDrawCalls.store(nDrawCalls, std::memory_order_relaxed);

		CallVFunc<void>(pRenderCtx, 24); // EndRender
		CallVFunc<void>(pRenderCtx, 8);  // Release
	}

	bool EnumerateShadowCasters(
		const float flMinRadius,
		const float* const pClipMins,
		const float* const pClipMaxs,
		const WideStaticShadowCallback_t pfnCallback,
		void* const pUser) const
	{
		if (!IsLoaded() || IsDedicated() || !pfnCallback || m_Props.empty())
			return false;

		void* const pStudioRender = s_ppStudioRender ? *s_ppStudioRender : nullptr;
		void* const pMDLCache = s_ppMDLCache ? *s_ppMDLCache : nullptr;
		if (!pStudioRender || !pMDLCache)
			return false;

		const float flMinDiagSq = (flMinRadius * 2.0f) * (flMinRadius * 2.0f);

		// Group shadow-casting instances by (modelIndex << 8 | skin).
		std::unordered_map<uint32, std::vector<float>> groups;
		groups.reserve(m_Models.size());

		for (uint32 i = 0; i < m_nProps; ++i)
		{
			const WideRenderProp_t& wp = m_Props[i];
			if (wp.shadowInclude == 0)
				continue;

			const WPropBounds_t& b = m_Bounds[i];
			const float dx = b.maxs[0] - b.mins[0];
			const float dy = b.maxs[1] - b.mins[1];
			const float dz = b.maxs[2] - b.mins[2];
			if ((dx * dx + dy * dy + dz * dz) < flMinDiagSq)
				continue;

			if (pClipMins && pClipMaxs)
			{
				if (b.maxs[0] < pClipMins[0] || b.mins[0] > pClipMaxs[0] ||
					b.maxs[1] < pClipMins[1] || b.mins[1] > pClipMaxs[1] ||
					b.maxs[2] < pClipMins[2] || b.mins[2] > pClipMaxs[2])
					continue;
			}

			const uint32 key = (static_cast<uint32>(wp.modelIndex) << 8) | wp.skin;
			std::vector<float>& mats = groups[key];
			const float* const pMat = &wp.modelToWorld[0][0];
			mats.insert(mats.end(), pMat, pMat + 12);
		}

		for (const auto& kv : groups)
		{
			const uint16 nModelIdx = static_cast<uint16>(kv.first >> 8);
			const uint8 nSkin = static_cast<uint8>(kv.first & 0xFFu);
			if (nModelIdx >= m_Models.size() || !m_Models[nModelIdx].bValidStudio)
				continue;

			const WideModelCache_t& mc = m_Models[nModelIdx];
			const void* const pStudioHdr = CallVFunc<const void*>(pMDLCache, 176, static_cast<uint32>(mc.nStudioHandle));
			const void* const pHwData = CallVFunc<const void*>(pMDLCache, 184, static_cast<uint32>(mc.nStudioHandle));
			if (!pStudioHdr || !pHwData)
				continue;

			const auto* pHw = static_cast<const studiohwdata_t*>(pHwData);
			if (!pHw->m_pLODs || pHw->m_NumLODs <= 0)
				continue;

			const int nRootLod = std::clamp(pHw->m_RootLOD, 0, pHw->m_NumLODs - 1);
			int nValidLods = pHw->m_NumLODs;
			const auto* pLastLod = reinterpret_cast<const uint8*>(pHw->m_pLODs) + static_cast<size_t>(nValidLods - 1) * 64;
			if (nValidLods > 1 && *reinterpret_cast<const float*>(pLastLod + 24) < 0.0f)
				--nValidLods;

			// Use coarsest valid LOD for the whole-map static sun shadow map (fast + watertight).
			const int nLod = std::max(nRootLod, nValidLods - 1);
			const uint32 nCount = static_cast<uint32>(kv.second.size() / 12);
			if (nCount == 0)
				continue;

			WideStaticShadowModelBatch_t batch{};
			batch.pStudioHdr = pStudioHdr;
			batch.pHwData = pHwData;
			batch.nLod = nLod;
			batch.nSkin = nSkin;
			batch.pMatrices = kv.second.data();
			batch.nInstanceCount = nCount;
			pfnCallback(pUser, pStudioRender, batch);
		}

		return true;
	}

	void PrintStatus() const
	{
		Msg(eDLL_T::ENGINE,
			"WideStaticProps: loaded=%d map='%s' props=%u models=%zu solid=%zu bvhNodes=%u cellTree=%zu/%zu csmTree=%zu/%zu\n"
			"  main view: candidates=%u drawn=%u batches=%u drawCalls=%u (budget=%d)\n"
			"  CSM view:  candidates=%u drawn=%u batches=%u drawCalls=%u (budget=%d)\n",
			IsLoaded() ? 1 : 0, m_szLoadedMap, m_nProps, m_Models.size(), m_SolidProps.size(), m_SolidBvh.NodeCount(),
			m_CellNodes.size(), m_CellRefs.size(), m_CsmNodes.size(), m_CsmRefs.size(),
			m_nLastMainCandidates.load(std::memory_order_relaxed),
			m_nLastMainDrawn.load(std::memory_order_relaxed),
			m_nLastMainBatches.load(std::memory_order_relaxed),
			m_nLastOpaqueDrawCalls.load(std::memory_order_relaxed),
			r_wideprops_budget.GetInt(),
			m_nLastCsmCandidates.load(std::memory_order_relaxed),
			m_nLastCsmDrawn.load(std::memory_order_relaxed),
			m_nLastCsmBatches.load(std::memory_order_relaxed),
			m_nLastShadowDrawCalls.load(std::memory_order_relaxed),
			r_wideprops_shadow_budget.GetInt());
	}

private:
	static void SetDefaultLightingBlock(WideLightingBlock_t& out)
	{
		memset(out.data, 0, sizeof(out.data));
		const float flOne = 1.0f;
		memcpy(out.data + 0x0C, &flOne, sizeof(flOne));
		memcpy(out.data + 0x1C, &flOne, sizeof(flOne));
		memcpy(out.data + 0x2C, &flOne, sizeof(flOne));
	}

	void AddDLightByte(const uint32 nPropIdx, const uint8 nLightByte)
	{
		uint8* const pSlots = m_Lighting[nPropIdx].data + 0x4C;
		uint32 nCur = 0;
		memcpy(&nCur, pSlots, 4);
		if (nCur == 0)
			m_DirtyDLightProps.push_back(nPropIdx);

		for (int s = 0; s < 4; ++s)
		{
			if (pSlots[s] == nLightByte)
				return;
			if (pSlots[s] == 0)
			{
				pSlots[s] = nLightByte;
				return;
			}
		}
	}

	WideViewSlot_t& ClaimSlot()
	{
		const uint32 idx = m_nNextSlot.fetch_add(1, std::memory_order_acq_rel) & (VIEW_RING_SIZE - 1);
		WideViewSlot_t& slot = m_ViewSlots[idx];
		slot.bReady.store(false, std::memory_order_relaxed);
		slot.pView.store(0, std::memory_order_release);
		return slot;
	}

	WideViewSlot_t* FindSlotForView(void* pView)
	{
		const uintptr_t target = reinterpret_cast<uintptr_t>(pView);
		const uint32 head = m_nNextSlot.load(std::memory_order_acquire);
		for (uint32 d = 1; d <= VIEW_RING_SIZE; ++d)
		{
			WideViewSlot_t& slot = m_ViewSlots[(head - d) & (VIEW_RING_SIZE - 1)];
			if (slot.pView.load(std::memory_order_acquire) == target)
				return &slot;
		}
		return nullptr;
	}

	WideViewSlot_t* FindReadySlotForViewMut(void* pView)
	{
		const uintptr_t target = reinterpret_cast<uintptr_t>(pView);
		const uint32 head = m_nNextSlot.load(std::memory_order_acquire);
		for (uint32 d = 1; d <= VIEW_RING_SIZE; ++d)
		{
			WideViewSlot_t& slot = m_ViewSlots[(head - d) & (VIEW_RING_SIZE - 1)];
			if (slot.pView.load(std::memory_order_acquire) == target &&
				slot.bReady.load(std::memory_order_acquire))
			{
				return &slot;
			}
		}
		return nullptr;
	}

	std::atomic<bool> m_bLoaded{ false };
	std::mutex m_LoadMutex;
	char m_szLoadedMap[MAX_PATH]{};
	uint32 m_nProps = 0;
	uint32 m_nCells = 0;

	std::vector<WideModelCache_t> m_Models;
	std::vector<WideRenderProp_t> m_Props;
	std::vector<WideLightingBlock_t> m_Lighting;
	std::vector<WPropBounds_t> m_Bounds;
	std::vector<WAabbNode_t> m_CellNodes;
	std::vector<uint32> m_CellRefs;
	std::vector<WAabbNode_t> m_CsmNodes;
	std::vector<uint32> m_CsmRefs;

	std::vector<WideSolidProp_t> m_SolidProps;
	std::vector<float> m_SolidRadii;
	WideSolidBvh m_SolidBvh;

	std::vector<void*> m_PerFrameMaterials;
	std::vector<uint32> m_DirtyDLightProps;

	WideViewSlot_t m_ViewSlots[VIEW_RING_SIZE];
	std::atomic<uint32> m_nNextSlot{ 0 };

	std::atomic<uint32> m_nLastMainCandidates{ 0 };
	std::atomic<uint32> m_nLastMainDrawn{ 0 };
	std::atomic<uint32> m_nLastMainBatches{ 0 };
	std::atomic<uint32> m_nLastOpaqueDrawCalls{ 0 };
	std::atomic<uint32> m_nLastCsmCandidates{ 0 };
	std::atomic<uint32> m_nLastCsmDrawn{ 0 };
	std::atomic<uint32> m_nLastCsmBatches{ 0 };
	std::atomic<uint32> m_nLastShadowDrawCalls{ 0 };
};

static CWideStaticPropMgr s_WideMgr;

//-----------------------------------------------------------------------------
// Helper: read IHandleEntity::GetRefEHandle() safely
//-----------------------------------------------------------------------------
inline uint32 ReadEntityRefHandle(void* pEntity)
{
	if (!pEntity)
		return 0xFFFFFFFFu;
	auto** pVtable = *reinterpret_cast<void***>(pEntity);
	auto fnGetRef = reinterpret_cast<const uint32* (__fastcall*)(void*)>(pVtable[2]); // slot 2 = +0x10
	const uint32* pHandle = fnGetRef(pEntity);
	return pHandle ? *pHandle : 0xFFFFFFFFu;
}

//-----------------------------------------------------------------------------
// Cloned CStaticPropMgr vtable overrides
//-----------------------------------------------------------------------------

// Primary vtable (this = mgr + 0)
static void* __fastcall Wide_Primary_GetStaticProp(void* pMgr, void* pEntity)
{
	if (pEntity && s_WideMgr.IsLoaded())
	{
		const uint32 nTag = ReadEntityRefHandle(pEntity);
		if (IsWidePropTag(nTag))
		{
			WideSolidProp_t* pProp = s_WideMgr.GetSolidPropBySolidIdx(DecodeWidePropTag(nTag));
			return pProp ? reinterpret_cast<uint8*>(pProp) + 8 : nullptr;
		}
	}
	auto fnOrig = reinterpret_cast<void* (__fastcall*)(void*, void*)>(s_pOrigPrimaryVtable[6]);
	return fnOrig(pMgr, pEntity);
}

static bool __fastcall Wide_Primary_IsStaticPropHandle(void* pMgr, const uint32* pHandle)
{
	if (pHandle && IsWidePropTag(*pHandle))
		return true;
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, const uint32*)>(s_pOrigPrimaryVtable[10]);
	return fnOrig(pMgr, pHandle);
}

static bool __fastcall Wide_Primary_IsStaticPropEnt(void* pMgr, void* pEntity)
{
	if (pEntity && s_WideMgr.IsLoaded())
	{
		const uint32 nTag = ReadEntityRefHandle(pEntity);
		if (IsWidePropTag(nTag))
			return true;
	}
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, void*)>(s_pOrigPrimaryVtable[11]);
	return fnOrig(pMgr, pEntity);
}

static int32 __fastcall Wide_Primary_GetStaticPropIndex(void* pMgr, void* pEntity)
{
	if (pEntity && s_WideMgr.IsLoaded())
	{
		const uint32 nTag = ReadEntityRefHandle(pEntity);
		if (IsWidePropTag(nTag))
			return WIDE_PROP_INDEX_BASE + static_cast<int32>(DecodeWidePropTag(nTag));
	}
	auto fnOrig = reinterpret_cast<int32(__fastcall*)(void*, void*)>(s_pOrigPrimaryVtable[12]);
	return fnOrig(pMgr, pEntity);
}

// Client vtable (this = mgr + 8)
static int64 __fastcall Wide_Client_CreateVPhysics(void* pMgrSub8, void* pPhysEnv, void* pDefaults, void* pGameData)
{
	auto fnOrig = reinterpret_cast<int64(__fastcall*)(void*, void*, void*, void*)>(s_pOrigClientVtable[0]);
	const int64 nRet = fnOrig(pMgrSub8, pPhysEnv, pDefaults, pGameData);
	s_WideMgr.CreateVPhysics(pPhysEnv, pDefaults, pGameData);
	return nRet;
}

static bool __fastcall Wide_Client_IsStaticPropHandle(void* pMgrSub8, const uint32* pHandle)
{
	if (pHandle && IsWidePropTag(*pHandle))
		return true;
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, const uint32*)>(s_pOrigClientVtable[2]);
	return fnOrig(pMgrSub8, pHandle);
}

static bool __fastcall Wide_Client_IsStaticPropEnt(void* pMgrSub8, void* pEntity)
{
	if (pEntity && s_WideMgr.IsLoaded())
	{
		const uint32 nTag = ReadEntityRefHandle(pEntity);
		if (IsWidePropTag(nTag))
			return true;
	}
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, void*)>(s_pOrigClientVtable[3]);
	return fnOrig(pMgrSub8, pEntity);
}

static void* __fastcall Wide_Client_GetStaticPropByIndex(void* pMgrSub8, const int32 nIndex)
{
	if (nIndex >= WIDE_PROP_INDEX_BASE && s_WideMgr.IsLoaded())
	{
		WideSolidProp_t* pProp = s_WideMgr.GetSolidPropBySolidIdx(static_cast<uint32>(nIndex - WIDE_PROP_INDEX_BASE));
		return pProp ? reinterpret_cast<uint8*>(pProp) + 8 : nullptr;
	}
	auto fnOrig = reinterpret_cast<void* (__fastcall*)(void*, int32)>(s_pOrigClientVtable[4]);
	return fnOrig(pMgrSub8, nIndex);
}

static void* __fastcall Wide_Client_BuildDrawList(void* pMgrSub8, const uint32 nTaskId, void* pView)
{
	auto fnOrig = reinterpret_cast<void* (__fastcall*)(void*, uint32, void*)>(s_pOrigClientVtable[9]);
	void* const pRet = fnOrig(pMgrSub8, nTaskId, pView);
	s_WideMgr.BuildViewDrawList(pView);
	return pRet;
}

static void* __fastcall Wide_Client_DrawBatch(void* pMgrSub8, void* pView, const int nClassMask)
{
	auto fnOrig = reinterpret_cast<void* (__fastcall*)(void*, void*, int)>(s_pOrigClientVtable[10]);
	void* const pRet = fnOrig(pMgrSub8, pView, nClassMask);
	// When r_staticprops_rt != 0, DrawBatchRT (0x1BE910) draws on the render thread instead.
	if (GetEngineCvarInt(s_ppCvarStaticPropsRT, 1) == 0)
		s_WideMgr.DrawViewOpaque(pView, static_cast<uint8>(nClassMask), true);
	return pRet;
}

static int64 __fastcall Wide_Client_DrawShadow(void* pMgrSub8, void* pView, const int nFlags)
{
	auto fnOrig = reinterpret_cast<int64(__fastcall*)(void*, void*, int)>(s_pOrigClientVtable[12]);
	const int64 nRet = fnOrig(pMgrSub8, pView, nFlags);
	// When r_staticprops_rt != 0, DrawShadowRT (0x1BFD50) draws on the render thread instead.
	if (GetEngineCvarInt(s_ppCvarStaticPropsRT, 1) == 0)
		s_WideMgr.DrawViewShadow(pView, static_cast<uint32>(nFlags), true);
	return nRet;
}

static void __fastcall Wide_Client_PerFrameRefresh(void* pMgrSub8)
{
	auto fnOrig = reinterpret_cast<void(__fastcall*)(void*)>(s_pOrigClientVtable[13]);
	fnOrig(pMgrSub8);
	s_WideMgr.RefreshPerFrameMaterials();
}

// Server vtable (this = mgr + 16)
static int64 __fastcall Wide_Server_CreateVPhysics(void* pMgrSub16, void* pPhysEnv, void* pDefaults, void* pGameData)
{
	auto fnOrig = reinterpret_cast<int64(__fastcall*)(void*, void*, void*, void*)>(s_pOrigServerVtable[0]);
	const int64 nRet = fnOrig(pMgrSub16, pPhysEnv, pDefaults, pGameData);
	s_WideMgr.CreateVPhysics(pPhysEnv, pDefaults, pGameData);
	return nRet;
}

static bool __fastcall Wide_Server_IsStaticPropHandle(void* pMgrSub16, const uint32* pHandle)
{
	if (pHandle && IsWidePropTag(*pHandle))
		return true;
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, const uint32*)>(s_pOrigServerVtable[2]);
	return fnOrig(pMgrSub16, pHandle);
}

static bool __fastcall Wide_Server_IsStaticPropEnt(void* pMgrSub16, void* pEntity)
{
	if (pEntity && s_WideMgr.IsLoaded())
	{
		const uint32 nTag = ReadEntityRefHandle(pEntity);
		if (IsWidePropTag(nTag))
			return true;
	}
	auto fnOrig = reinterpret_cast<bool(__fastcall*)(void*, void*)>(s_pOrigServerVtable[3]);
	return fnOrig(pMgrSub16, pEntity);
}

static void* __fastcall Wide_Server_GetStaticPropByIndex(void* pMgrSub16, const int32 nIndex)
{
	if (nIndex >= WIDE_PROP_INDEX_BASE && s_WideMgr.IsLoaded())
	{
		WideSolidProp_t* pProp = s_WideMgr.GetSolidPropBySolidIdx(static_cast<uint32>(nIndex - WIDE_PROP_INDEX_BASE));
		return pProp ? reinterpret_cast<uint8*>(pProp) + 8 : nullptr;
	}
	auto fnOrig = reinterpret_cast<void* (__fastcall*)(void*, int32)>(s_pOrigServerVtable[4]);
	return fnOrig(pMgrSub16, nIndex);
}

static void WideStaticProps_InstallVtables()
{
	if (!s_pStaticPropMgrRaw)
		return;

	auto** ppMgrVptrs = reinterpret_cast<void***>(s_pStaticPropMgrRaw);

	memcpy(s_ClonedPrimaryVtable, s_pOrigPrimaryVtable, sizeof(s_ClonedPrimaryVtable));
	s_ClonedPrimaryVtable[6] = reinterpret_cast<void*>(&Wide_Primary_GetStaticProp);
	s_ClonedPrimaryVtable[10] = reinterpret_cast<void*>(&Wide_Primary_IsStaticPropHandle);
	s_ClonedPrimaryVtable[11] = reinterpret_cast<void*>(&Wide_Primary_IsStaticPropEnt);
	s_ClonedPrimaryVtable[12] = reinterpret_cast<void*>(&Wide_Primary_GetStaticPropIndex);

	memcpy(s_ClonedClientVtable, s_pOrigClientVtable, sizeof(s_ClonedClientVtable));
	s_ClonedClientVtable[0] = reinterpret_cast<void*>(&Wide_Client_CreateVPhysics);
	s_ClonedClientVtable[2] = reinterpret_cast<void*>(&Wide_Client_IsStaticPropHandle);
	s_ClonedClientVtable[3] = reinterpret_cast<void*>(&Wide_Client_IsStaticPropEnt);
	s_ClonedClientVtable[4] = reinterpret_cast<void*>(&Wide_Client_GetStaticPropByIndex);
	s_ClonedClientVtable[9] = reinterpret_cast<void*>(&Wide_Client_BuildDrawList);
	s_ClonedClientVtable[10] = reinterpret_cast<void*>(&Wide_Client_DrawBatch);
	s_ClonedClientVtable[12] = reinterpret_cast<void*>(&Wide_Client_DrawShadow);
	s_ClonedClientVtable[13] = reinterpret_cast<void*>(&Wide_Client_PerFrameRefresh);

	memcpy(s_ClonedServerVtable, s_pOrigServerVtable, sizeof(s_ClonedServerVtable));
	s_ClonedServerVtable[0] = reinterpret_cast<void*>(&Wide_Server_CreateVPhysics);
	s_ClonedServerVtable[2] = reinterpret_cast<void*>(&Wide_Server_IsStaticPropHandle);
	s_ClonedServerVtable[3] = reinterpret_cast<void*>(&Wide_Server_IsStaticPropEnt);
	s_ClonedServerVtable[4] = reinterpret_cast<void*>(&Wide_Server_GetStaticPropByIndex);

	ppMgrVptrs[0] = s_ClonedPrimaryVtable;
	ppMgrVptrs[1] = s_ClonedClientVtable;
	ppMgrVptrs[2] = s_ClonedServerVtable;
}

} // anonymous namespace

//-----------------------------------------------------------------------------
// Engine inline hooks
//-----------------------------------------------------------------------------

DECLARE_HOOK(WideProps_Unserialize,
	"engine.dll + 0x1BD510 : 48 8B C4 55 57 41 56 48 8D 68 A1 48 81 EC 90 00 00 00 48 C7 45 D7 FE FF",
	[](auto& hook, void* pMgr) -> void
{
	hook.Original(pMgr);
	s_WideMgr.LoadForCurrentLevel();
});

DECLARE_HOOK(WideProps_LevelInitClient,
	"engine.dll + 0x1BD8D0 : 40 53 48 83 EC 20 80 3D 9B AA 7D 02 00 48 8B D9 75 1D 44 8B 41 68 8B 51",
	[](auto& hook, void* pMgr) -> int64
{
	const int64 nRet = hook.Original(pMgr);
	s_WideMgr.InitClientLighting();
	return nRet;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(WideProps_LevelShutdown,
	"engine.dll + 0x1BD830 : 40 53 48 83 EC 20 80 79 60 00 48 8B D9 74 7B 80 79 61 00 48 89 74 24 30",
	[](auto& hook, void* pMgr) -> void
{
	s_WideMgr.Unload();
	hook.Original(pMgr);
});

DECLARE_HOOK(WideProps_DrawBatchRT,
	"engine.dll + 0x1BE910 : 44 89 44 24 18 48 89 4C 24 08 53 55 56 57 41 54 41 55 41 56 41 57 B8 88",
	[](auto& hook, void* pMgr, void* pView, uint8 nClassMask) -> void
{
	hook.Original(pMgr, pView, nClassMask);
	s_WideMgr.DrawViewOpaque(pView, nClassMask);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(WideProps_DrawShadowRT,
	"engine.dll + 0x1BFD50 : 48 8B C4 44 89 40 18 48 89 50 10 48 89 48 08 53 55 56 57 41 54 41 55 41",
	[](auto& hook, void* pMgr, void* pView, int nFlags) -> int64
{
	const int64 nRet = hook.Original(pMgr, pView, nFlags);
	s_WideMgr.DrawViewShadow(pView, static_cast<uint32>(nFlags));
	return nRet;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(WideProps_DLightUpdate,
	"engine.dll + 0xD3050 : 40 53 55 56 57 41 54 41 55 41 57 48 83 EC 30 48 8B 05 9A 5B 60 00 48 8B",
	[](auto& hook, int64 a1, char* a2) -> int64
{
	const int64 nRet = hook.Original(a1, a2);
	s_WideMgr.UpdateDynamicLights();
	return nRet;
}, [] { return !IsDedicated(); });

// CSpatialPartition enumeration hooks (static props use list mask 0x65 = 101)
constexpr uint32 STATIC_PROP_PARTITION_MASK = 0x65u;

DECLARE_HOOK(WideProps_SpatialEnumBox,
	"engine.dll + 0x1B9B70 : 40 53 55 56 57 48 83 EC 38 4C 89 64 24 60 F7 C2 AC 53 00 00 4C 89 6C 24",
	[](auto& hook, void* pPart, uint32 nListMask, const float* pMins, const float* pMaxs, int bCoarse, IPartitionEnumeratorRaw_t* pIter) -> int64
{
	const int64 nRet = hook.Original(pPart, nListMask, pMins, pMaxs, bCoarse, pIter);
	if ((nListMask & STATIC_PROP_PARTITION_MASK) != 0 && s_WideMgr.IsLoaded())
		s_WideMgr.EnumerateSolidBox(pMins, pMaxs, pIter);
	return nRet;
});

DECLARE_HOOK(WideProps_SpatialEnumSphere,
	"engine.dll + 0x1B9C50 : 48 8B C4 48 89 58 20 55 56 57 48 83 EC 60 4C 89 60 08 F7 C2 AC 53 00 00",
	[](auto& hook, void* pPart, uint32 nListMask, const float* pCenter, float flRadius, int bCoarse, IPartitionEnumeratorRaw_t* pIter) -> int64
{
	const int64 nRet = hook.Original(pPart, nListMask, pCenter, flRadius, bCoarse, pIter);
	if ((nListMask & STATIC_PROP_PARTITION_MASK) != 0 && s_WideMgr.IsLoaded())
		s_WideMgr.EnumerateSolidSphere(pCenter, flRadius, pIter);
	return nRet;
});

DECLARE_HOOK(WideProps_SpatialEnumRay,
	"engine.dll + 0x1B9DA0 : 48 89 5C 24 20 56 57 41 56 48 83 EC 30 48 89 6C 24 50 F7 C2 AC 53 00 00",
	[](auto& hook, void* pPart, uint32 nListMask, const EngineRay_t* pRay, int bCoarse, IPartitionEnumeratorRaw_t* pIter) -> int64
{
	const int64 nRet = hook.Original(pPart, nListMask, pRay, bCoarse, pIter);
	if ((nListMask & STATIC_PROP_PARTITION_MASK) != 0 && s_WideMgr.IsLoaded())
		s_WideMgr.EnumerateSolidRay(pRay, pIter);
	return nRet;
});

DECLARE_HOOK(WideProps_SpatialEnumPoint,
	"engine.dll + 0x1B9E70 : 48 89 5C 24 20 56 57 41 56 48 83 EC 30 48 89 6C 24 50 F7 C2 AC 53 00 00",
	[](auto& hook, void* pPart, uint32 nListMask, const float* pPoint, int bCoarse, IPartitionEnumeratorRaw_t* pIter) -> void
{
	hook.Original(pPart, nListMask, pPoint, bCoarse, pIter);
	if ((nListMask & STATIC_PROP_PARTITION_MASK) != 0 && s_WideMgr.IsLoaded())
		s_WideMgr.EnumerateSolidPoint(pPoint, pIter);
});

//-----------------------------------------------------------------------------
// Client view capture hooks (capture frustum / CSM planes synchronously before WT_AsyncCall)
//-----------------------------------------------------------------------------
DECLARE_HOOK(WideProps_ClientMainViewWork,
	"client.dll + 0x26A450 : 48 8B C4 48 89 58 20 4C 89 40 18 48 89 50 10 89 48 08 55 56 57 41 54 41",
	[](auto& hook, uint32 nSlot, void* pJob, void* pExternalMask) -> int64
{
	if (!pExternalMask && pJob && s_WideMgr.IsLoaded() && s_bClientBound.load(std::memory_order_acquire))
	{
		const auto* pJobBytes = reinterpret_cast<const uint8*>(pJob);
		void* const pView1 = *reinterpret_cast<void* const*>(pJobBytes + 0x150);
		if (pView1 && s_pClientViewOrigin && s_pClientSidePlanes)
		{
			__m128 planes4[4] = {
				s_pClientSidePlanes[0], s_pClientSidePlanes[1],
				s_pClientSidePlanes[2], s_pClientSidePlanes[3],
			};
			s_WideMgr.CaptureMainView(pView1, *s_pClientViewOrigin, planes4);
		}
		// Secondary view (3D skybox) if active in this job
		if (*reinterpret_cast<const uint32*>(pJobBytes + 320) != 0)
		{
			void* const pView2 = *reinterpret_cast<void* const*>(pJobBytes + 82704);
			if (pView2)
				s_WideMgr.CaptureCellMaskView(pView2);
		}
	}
	return hook.Original(nSlot, pJob, pExternalMask);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(WideProps_ClientFrustumView,
	"client.dll + 0x26DBE0 : 48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 20",
	[](auto& hook, uint32 nSlot, void* pJob, const uint64* pCellNodeMask, const void* pPlanes288) -> int64
{
	if (pJob && s_WideMgr.IsLoaded())
	{
		void* const pView = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8*>(pJob) + 0x150);
		if (pView)
			s_WideMgr.CaptureFrustumView(pView, pPlanes288, pCellNodeMask);
	}
	return hook.Original(nSlot, pJob, pCellNodeMask, pPlanes288);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(WideProps_ClientCsmView,
	"client.dll + 0x26E0E0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 55 41 56",
	[](auto& hook, int nSlot, void* pJob, void* pCsm, const void* pCascadeCellMask, const void* pPlanes288) -> int64
{
	if (pJob && s_WideMgr.IsLoaded())
	{
		void* const pView = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8*>(pJob) + 0x150);
		if (pView)
			s_WideMgr.CaptureCsmView(pView, pPlanes288);
	}
	return hook.Original(nSlot, pJob, pCsm, pCascadeCellMask, pPlanes288);
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// ConCommand & Public API
//-----------------------------------------------------------------------------
static void WideStaticProps_Status_f(const CCommand& /*args*/)
{
	s_WideMgr.PrintStatus();
}

static ConCommand r_wideprops_status("r_wideprops_status", WideStaticProps_Status_f,
	"Print status and per-frame telemetry of the 32-bit-wide static prop system", FCVAR_NONE);

void WideStaticProps_RescaleFade(const float flRatioSq)
{
	s_WideMgr.RescaleFade(flRatioSq);
}

bool WideStaticProps_IsLoaded()
{
	return s_WideMgr.IsLoaded();
}

uint32 WideStaticProps_GetPropCount()
{
	return s_WideMgr.GetPropCount();
}

bool WideStaticProps_EnumerateShadowCasters(
	const float flMinRadius,
	const float* const pClipMins,
	const float* const pClipMaxs,
	const WideStaticShadowCallback_t pfnCallback,
	void* const pUser)
{
	return s_WideMgr.EnumerateShadowCasters(flMinRadius, pClipMins, pClipMaxs, pfnCallback, pUser);
}

//-----------------------------------------------------------------------------
// Module Bindings
//-----------------------------------------------------------------------------
ON_DLL_LOAD("engine.dll", WideStaticPropsEngineBindings, [](CModule& module)
{
	s_pStaticPropMgrRaw = module.Offset(0x6DD590).RCast<void*>();
	s_pOrigPrimaryVtable = module.Offset(0x56B2F0).RCast<void**>();
	s_pOrigClientVtable = module.Offset(0x56B228).RCast<void**>();
	s_pOrigServerVtable = module.Offset(0x56B378).RCast<void**>();
	s_pStaticPropPrimaryVtable = module.Offset(0x56B2A0).RCast<void*>();
	s_pStaticPropColVtable = module.Offset(0x56B3B0).RCast<void*>();

	s_ppWorldData = module.Offset(0x6D8C00).RCast<uintptr_t*>();
	s_ppMDLCache = module.Offset(0x22FB690).RCast<void**>();
	s_ppMaterialSystem = module.Offset(0x22FB6A0).RCast<void**>();
	s_ppStudioRender = module.Offset(0x22FB6B0).RCast<void**>();
	s_ppPhysCollision = module.Offset(0x22EF538).RCast<void**>();

	s_ppCvarStaticPropsRT = module.Offset(0x6DDFA0).RCast<void**>();
	s_ppCvarLodSwitchScale = module.Offset(0x6CB4B0).RCast<void**>();
	s_ppCvarFadeRangeFrac = module.Offset(0x6DDCC0).RCast<void**>();
	s_ppCvarDefaultFadeScale = module.Offset(0x6DDA40).RCast<void**>();
	s_ppCvarDefaultFadeMin = module.Offset(0x6DE040).RCast<void**>();

	s_pActiveDLightMask = module.Offset(0x22EC780).RCast<uint32*>();
	s_pDLightRecords = module.Offset(0x2496FC0).RCast<const uint8*>();

	s_fnAngleMatrix = module.Offset(0x2672B0).RCast<FnAngleMatrix_t>();
	s_fnTransformAABB = module.Offset(0x267ED0).RCast<FnTransformAABB_t>();
	s_fnSetupLodCalc = module.Offset(0xD8C60).RCast<FnSetupLodCalc_t>();
	s_fnUnpackProbe = module.Offset(0xE9320).RCast<FnUnpackProbe_t>();
	s_fnNearestCubemap = module.Offset(0x19A5A0).RCast<FnNearestCubemap_t>();
	s_fnCreatePropVPhys = module.Offset(0x1BCAC0).RCast<FnCreatePropVPhys_t>();

	WideStaticProps_InstallVtables();
});

ON_DLL_LOAD_CLIENT("client.dll", WideStaticPropsClientBindings, [](CModule& module)
{
	s_pClientViewOrigin = module.Offset(0xE62C00).RCast<const __m128*>();
	s_pClientSidePlanes = module.Offset(0xE62C40).RCast<const __m128*>();
	s_fnClientBoxTest = Module_CheckedRVA(module, 0x26D7F0,
		"48 83 EC 48 48 8B 05 45 81 91 00 44 8B 48 64 41 F6 C1 04 74 07 33 C0 48").RCast<FnClientBoxTest_t>();
	s_bClientBound.store(true, std::memory_order_release);
});
