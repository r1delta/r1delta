//=============================================================================//
//
// Purpose: Model LOD selection when no LOD switch distance matches.
//
// CModelRenderSystem::ComputeModelLODs compares the squared distance of each
// model instance against eight LOD switch distances and takes the first one
// it is below ('bsf' over the compare mask). Unused slots hold FLT_MAX, so the
// mask is only empty for a NaN or infinite distance (an instance at a
// non-finite origin); the stock default is then 32, which is packed into the
// instance's LOD bits and reaches studiorender as an unchecked index into
// studiohwdata_t::m_pLODs. The default becomes the model's root LOD.
//
// -----------------------------------------------------------------------------
// See docs/re/security.md (REND-33).
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/modelrendersystem.h"
#include "core/limitstats.h"
#include "tier1/cvar.h"

#include <algorithm>
#include <cmath>
// CModelRenderSystem::DrawModels (client.dll+0x20D1A0, this = 0xE61488 from
// its caller +0x33435B) sets up the bones of every model of the call in the
// CMemoryStack at client.dll+0xE61490 ('CModelRenderSystem::m_BoneToWorld'),
// then calls +0x20C7F0 with this - 0x18 to hand the model list to the studio
// renderer, and then frees the stack back to its base (+0x20D379). +0x20C7F0
// allocates nothing from the stack, so at its entry the stack holds the whole
// call's bone matrices. The caller passes rcx, edx, r8 and a dword at [rsp+20h].
static int64(*v_CModelRenderSystem__SubmitModels)(CModelRenderSystem* pRenderSystem, int nModels, void* pModelList, void* pUnused, int nFlags);

// The bone matrix stack (operand of 'lea rcx, [stack]' before CMemoryStack::Init
// in the static constructor +0x20AC70). CMemoryStack: +0x00 next allocation,
// +0x08 committed end, +0x10 allocation limit (base + reserve), +0x18 base.
static const uint8* g_pBoneToWorldStack;

// 'mov ecx, 20h; cmovnz ecx, eax' in CModelRenderSystem::ComputeModelLODs
// (client.dll+0x20B5D0): the LOD of a model instance is the first LOD switch
// distance its distance is below, found with 'bsf'; no match leaves 32.
static CMemory g_pComputeModelLODsNoMatchLod;

ON_DLL_LOAD_CLIENT("client.dll", VSecModelLodBindings, [](CModule&)
{
	g_pComputeModelLODsNoMatchLod = Module_CheckedRVA(g_ClientDll, 0x20B84A, "B9 20 00 00 00 0F 45 C8 81 63 18 FF FF FF 01");
	LogVarAdr("g_pComputeModelLODsNoMatchLod", g_pComputeModelLODsNoMatchLod);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VSecModelLodPatches, VSecModelLodBindings, [](CModule&)
{
	// 'mov ecx, 20h' is the no-match LOD. rdi points at the model's entry,
	// whose first member is its studiohwdata_t, and studiohwdata_t starts
	// with m_RootLOD. Moves leave the 'bsf' flags for the 'cmovnz' after it.
	g_pComputeModelLODsNoMatchLod.Patch({
		0x48, 0x8B, 0x0F, // mov rcx, [rdi]    ; studiohwdata_t*
		0x8B, 0x09        // mov ecx, [rcx]    ; m_RootLOD
	});
});

// CMemoryStack (CMemoryStack::Init +0x681A60): next allocation, committed end,
// allocation limit (base + reserve), base.
constexpr ptrdiff_t MEMORY_STACK_NEXT_OFFSET = 0x00;
constexpr ptrdiff_t MEMORY_STACK_LIMIT_OFFSET = 0x10;
constexpr ptrdiff_t MEMORY_STACK_BASE_OFFSET = 0x18;

//-----------------------------------------------------------------------------
// Purpose: records the bone matrix bytes of the DrawModels call before its
//          stack is freed
//-----------------------------------------------------------------------------
int64 CModelRenderSystem::SubmitModels(const int nModels, void* const pModelList, void* const pUnused, const int nFlags)
{
	const uint8* const pStack = GetBoneToWorldStack();

	if (pStack == g_pBoneToWorldStack)
	{
		const uintp nNext = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_NEXT_OFFSET);
		const uintp nLimit = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_LIMIT_OFFSET);
		const uintp nBase = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_BASE_OFFSET);

		if (nBase && nNext >= nBase && nLimit >= nBase)
			LimitStats_Record(LimitStat_t::CLIENT_BONE_STACK, static_cast<int64>(nNext - nBase), static_cast<int64>(nLimit - nBase), nModels);
	}

	return v_CModelRenderSystem__SubmitModels(this, nModels, pModelList, pUnused, nFlags);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VLimitStatsBonesBindings, [](CModule&)
{
	// lea rcx, [stack]; call CMemoryStack::Init
	g_pBoneToWorldStack = Module_CheckedRVA(g_ClientDll, 0x20AD77, "48 8D 0D 12 67 C5 00 E8").ResolveRelativeAddress(3, 7).RCast<const uint8*>();
	LogVarAdr("g_pBoneToWorldStack", g_pBoneToWorldStack);
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VLimitStatsBones_v_CModelRenderSystem__SubmitModels, "client.dll + 0x20C7F0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30", &v_CModelRenderSystem__SubmitModels, &CModelRenderSystem::SubmitModels, [] { return LimitStats_Enabled(); });
/* ==== BONE MEMORY ===================================================================================================================================================== */
// The reserve size argument (r8d) of CMemoryStack::Init (client.dll+0x681A60)
// as the static constructor at client.dll+0x20AC70 passes it. Stock value
// 1 MiB, SDK value 8 MiB.
constexpr uint32 CLIENT_BONE_MEMORY_RESERVE_STOCK = 0x100000;
constexpr uint32 CLIENT_BONE_MEMORY_RESERVE_SDK = 0x800000;

// Start of the three argument loads in front of the call: 'mov r9d,8000h'
// (32 KiB commit step), 'mov r8d,100000h' (the reserve), 'lea rdx,[name]'.
// Only the 'mov r8d' is changed; see CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET.
inline CMemory g_pClientBoneMemoryArgs;
// The patched instruction, 'mov r8d, imm32' (41 B8 and the immediate), follows
// the 6-byte 'mov r9d, 8000h' at the start of the checked site
// (client.dll+0x20AD64): it is at client.dll+0x20AD6A, its immediate at +0x20AD6C.
constexpr ptrdiff_t CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET = 6;

static_assert(CLIENT_BONE_MEMORY_RESERVE_SDK > CLIENT_BONE_MEMORY_RESERVE_STOCK);
static_assert(CLIENT_BONE_MEMORY_RESERVE_SDK % 0x8000 == 0, "the reserve is a multiple of the 32 KiB commit step");

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VClientBoneMemoryBindings, [](CModule&)
{
	g_pClientBoneMemoryArgs = Module_CheckedRVA(g_ClientDll, 0x20AD64, "41 B9 00 80 00 00 41 B8 00 00 10 00 48 8D 15 59 5C 68 00");
	LogVarAdr("g_pClientBoneMemoryArgs", g_pClientBoneMemoryArgs);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VClientBoneMemoryPatches, VClientBoneMemoryBindings, [](CModule&)
{
	// This runs from the loader notification, before client.dll's entry
	// point. The static constructor at +0x20AC70 is reached from the
	// dynamic initializer at +0x33090 (an entry of the CRT initializer table
	// that the module's entry point runs), so it reads the patched bytes.
	//
	// 'mov r8d, 100000h' (41 B8 00 00 10 00) is the reserve of the
	// CMemoryStack for the per-view bone-to-world matrices; the stack is
	// reset after each DrawModels, and an allocation past the reserve is a
	// fatal error. Same length, no relocation in the immediate: only the
	// immediate changes to 800000h.
	g_pClientBoneMemoryArgs.Offset(CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET).Patch({
		0x41, 0xB8,
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 8),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 16),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 24) });

	DevMsg(eDLL_T::CLIENT, "Raised the client bone matrix memory from %u KiB to %u KiB\n",
		CLIENT_BONE_MEMORY_RESERVE_STOCK / 1024, CLIENT_BONE_MEMORY_RESERVE_SDK / 1024);
});

/* ==== SCALE-AWARE MODEL & STATIC PROP LOD SELECTION =================================================================================================================== */
// Stock TFO computes LOD switch distances once per model from studiohwdata_t::m_pLODs[i].m_SwitchPoint
// scaled by (r_lod_switch_scale * fovFactor * 13.8f), ignoring per-instance uniform scale. On maps with
// heavily scaled props (e.g. Kings Canyon 5x-12x cliffs and rocks), scaled props drop to coarse LODs
// scale-times too close to the camera.
//
// Both static props (engine.dll+0x1BDDF0, CStaticPropMgr::BuildDrawLists) and entity studio models
// (client.dll+0x20B5D0, CModelRenderSystem::ComputeModelLODs) are updated to evaluate LOD selection
// using effectiveDistSq = distSq / (clampedScale * clampedScale), leaving scale == 1.0f untouched.

namespace
{
	constexpr float LOD_MIN_EFFECTIVE_SCALE = 0.25f;
	constexpr float LOD_UNITY_EPSILON = 1.0e-3f;
	constexpr float LOD_SWITCH_BASE_MULT = 13.8f;
	constexpr int LOD_MAX_SLOTS = 8;

	// Verified engine.dll CStaticProp layout (sub_1801BBE10, stride 288 = 0x120):
	//   +0x10 Vector m_Origin, +0x28 float m_flScale, +0x30 model_t* m_pModel
	constexpr size_t STATICPROP_STRIDE = 0x120;
	constexpr size_t STATICPROP_ORIGIN_OFFSET = 0x10;
	constexpr size_t STATICPROP_SCALE_OFFSET = 0x28;

	// Verified engine.dll IStaticPropMgrClient (CStaticPropMgr + 8, sub_1801BDDF0):
	//   +0x30 CStaticProp* m_StaticProps.Base(), +0x48 int m_StaticProps.Count()
	constexpr size_t STATICPROPMGR_PROPS_BASE_OFFSET = 0x30;
	constexpr size_t STATICPROPMGR_PROPS_COUNT_OFFSET = 0x48;

	// Verified engine.dll WorldPvsResults / static prop draw list (sub_1801BDDF0):
	//   +0x801C uint32 numBatches
	//   +0x8038 StaticPropBatch_t batches[] (stride 0x10)
	//   +0xC038 StaticPropVisEntry_t entries[] (stride 0x08)
	//   +0x2C038 float camOrigin[3], +0x2C044 float fovFactor
	constexpr size_t PVS_NUM_BATCHES_OFFSET = 0x801C;
	constexpr size_t PVS_BATCHES_OFFSET = 0x8038;
	constexpr size_t PVS_ENTRIES_OFFSET = 0xC038;
	constexpr size_t PVS_CAM_ORIGIN_OFFSET = 0x2C038;
	constexpr size_t PVS_FOV_FACTOR_OFFSET = 0x2C044;

	// Verified engine.dll model_t layout (sub_1801BDDF0 @ +0x1BE151):
	//   +0x110 int type (3 == mod_studio), +0x140 uint16 studioHandle (MDLHandle_t)
	constexpr size_t MODEL_TYPE_OFFSET = 0x110;
	constexpr int MODEL_TYPE_STUDIO = 3;
	constexpr size_t MODEL_STUDIO_HANDLE_OFFSET = 0x140;
	constexpr size_t MDLCACHE_GETHWDATA_VTABLE_OFFSET = 0xB8;

	// Verified studiohwdata_t / studioloddata_t layout (engine.dll+0xD8C60 & client.dll+0x20AA70):
	//   studiohwdata_t: +0x00 int m_RootLOD, +0x04 int m_NumLODs, +0x08 studioloddata_t* m_pLODs
	//   studioloddata_t (stride 0x40): +0x18 float m_SwitchPoint
	constexpr size_t STUDIOLOD_STRIDE = 0x40;
	constexpr size_t STUDIOLOD_SWITCHPOINT_OFFSET = 0x18;

	// Verified client.dll CModelRenderSystem::ComputeModelLODs structs (client.dll+0x20B5D0):
	//   ModelListByType_t (stride 0x48): +0x00 studiohdr_t*, +0x08 studiohwdata_t*, +0x20 ModelListNode_t*
	//   ModelListNode_t: +0x00 IClientRenderable*, +0x18 uint32 packed (bits 25..31 = LOD), +0x28 next*
	//   LODComputeInfo: +0x00 float origin[3], +0x0C float fovFactor
	constexpr size_t MODEL_LIST_STRIDE = 0x48;
	constexpr size_t MODEL_LIST_HWDATA_OFFSET = 0x08;
	constexpr size_t MODEL_LIST_FIRST_NODE_OFFSET = 0x20;
	constexpr size_t NODE_RENDERABLE_OFFSET = 0x00;
	constexpr size_t NODE_LOD_PACKED_OFFSET = 0x18;
	constexpr size_t NODE_NEXT_OFFSET = 0x28;
	constexpr uint32 NODE_LOD_MASK = 0x01FFFFFFu;
	constexpr int NODE_LOD_SHIFT = 25;

	// Verified client.dll IClientRenderable / C_BaseEntity / C_BaseAnimating offsets:
	//   IClientRenderable vtable: +0x00 GetIClientUnknown(), +0x08 GetRenderOrigin()
	//   IClientUnknown vtable: +0x38 GetBaseEntity()
	//   C_BaseEntity vtable: +0x160 GetBaseAnimating() (returns nullptr on C_BaseEntity, this on C_BaseAnimating)
	//   C_BaseAnimating: +0x1F90 (8080) float m_flModelScale (DT_BaseAnimating @ client.dll+0xD7262)
	constexpr size_t RENDERABLE_GET_UNKNOWN_VOFF = 0x00;
	constexpr size_t RENDERABLE_GET_ORIGIN_VOFF = 0x08;
	constexpr size_t UNKNOWN_GET_BASEENTITY_VOFF = 0x38;
	constexpr size_t BASEENTITY_GET_BASEANIMATING_VOFF = 0x160;
	constexpr size_t BASEANIMATING_MODEL_SCALE_OFFSET = 0x1F90;

	struct StudioHwDataView_t
	{
		int m_RootLOD;
		int m_NumLODs;
		const uint8* m_pLODs;
	};

	struct StaticPropBatch_t
	{
		const uint8* m_pModel;
		uint8 m_nSkin;
		uint8 m_nCubemap;
		uint16 m_nFirstEntry;
		uint16 m_nEndEntry;
		uint8 m_nLodMask;
		uint8 m_nFadingLodMask;
	};
	static_assert(sizeof(StaticPropBatch_t) == 0x10);

	struct StaticPropVisEntry_t
	{
		uint16 m_nPropIdx;
		uint8 m_nLod;
		uint8 m_bFading;
		float m_flFadeAlpha;
	};
	static_assert(sizeof(StaticPropVisEntry_t) == 0x08);

	struct LODComputeInfoView_t
	{
		float m_Origin[3];
		float m_flFovFactor;
	};

	// Engine static-prop LOD bindings (engine.dll).
	static int64(*v_CStaticPropMgr__BuildDrawLists)(void* pStaticPropMgrClient, uint32 nTaskId, uint8* pPvsResults);
	static void* const* g_ppEngineMdlCache = nullptr;
	static const uint8* const* g_ppEngineLodSwitchScaleCvar = nullptr;

	// Client model-render LOD bindings (client.dll).
	static void(*v_CModelRenderSystem__ComputeModelLODs)(void* pThis, int nModelCount, uint8* pModelList, void* pUnused, int nRenderMode, const LODComputeInfoView_t* pLodInfo);
	static const uint8* const* g_ppClientRLodCvar = nullptr;

	static float ReadConVarFloatOrDefault(const uint8* const* const ppCvar, const float flDefault)
	{
		if (!ppCvar || !*ppCvar)
			return flDefault;
		// ConVar::m_Value.m_fValue is at +0x60 in TFO (verified in engine.dll+0x1BDEDB and client.dll+0x20B75C).
		return *reinterpret_cast<const float*>(*ppCvar + 0x60);
	}

	static int ReadConVarIntOrDefault(const uint8* const* const ppCvar, const int nDefault)
	{
		if (!ppCvar || !*ppCvar)
			return nDefault;
		// ConVar::m_Value.m_nValue is at +0x64 in TFO (verified in client.dll+0x20B606).
		return *reinterpret_cast<const int*>(*ppCvar + 0x64);
	}

	// Mirrors engine.dll+0x0D8C60 / client.dll+0x20AA70: fills 8 squared LOD switch thresholds.
	static void ComputeLodSwitchDistancesSq(const StudioHwDataView_t* const pHwData, const float flScaleMult, float (&outStepsSq)[LOD_MAX_SLOTS])
	{
		for (int i = 0; i < LOD_MAX_SLOTS; ++i)
			outStepsSq[i] = FLT_MAX;

		int nLods = pHwData->m_NumLODs;
		if (nLods <= 0 || !pHwData->m_pLODs)
			return;

		const float flLastSwitch = *reinterpret_cast<const float*>(
			pHwData->m_pLODs + static_cast<size_t>(nLods - 1) * STUDIOLOD_STRIDE + STUDIOLOD_SWITCHPOINT_OFFSET);
		if (flLastSwitch < 0.0f)
			--nLods;

		const int nRoot = (std::min)((std::max)(pHwData->m_RootLOD, 0), LOD_MAX_SLOTS);
		for (int i = 0; i < nRoot; ++i)
			outStepsSq[i] = -FLT_MAX;

		const float flMetric = flScaleMult * LOD_SWITCH_BASE_MULT;
		const int nLimit = (std::min)(nLods - 1, LOD_MAX_SLOTS);
		for (int i = nRoot; i < nLimit; ++i)
		{
			const float flSwitch = *reinterpret_cast<const float*>(
				pHwData->m_pLODs + static_cast<size_t>(i + 1) * STUDIOLOD_STRIDE + STUDIOLOD_SWITCHPOINT_OFFSET);
			const float flDist = flMetric * flSwitch;
			outStepsSq[i] = flDist * flDist;
		}
	}

	static int SelectLodFromDistSq(const float flEffectiveDistSq, const float (&stepsSq)[LOD_MAX_SLOTS], const int nRootLod, const int nMaxLod)
	{
		if (!std::isfinite(flEffectiveDistSq))
			return nRootLod;

		for (int i = 0; i < LOD_MAX_SLOTS; ++i)
		{
			if (flEffectiveDistSq < stepsSq[i])
				return (std::min)((std::max)(i, nRootLod), nMaxLod);
		}

		return nRootLod;
	}

	static const StudioHwDataView_t* EngineGetStudioHwData(const uint8* const pModel)
	{
		if (!pModel || !g_ppEngineMdlCache || !*g_ppEngineMdlCache)
			return nullptr;
		if (*reinterpret_cast<const int*>(pModel + MODEL_TYPE_OFFSET) != MODEL_TYPE_STUDIO)
			return nullptr;

		const uint16 hStudio = *reinterpret_cast<const uint16*>(pModel + MODEL_STUDIO_HANDLE_OFFSET);
		if (hStudio == 0xFFFFu)
			return nullptr;

		void* const pMdlCache = *g_ppEngineMdlCache;
		const auto pVtable = *reinterpret_cast<void* const* const*>(pMdlCache);
		using GetHwDataFn = const StudioHwDataView_t* (*)(void*, uint16);
		const auto fnGetHwData = reinterpret_cast<GetHwDataFn>(
			*reinterpret_cast<void* const*>(reinterpret_cast<const uint8*>(pVtable) + MDLCACHE_GETHWDATA_VTABLE_OFFSET));
		return fnGetHwData(pMdlCache, hStudio);
	}

	static int64 StaticPropMgr_BuildDrawLists_Hook(void* const pStaticPropMgrClient, const uint32 nTaskId, uint8* const pPvsResults)
	{
		const int64 nRet = v_CStaticPropMgr__BuildDrawLists(pStaticPropMgrClient, nTaskId, pPvsResults);

		if (!pStaticPropMgrClient || !pPvsResults)
			return nRet;

		const uint32 nBatches = *reinterpret_cast<const uint32*>(pPvsResults + PVS_NUM_BATCHES_OFFSET);
		if (nBatches == 0)
			return nRet;

		const uint8* const pPropsBase = *reinterpret_cast<const uint8* const*>(
			reinterpret_cast<const uint8*>(pStaticPropMgrClient) + STATICPROPMGR_PROPS_BASE_OFFSET);
		const int nPropsCount = *reinterpret_cast<const int*>(
			reinterpret_cast<const uint8*>(pStaticPropMgrClient) + STATICPROPMGR_PROPS_COUNT_OFFSET);
		if (!pPropsBase || nPropsCount <= 0)
			return nRet;

		const float* const pCamOrigin = reinterpret_cast<const float*>(pPvsResults + PVS_CAM_ORIGIN_OFFSET);
		const float flFovFactor = *reinterpret_cast<const float*>(pPvsResults + PVS_FOV_FACTOR_OFFSET);
		const float flLodSwitchScale = ReadConVarFloatOrDefault(g_ppEngineLodSwitchScaleCvar, 1.0f);
		const float flScaleMult = flFovFactor * flLodSwitchScale;

		StaticPropBatch_t* const pBatches = reinterpret_cast<StaticPropBatch_t*>(pPvsResults + PVS_BATCHES_OFFSET);
		StaticPropVisEntry_t* const pEntries = reinterpret_cast<StaticPropVisEntry_t*>(pPvsResults + PVS_ENTRIES_OFFSET);

		for (uint32 b = 0; b < nBatches; ++b)
		{
			StaticPropBatch_t& batch = pBatches[b];
			if (batch.m_nFirstEntry >= batch.m_nEndEntry)
				continue;

			// Fast path: skip batches where every visible instance has unit scale.
			bool bHasScaled = false;
			for (uint32 e = batch.m_nFirstEntry; e < batch.m_nEndEntry; ++e)
			{
				const uint16 nPropIdx = pEntries[e].m_nPropIdx;
				if (nPropIdx >= static_cast<uint32>(nPropsCount))
					continue;

				const float flScale = *reinterpret_cast<const float*>(
					pPropsBase + static_cast<size_t>(nPropIdx) * STATICPROP_STRIDE + STATICPROP_SCALE_OFFSET);
				if (std::isfinite(flScale) && std::fabs(flScale - 1.0f) > LOD_UNITY_EPSILON)
				{
					bHasScaled = true;
					break;
				}
			}

			if (!bHasScaled)
				continue;

			const StudioHwDataView_t* const pHwData = EngineGetStudioHwData(batch.m_pModel);
			if (!pHwData || pHwData->m_NumLODs <= 1 || pHwData->m_RootLOD >= pHwData->m_NumLODs - 1)
				continue;

			float stepsSq[LOD_MAX_SLOTS];
			ComputeLodSwitchDistancesSq(pHwData, flScaleMult, stepsSq);
			const int nMaxLod = pHwData->m_NumLODs - 1;
			const int nRootLod = (std::min)((std::max)(pHwData->m_RootLOD, 0), nMaxLod);
			uint8 nNewLodMask = 0;
			uint8 nNewFadingLodMask = 0;

			for (uint32 e = batch.m_nFirstEntry; e < batch.m_nEndEntry; ++e)
			{
				StaticPropVisEntry_t& entry = pEntries[e];
				const uint16 nPropIdx = entry.m_nPropIdx;
				if (nPropIdx < static_cast<uint32>(nPropsCount))
				{
					const uint8* const pProp = pPropsBase + static_cast<size_t>(nPropIdx) * STATICPROP_STRIDE;
					const float flScale = *reinterpret_cast<const float*>(pProp + STATICPROP_SCALE_OFFSET);
					if (std::isfinite(flScale) && std::fabs(flScale - 1.0f) > LOD_UNITY_EPSILON)
					{
						const float flClampedScale = (std::max)(flScale, LOD_MIN_EFFECTIVE_SCALE);
						const float* const pOrigin = reinterpret_cast<const float*>(pProp + STATICPROP_ORIGIN_OFFSET);
						const float flDx = pCamOrigin[0] - pOrigin[0];
						const float flDy = pCamOrigin[1] - pOrigin[1];
						const float flDz = pCamOrigin[2] - pOrigin[2];
						const float flDistSq = flDx * flDx + flDy * flDy + flDz * flDz;
						const float flEffectiveDistSq = flDistSq / (flClampedScale * flClampedScale);
						const int nLod = SelectLodFromDistSq(flEffectiveDistSq, stepsSq, nRootLod, nMaxLod);
						entry.m_nLod = static_cast<uint8>(nLod);
					}
				}

				if (entry.m_nLod < LOD_MAX_SLOTS)
				{
					const uint8 nBit = static_cast<uint8>(1u << entry.m_nLod);
					nNewLodMask |= nBit;
					if (entry.m_bFading)
						nNewFadingLodMask |= nBit;
				}
			}

			batch.m_nLodMask = nNewLodMask;
			batch.m_nFadingLodMask = nNewFadingLodMask;
		}

		return nRet;
	}

	static float QueryRenderableModelScale(void* const pRenderable)
	{
		if (!pRenderable)
			return 1.0f;

		const uint8* const pRenderableVt = *reinterpret_cast<const uint8* const*>(pRenderable);
		using GetUnknownFn = void* (*)(void*);
		void* const pUnknown = reinterpret_cast<GetUnknownFn>(
			*reinterpret_cast<void* const*>(pRenderableVt + RENDERABLE_GET_UNKNOWN_VOFF))(pRenderable);
		if (!pUnknown)
			return 1.0f;

		const uint8* const pUnknownVt = *reinterpret_cast<const uint8* const*>(pUnknown);
		using GetBaseEntityFn = void* (*)(void*);
		void* const pEntity = reinterpret_cast<GetBaseEntityFn>(
			*reinterpret_cast<void* const*>(pUnknownVt + UNKNOWN_GET_BASEENTITY_VOFF))(pUnknown);
		if (!pEntity)
			return 1.0f;

		const uint8* const pEntityVt = *reinterpret_cast<const uint8* const*>(pEntity);
		using GetBaseAnimatingFn = void* (*)(void*);
		void* const pAnim = reinterpret_cast<GetBaseAnimatingFn>(
			*reinterpret_cast<void* const*>(pEntityVt + BASEENTITY_GET_BASEANIMATING_VOFF))(pEntity);
		if (!pAnim)
			return 1.0f;

		const float flScale = *reinterpret_cast<const float*>(
			reinterpret_cast<const uint8*>(pAnim) + BASEANIMATING_MODEL_SCALE_OFFSET);
		return (std::isfinite(flScale) && flScale > 0.0f) ? flScale : 1.0f;
	}

	static void ModelRenderSystem_ComputeModelLODs_Hook(
		void* const pThis,
		const int nModelCount,
		uint8* const pModelList,
		void* const pUnused,
		const int nRenderMode,
		const LODComputeInfoView_t* const pLodInfo)
	{
		v_CModelRenderSystem__ComputeModelLODs(pThis, nModelCount, pModelList, pUnused, nRenderMode, pLodInfo);

		// Respect r_lod >= 0 override and guard against missing inputs.
		if (nModelCount <= 0 || !pModelList || !pLodInfo || ReadConVarIntOrDefault(g_ppClientRLodCvar, -1) >= 0)
			return;

		static ConVar* s_pLodSwitchScale = nullptr;
		if (!s_pLodSwitchScale && g_pCVar)
			s_pLodSwitchScale = g_pCVar->FindVar("r_lod_switch_scale");
		const float flLodSwitchScale = s_pLodSwitchScale ? s_pLodSwitchScale->GetFloat() : 1.0f;
		const float flScaleMult = flLodSwitchScale * pLodInfo->m_flFovFactor;

		for (int m = 0; m < nModelCount; ++m)
		{
			uint8* const pEntry = pModelList + static_cast<size_t>(m) * MODEL_LIST_STRIDE;
			const StudioHwDataView_t* const pHwData = *reinterpret_cast<const StudioHwDataView_t* const*>(
				pEntry + MODEL_LIST_HWDATA_OFFSET);
			if (!pHwData || pHwData->m_NumLODs <= 1 || pHwData->m_RootLOD >= pHwData->m_NumLODs - 1)
				continue;

			bool bStepsReady = false;
			float stepsSq[LOD_MAX_SLOTS];
			const int nMaxLod = pHwData->m_NumLODs - 1;
			const int nRootLod = (std::min)((std::max)(pHwData->m_RootLOD, 0), nMaxLod);

			for (uint8* pNode = *reinterpret_cast<uint8**>(pEntry + MODEL_LIST_FIRST_NODE_OFFSET);
				pNode != nullptr;
				pNode = *reinterpret_cast<uint8**>(pNode + NODE_NEXT_OFFSET))
			{
				void* const pRenderable = *reinterpret_cast<void* const*>(pNode + NODE_RENDERABLE_OFFSET);
				const float flScale = QueryRenderableModelScale(pRenderable);
				if (std::fabs(flScale - 1.0f) <= LOD_UNITY_EPSILON)
					continue;

				if (!bStepsReady)
				{
					ComputeLodSwitchDistancesSq(pHwData, flScaleMult, stepsSq);
					bStepsReady = true;
				}

				const uint8* const pRenderableVt = *reinterpret_cast<const uint8* const*>(pRenderable);
				using GetRenderOriginFn = const float* (*)(void*);
				const float* const pOrigin = reinterpret_cast<GetRenderOriginFn>(
					*reinterpret_cast<void* const*>(pRenderableVt + RENDERABLE_GET_ORIGIN_VOFF))(pRenderable);
				if (!pOrigin)
					continue;

				const float flClampedScale = (std::max)(flScale, LOD_MIN_EFFECTIVE_SCALE);
				const float flDx = pLodInfo->m_Origin[0] - pOrigin[0];
				const float flDy = pLodInfo->m_Origin[1] - pOrigin[1];
				const float flDz = pLodInfo->m_Origin[2] - pOrigin[2];
				const float flDistSq = flDx * flDx + flDy * flDy + flDz * flDz;
				const float flEffectiveDistSq = flDistSq / (flClampedScale * flClampedScale);
				const int nLod = SelectLodFromDistSq(flEffectiveDistSq, stepsSq, nRootLod, nMaxLod);
				uint32& nPacked = *reinterpret_cast<uint32*>(pNode + NODE_LOD_PACKED_OFFSET);
				nPacked = (nPacked & NODE_LOD_MASK) | (static_cast<uint32>(nLod) << NODE_LOD_SHIFT);
			}
		}
	}
} // namespace

ON_DLL_LOAD_CLIENT("engine.dll", VScaleAwareStaticPropLodBindings, [](CModule& module)
{
	// engine.dll+0x1BDEC1: mov rax, cs:off_1806CB4B0 (r_lod_switch_scale ConVar*)
	g_ppEngineLodSwitchScaleCvar = Module_CheckedRVA(module, 0x1BDEC1, "48 8B 05 E8 D5 50 00 F3 45 0F 58 DA")
		.ResolveRelativeAddress(3, 7).RCast<const uint8* const*>();
	// engine.dll+0x1BE168: mov rcx, cs:qword_1822FB690 (IMDLCache*)
	g_ppEngineMdlCache = Module_CheckedRVA(module, 0x1BE168, "48 8B 0D 21 D5 13 02 0F B7 D0 4C 8B 01 41 FF 90 B8")
		.ResolveRelativeAddress(3, 7).RCast<void* const*>();

	LogVarAdr("g_ppEngineLodSwitchScaleCvar", g_ppEngineLodSwitchScaleCvar);
	LogVarAdr("g_ppEngineMdlCache", g_ppEngineMdlCache);
});

ON_DLL_LOAD_CLIENT("client.dll", VScaleAwareModelLodBindings, [](CModule& module)
{
	// client.dll+0x20B5FF: mov rax, cs:off_180B7EC00 (r_lod ConVar*)
	g_ppClientRLodCvar = Module_CheckedRVA(module, 0x20B5FF, "48 8B 05 FA 35 97 00 44 8B 48 64")
		.ResolveRelativeAddress(3, 7).RCast<const uint8* const*>();

	LogVarAdr("g_ppClientRLodCvar", g_ppClientRLodCvar);
});

DECLARE_HOOK(VScaleAwareStaticPropLod_BuildDrawLists,
	"engine.dll + 0x1BDDF0 : 48 8B C4 89 50 10 48 89 48 08 53 55 56 57 48 81 EC 48 01 00 00 4C",
	&v_CStaticPropMgr__BuildDrawLists, &StaticPropMgr_BuildDrawLists_Hook, [] { return !IsDedicated(); });

DECLARE_HOOK(VScaleAwareModelLod_ComputeModelLODs,
	"client.dll + 0x20B5D0 : 48 8B C4 57 48 81 EC 80 00 00 00 48 C7 40 98 FE FF FF FF 48 89 58 08 48",
	&v_CModelRenderSystem__ComputeModelLODs, &ModelRenderSystem_ComputeModelLODs_Hook, [] { return !IsDedicated(); });
