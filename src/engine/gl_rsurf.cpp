//========= Copyright Valve Corporation, All rights reserved. ============//
// Purpose: Native brush-model draw-run cache without the fixed stack limit.
#include "core/stdafx.h"
#include "engine/gl_model_private.h"

static void* (*Engine__OperatorNew)(size_t);
static uint16 (*DrawRunHandles__Alloc)(void*);
static void (*DrawRunHandles__Link)(void*, uint16);
static uint8* g_pDrawRunHandleTable;
static void* g_pDrawRunLock;

ON_DLL_LOAD("engine.dll", BrushDrawRunBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x34B150, "40 53 48 83 EC 20 48 8B D9 EB 21 48 8B CB E8").GetPtr(Engine__OperatorNew);
	Module_CheckedRVA(module, 0x66230, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48").GetPtr(DrawRunHandles__Alloc);
	Module_CheckedRVA(module, 0x665F0, "44 0F B7 D2 4C 8B C1 66 3B 51 08 0F 83 99 00 00").GetPtr(DrawRunHandles__Link);
	g_pDrawRunLock = Module_CheckedRVA(module, 0x642AF, "4C 8D 2D 4A 5F 41 02").ResolveRelativeAddress(3, 7).RCast<void*>();
	g_pDrawRunHandleTable = Module_CheckedRVA(module, 0x64315, "48 8D 0D 0C 5F 41 02").ResolveRelativeAddress(3, 7).RCast<uint8*>();
});

//-----------------------------------------------------------------------------
// Brush model draw runs: native model/mesh/cache fields read by +0x64270.
// See docs/re/r2maps.md for the original stack limit and cache layout.
//-----------------------------------------------------------------------------
constexpr size_t MESH_RECORD_SIZE = 32;
constexpr uint32 MESHFLAG_RUN_BOUNDARY = 256;      // the first mesh with this flag sets the cache entry's +20 word
constexpr uint32 DRAWRUN_STACK_CAPACITY = 128;     // Src[128] of the original; it overflows from about 133 runs
constexpr uint32 DRAWRUN_NATIVE_LIMIT = 120;       // models up to this many runs use the original

// Offsets in the handle table (engine.dll 0x247A228): entries (16 bytes: +0 pointer, +8 / +10 list links), capacity word, list head and tail,
// used count, highest used handle.
constexpr ptrdiff_t HANDLETABLE_ENTRIES_OFFSET = 0;
constexpr ptrdiff_t HANDLETABLE_CAPACITY_OFFSET = 8;
constexpr ptrdiff_t HANDLETABLE_HEAD_OFFSET = 0x18;
constexpr ptrdiff_t HANDLETABLE_TAIL_OFFSET = 0x1A;
constexpr ptrdiff_t HANDLETABLE_COUNT_OFFSET = 0x1E;
constexpr ptrdiff_t HANDLETABLE_HIGHEST_OFFSET = 0x22;

#pragma pack(push, 1)
struct DrawRun_t
{
	uint16 m_nFirstMesh;
	uint16 m_nMeshCount;
	uint16 m_nKey;       // the u16 at +14 of the mesh record (the material sort)
	uint16 m_nTriangles; // sum of the u16 at +8 of the meshes
};
static_assert(sizeof(DrawRun_t) == 8, "DrawRun_t");
#pragma pack(pop)

static uint32 R2Maps_MeshFormatClass(const uint32 nFlags)
{
	return (nFlags ^ (((nFlags ^ 2u) >> 1) & 3u)) & 7u;
}

// Runs among the meshes the way the original starts them (a change of the format class or of the u16 at +14).
static uint32 R2Maps_CountDrawRuns(const uint8* pMeshes, const uint32 nMeshes)
{
	uint32 nRuns = 0;
	uint32 nClass = 5;
	int nKey = -1;
	for (uint32 i = 0; i < nMeshes; i++)
	{
		const uint8* pMesh = pMeshes + static_cast<size_t>(i) * MESH_RECORD_SIZE;
		const uint32 nMeshClass = R2Maps_MeshFormatClass(*reinterpret_cast<const uint32*>(pMesh));
		const int nMeshKey = *reinterpret_cast<const uint16*>(pMesh + 14);
		if (nMeshClass != nClass || nMeshKey != nKey)
		{
			nClass = nMeshClass;
			nKey = nMeshKey;
			nRuns++;
		}
	}
	return nRuns;
}

//-----------------------------------------------------------------------------
// Purpose: sub_180064270 with the run list in heap memory. A cached entry is returned as the original does; a model with
//          few runs is built by the original; one with more (the original's stack array overflows) is built here with the
//          same result and the same cache bookkeeping.
//-----------------------------------------------------------------------------
DECLARE_HOOK(BrushModel_GetDrawRuns, "engine.dll + 0x64270 : 48 8B C4 48 89 48 08 57 41 54 41 55 41 56 41 57 48 81 EC 30 04 00 00 48 C7 44 24 20 FE FF",
	[](auto& hook, void* pUnused, model_t* pModel) -> void*
{
	const uint32 nMeshes = pModel->brush.nummodelsurfaces;
	if (!nMeshes)
		return nullptr;

	CRITICAL_SECTION* const pLock = static_cast<CRITICAL_SECTION*>(g_pDrawRunLock);
	uint8* const pTable = g_pDrawRunHandleTable;
	EnterCriticalSection(pLock);

	uint8* pEntries = *reinterpret_cast<uint8* const*>(pTable + HANDLETABLE_ENTRIES_OFFSET);
	const uint16 nCapacity = *reinterpret_cast<const uint16*>(pTable + HANDLETABLE_CAPACITY_OFFSET);
	const uint16 nHighest = *reinterpret_cast<const uint16*>(pTable + HANDLETABLE_HIGHEST_OFFSET);
	const uint16 nHandle = static_cast<uint16>(pModel->brush.renderHandle - 1);
	if (!(nHandle >= nCapacity || nHandle > nHighest
		|| (*reinterpret_cast<const uint16*>(pEntries + 16 * static_cast<size_t>(nHandle) + 8) == nHandle
			&& *reinterpret_cast<const uint16*>(pEntries + 16 * static_cast<size_t>(nHandle) + 10) != nHandle)))
	{
		uint8* const pCached = *reinterpret_cast<uint8* const*>(pEntries + 16 * static_cast<size_t>(nHandle));
		LeaveCriticalSection(pLock);
		return pCached;
	}

	const uint32 nFirstMesh = pModel->brush.firstmodelsurface;
	const uint8* const pMeshes = reinterpret_cast<const uint8*>(pModel->brush.pShared->surfaces2) + static_cast<size_t>(nFirstMesh) * MESH_RECORD_SIZE;
	const uint32 nRuns = R2Maps_CountDrawRuns(pMeshes, nMeshes);
	if (nRuns <= DRAWRUN_NATIVE_LIMIT)
	{
		LeaveCriticalSection(pLock);
		return hook.Original(pUnused, pModel);
	}

	static bool s_bLargeDrawRunsReported = false;
	if (!s_bLargeDrawRunsReported)
	{
		s_bLargeDrawRunsReported = true;
		Msg(eDLL_T::ENGINE, "Brush model draw runs: %u runs over %u meshes (the engine's stack array holds %u); built in heap memory\n",
			nRuns, nMeshes, DRAWRUN_STACK_CAPACITY);
	}

	uint8* const pEntry = static_cast<uint8*>(Engine__OperatorNew(0x20));
	const uint16 nNewHandle = DrawRunHandles__Alloc(pTable);
	uint16 nStored = 0xFFFF;
	if (nNewHandle != 0xFFFF)
	{
		DrawRunHandles__Link(pTable, nNewHandle);
		// Alloc may grow the table; do not retain the old backing array.
		pEntries = *reinterpret_cast<uint8* const*>(pTable + HANDLETABLE_ENTRIES_OFFSET);
		uint8* const pSlot = pEntries + 16 * static_cast<size_t>(nNewHandle);
		*reinterpret_cast<uint16*>(pSlot + 10) = 0xFFFF;
		const uint16 nTail = *reinterpret_cast<const uint16*>(pTable + HANDLETABLE_TAIL_OFFSET);
		*reinterpret_cast<uint16*>(pSlot + 8) = nTail;
		*reinterpret_cast<uint16*>(pTable + HANDLETABLE_TAIL_OFFSET) = nNewHandle;
		if (nTail == 0xFFFF)
			*reinterpret_cast<uint16*>(pTable + HANDLETABLE_HEAD_OFFSET) = nNewHandle;
		else
			*reinterpret_cast<uint16*>(pEntries + 16 * static_cast<size_t>(nTail) + 10) = nNewHandle;
		++*reinterpret_cast<uint16*>(pTable + HANDLETABLE_COUNT_OFFSET);
		*reinterpret_cast<uint8**>(pSlot) = pEntry;
		nStored = nNewHandle;
	}
	pModel->brush.renderHandle = static_cast<uint16>(nStored + 1);

	// The entry: +0 runs, +8 first mesh record, +16 first mesh index, +20 first run of the boundary flag, +22 run count,
	// +24 sum of 3 * triangles, +26 sum of (u16 at +12) + 1.
	*reinterpret_cast<uint32*>(pEntry + 24) = 0;
	*reinterpret_cast<const uint8**>(pEntry + 8) = pMeshes;
	*reinterpret_cast<uint32*>(pEntry + 16) = nFirstMesh;

	// Allocate the final native-owned array once; the native cache frees it.
	auto* const pRuns = static_cast<DrawRun_t*>(Engine__OperatorNew(static_cast<size_t>(nRuns) * sizeof(DrawRun_t)));
	uint32 nBuiltRuns = 0;
	uint32 nClass = 5;
	int nKey = -1;
	uint32 nBoundaryMask = MESHFLAG_RUN_BOUNDARY;
	uint16 nBoundaryRun = 0;
	uint16 nIndexTotal = 0, nVertexTotal = 0;
	for (uint32 i = 0; i < nMeshes; i++)
	{
		const uint8* pMesh = pMeshes + static_cast<size_t>(i) * MESH_RECORD_SIZE;
		const uint32 nFlags = *reinterpret_cast<const uint32*>(pMesh);
		if (nBoundaryMask & nFlags)
		{
			nBoundaryRun = static_cast<uint16>(nBuiltRuns);
			nBoundaryMask = 0;
		}
		const uint32 nMeshClass = R2Maps_MeshFormatClass(nFlags);
		const int nMeshKey = *reinterpret_cast<const uint16*>(pMesh + 14);
		if (nMeshClass != nClass || nMeshKey != nKey)
		{
			nClass = nMeshClass;
			nKey = nMeshKey;
			pRuns[nBuiltRuns++] = { static_cast<uint16>(i), 0, static_cast<uint16>(nMeshKey), 0 };
		}
		DrawRun_t& run = pRuns[nBuiltRuns - 1];
		run.m_nMeshCount++;
		const uint16 nTriangles = *reinterpret_cast<const uint16*>(pMesh + 8);
		run.m_nTriangles = static_cast<uint16>(run.m_nTriangles + nTriangles);
		nIndexTotal = static_cast<uint16>(nIndexTotal + 3 * nTriangles);
		*reinterpret_cast<uint16*>(pEntry + 24) = nIndexTotal;
		nVertexTotal = static_cast<uint16>(nVertexTotal + *reinterpret_cast<const uint16*>(pMesh + 12) + 1);
		*reinterpret_cast<uint16*>(pEntry + 26) = nVertexTotal;
	}
	if (nBoundaryMask != 0)
		nBoundaryRun = static_cast<uint16>(nBuiltRuns);
	*reinterpret_cast<uint16*>(pEntry + 20) = nBoundaryRun;

	*reinterpret_cast<void**>(pEntry) = pRuns;
	*reinterpret_cast<uint16*>(pEntry + 22) = static_cast<uint16>(nBuiltRuns);

	LeaveCriticalSection(pLock);
	return pEntry;
});
