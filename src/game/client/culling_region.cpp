//=============================================================================//
//
// Purpose: Optimized region-cull worker task (client.dll task kind 7).
//
// The client runs this task on its worker threads, so everything on the hot
// path stays allocation-free and lock-free: convars are read live, the verify
// scratch buffer is allocated once per worker, and counters are plain atomics.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "tier0/crash_report_context.h"
#include "tier1/convar.h"
#include "game/client/culling_region.h"

#include <intrin.h>

using namespace region_cull;

// RVA of the replaced task, printed in the startup line.
constexpr uint32 REGION_CULL_TASK_RVA = 0x267A40;

// Worker slots with their own counters and verify scratch buffer.
constexpr uint32 REGION_CULL_MAX_TRACKED_WORKERS = 64;

static ConVar r1delta_cull_optimize("r1delta_cull_optimize", "1", FCVAR_ARCHIVE,
	"Use the optimized region-cull traversal (0 = original client.dll code)");
static ConVar r1delta_cull_verify("r1delta_cull_verify", "0", FCVAR_NONE,
	"Re-run each cull task through the original and compare results (diagnostic)");

// Task counters are per worker and fill a cache line each: a relaxed
// fetch_add on one shared counter was real overhead for tasks the traversal
// rejects immediately. The status command sums these slots.
constexpr size_t REGION_CULL_CACHE_LINE = 64;

struct alignas(REGION_CULL_CACHE_LINE) RegionCullCounter_t
{
	std::atomic<uint64> m_nValue{ 0 };
	uint8 m_Padding[REGION_CULL_CACHE_LINE - sizeof(std::atomic<uint64>)];
};

static RegionCullCounter_t s_WorkerTasks[REGION_CULL_MAX_TRACKED_WORKERS];
static RegionCullCounter_t s_WorkerVerifyTasks[REGION_CULL_MAX_TRACKED_WORKERS];
static RegionCullCounter_t s_WorkerVerifySkips[REGION_CULL_MAX_TRACKED_WORKERS];

static std::atomic<uint64> s_nVerifyMismatches{ 0 };
// Pairwise cycle counts of the original and the reimplementation on the same
// tasks; only accumulated in verification mode.
static std::atomic<uint64> s_nOriginalCycles{ 0 };
static std::atomic<uint64> s_nOptimizedCycles{ 0 };
static std::atomic<bool> s_bReportedFirstOptimized{ false };
static std::atomic<bool> s_bReportedFirstVerified{ false };

struct RegionCullMismatch_t
{
	uint32 m_nWorkerIndex;
	uint32 m_nTaskIndex;
	uint32 m_nRangeIndex;
	uint32 m_nExpectedCount;
	uint32 m_nActualCount;
	uint16 m_nExpectedFirst;
	uint16 m_nExpectedItems;
	uint16 m_nActualFirst;
	uint16 m_nActualItems;
};

// Publication states for s_FirstMismatch: claim the slot, write it, then
// publish with a release store; read it only after an acquire load sees READY.
enum RegionCullMismatchState_t : uint8
{
	MISMATCH_NONE = 0,
	MISMATCH_WRITING = 1,
	MISMATCH_READY = 2,
};

static RegionCullMismatch_t s_FirstMismatch{};
static std::atomic<uint8> s_nMismatchState{ MISMATCH_NONE };

static std::atomic<uint8*> s_pWorkerScratch[REGION_CULL_MAX_TRACKED_WORKERS];

// Resolved once at host init, when the client's imports are bound. The fields
// stay pointers into the client module, so the scene's live data is still read
// per task; only the address arithmetic left the task path.
static CullEnv s_Env{};
static std::atomic<bool> s_bEnvResolved{ false };

static uint64 RegionCull_SumCounters(const RegionCullCounter_t* pCounters)
{
	uint64 nTotal = 0;
	for (uint32 i = 0; i != REGION_CULL_MAX_TRACKED_WORKERS; ++i)
		nTotal += pCounters[i].m_nValue.load(std::memory_order_relaxed);
	return nTotal;
}

static uint8* RegionCull_ScratchFor(const uint32 nWorkerIndex)
{
	if (nWorkerIndex >= REGION_CULL_MAX_TRACKED_WORKERS)
		return nullptr;

	uint8* const pExisting = s_pWorkerScratch[nWorkerIndex].load(std::memory_order_acquire);
	if (pExisting)
		return pExisting;

	uint8* const pFresh = static_cast<uint8*>(
		VirtualAlloc(nullptr, kWorkerOutputStride, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	if (!pFresh)
		return nullptr;

	uint8* pExpected = nullptr;
	if (!s_pWorkerScratch[nWorkerIndex].compare_exchange_strong(pExpected, pFresh, std::memory_order_acq_rel))
	{
		VirtualFree(pFresh, 0, MEM_RELEASE);
		return pExpected;
	}
	return pFresh;
}

//-----------------------------------------------------------------------------
// Purpose: verifies the reimplementation against the untouched original on a
//          live task: the original runs first and owns every real effect, the
//          reimplementation runs on a scratch output with scheduler commits
//          disabled
//-----------------------------------------------------------------------------
static void RegionCull_VerifyAgainstOriginal(const CullEnv& env, const uint32 nWorkerIndex, const uint32 nTaskIndex,
	const CullTask& taskSnapshot, const uint32 nBeforeCount, const uint32 nAfterCount, const uint64 nOriginalCycles)
{
	uint8* const pScratch = RegionCull_ScratchFor(nWorkerIndex);
	if (!pScratch)
	{
		// A skipped comparison must be visible: the counters would otherwise
		// show fewer verifyTasks than tasks and read as "everything matched".
		if (nWorkerIndex < REGION_CULL_MAX_TRACKED_WORKERS)
			s_WorkerVerifySkips[nWorkerIndex].m_nValue.fetch_add(1, std::memory_order_relaxed);
		if (RegionCull_SumCounters(s_WorkerVerifySkips) == 1)
			Warning(eDLL_T::CLIENT, "R1Delta cull: verification cannot allocate scratch for worker %u; "
				"comparisons are being skipped (worker %u task %u)\n",
				nWorkerIndex, nWorkerIndex, nTaskIndex);
		return;
	}

	CullEnv scratchEnv = env;
	// The scratch buffer is worker-indexed like the live one; compute the base
	// with integer math instead of forming a pointer outside the allocation.
	scratchEnv.workerOutputs = reinterpret_cast<uint8*>(
		reinterpret_cast<uintp>(pScratch)
		- static_cast<size_t>(static_cast<int32>(nWorkerIndex)) * kWorkerOutputStride);
	*reinterpret_cast<uint32*>(pScratch + kWorkerOutputCountOffset) = 0;

	unsigned int nTimestampAux = 0;
	const uint64 nOptimizedStart = __rdtscp(&nTimestampAux);
	ProcessRegionCullTaskFromTask(scratchEnv, nWorkerIndex, nTaskIndex, false, taskSnapshot);
	const uint64 nOptimizedCycles = __rdtscp(&nTimestampAux) - nOptimizedStart;
	s_nOriginalCycles.fetch_add(nOriginalCycles, std::memory_order_relaxed);
	s_nOptimizedCycles.fetch_add(nOptimizedCycles, std::memory_order_relaxed);
	const uint32 nActualCount = *reinterpret_cast<const uint32*>(pScratch + kWorkerOutputCountOffset);

	const Range16* const pExpected = reinterpret_cast<const Range16*>(
		env.workerOutputs + static_cast<size_t>(static_cast<int32>(nWorkerIndex)) * kWorkerOutputStride);
	const Range16* const pActual = reinterpret_cast<const Range16*>(pScratch);

	const uint32 nExpectedRanges = nAfterCount - nBeforeCount;
	if (nWorkerIndex < REGION_CULL_MAX_TRACKED_WORKERS)
		s_WorkerVerifyTasks[nWorkerIndex].m_nValue.fetch_add(1, std::memory_order_relaxed);
	if (!s_bReportedFirstVerified.load(std::memory_order_relaxed) &&
		!s_bReportedFirstVerified.exchange(true, std::memory_order_acq_rel))
	{
		Msg(eDLL_T::CLIENT, "R1Delta cull: verification active; first task compared (worker %u, task %u, %u ranges)\n",
			nWorkerIndex, nTaskIndex, nExpectedRanges);
	}

	bool bMismatch = nExpectedRanges != nActualCount;
	uint32 nMismatchIndex = bMismatch ? 0 : nExpectedRanges;
	if (!bMismatch)
	{
		for (uint32 i = 0; i != nExpectedRanges; ++i)
		{
			const Range16 expected = pExpected[nBeforeCount + i];
			const Range16 actual = pActual[i];
			if (expected.first != actual.first || expected.count != actual.count)
			{
				bMismatch = true;
				nMismatchIndex = i;
				break;
			}
		}
	}

	if (!bMismatch)
		return;

	++s_nVerifyMismatches;

	uint8 nExpectedState = MISMATCH_NONE;
	if (s_nMismatchState.compare_exchange_strong(nExpectedState, MISMATCH_WRITING,
		std::memory_order_acq_rel, std::memory_order_relaxed))
	{
		RegionCullMismatch_t record{};
		record.m_nWorkerIndex = nWorkerIndex;
		record.m_nTaskIndex = nTaskIndex;
		record.m_nRangeIndex = nMismatchIndex;
		record.m_nExpectedCount = nExpectedRanges;
		record.m_nActualCount = nActualCount;
		if (nMismatchIndex < nExpectedRanges)
		{
			record.m_nExpectedFirst = pExpected[nBeforeCount + nMismatchIndex].first;
			record.m_nExpectedItems = pExpected[nBeforeCount + nMismatchIndex].count;
		}
		if (nMismatchIndex < nActualCount)
		{
			record.m_nActualFirst = pActual[nMismatchIndex].first;
			record.m_nActualItems = pActual[nMismatchIndex].count;
		}
		s_FirstMismatch = record;
		// Release: the record above is what the state publishes.
		s_nMismatchState.store(MISMATCH_READY, std::memory_order_release);
		Warning(eDLL_T::CLIENT, "R1Delta cull: optimized traversal result differs from the original "
			"(worker %u task %u range %u): original %u ranges, optimized %u\n",
			nWorkerIndex, nTaskIndex, nMismatchIndex, nExpectedRanges, nActualCount);
	}
}

//-----------------------------------------------------------------------------
// Purpose: replacement of the client's region-cull worker task
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(RegionCullTask, "client.dll + 0x267A40 : 48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 89 4C 24 08 55 41 54 41 55 41 56 41 57 B8 70 13 00 00 E8 ?? ?? ?? ?? 48 2B E0",
	[](auto& hook, const uint32 nWorkerIndex, const uint32 nTaskIndex) -> int64
{
	// Until host init resolved the scheduler imports, and whenever the
	// optimization is off, the original runs: returning without it would
	// silently skip cull work for that task.
	if (!s_bEnvResolved.load(std::memory_order_acquire) || !r1delta_cull_optimize.GetBool())
		return hook.Original(nWorkerIndex, nTaskIndex);

	const CullEnv& env = s_Env;

	if (!r1delta_cull_verify.GetBool())
	{
		if (nWorkerIndex < REGION_CULL_MAX_TRACKED_WORKERS)
			s_WorkerTasks[nWorkerIndex].m_nValue.fetch_add(1, std::memory_order_relaxed);
		if (!s_bReportedFirstOptimized.load(std::memory_order_relaxed) &&
			!s_bReportedFirstOptimized.exchange(true, std::memory_order_acq_rel))
		{
			Msg(eDLL_T::CLIENT, "R1Delta cull: optimized traversal serving cull tasks (first task worker %u index %u)\n",
				nWorkerIndex, nTaskIndex);
		}
		return ProcessRegionCullTask(env, nWorkerIndex, nTaskIndex, true);
	}

	// The shadow must work from the task as it stood before the original ran:
	// the scheduler's append calls can reuse this very slot for a child.
	const CullTask taskSnapshot = env.tasks[nTaskIndex];

	uint32* const pCount = reinterpret_cast<uint32*>(
		env.workerOutputs + static_cast<size_t>(static_cast<int32>(nWorkerIndex)) * kWorkerOutputStride
		+ kWorkerOutputCountOffset);
	const uint32 nBeforeCount = *pCount;
	unsigned int nTimestampAux = 0;
	const uint64 nOriginalStart = __rdtscp(&nTimestampAux);
	const int64 nResult = hook.Original(nWorkerIndex, nTaskIndex);
	const uint64 nOriginalCycles = __rdtscp(&nTimestampAux) - nOriginalStart;
	const uint32 nAfterCount = *pCount;
	if (nWorkerIndex < REGION_CULL_MAX_TRACKED_WORKERS)
		s_WorkerTasks[nWorkerIndex].m_nValue.fetch_add(1, std::memory_order_relaxed);
	RegionCull_VerifyAgainstOriginal(env, nWorkerIndex, nTaskIndex, taskSnapshot, nBeforeCount, nAfterCount, nOriginalCycles);
	return nResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: 'R1Delta cull: optimize=... verify=... tasks=...' line
//-----------------------------------------------------------------------------
static void RegionCull_FormatStatusLine(char* pszOut, const size_t nOutChars)
{
	snprintf(pszOut, nOutChars, "R1Delta cull: optimize=%d verify=%d tasks=%llu verifyTasks=%llu verifySkipped=%llu mismatches=%llu",
		r1delta_cull_optimize.GetInt(), r1delta_cull_verify.GetInt(),
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerTasks)),
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerVerifyTasks)),
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerVerifySkips)),
		static_cast<unsigned long long>(s_nVerifyMismatches.load()));
}

//-----------------------------------------------------------------------------
// Purpose: crash report line: counters only; the crash handler must not
//          dereference engine-owned convar memory
//-----------------------------------------------------------------------------
static void RegionCull_CrashStateLine(char* pszOut, const size_t nOutChars)
{
	snprintf(pszOut, nOutChars, "R1Delta cull counters: tasks=%llu verifyTasks=%llu verifySkipped=%llu mismatches=%llu",
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerTasks)),
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerVerifyTasks)),
		static_cast<unsigned long long>(RegionCull_SumCounters(s_WorkerVerifySkips)),
		static_cast<unsigned long long>(s_nVerifyMismatches.load()));
}

//-----------------------------------------------------------------------------
// Purpose: r1delta_cull_status
//-----------------------------------------------------------------------------
static void CullStatus_f(const CCommand& /*args*/)
{
	char szLine[kCrashReportStateLineChars];
	RegionCull_FormatStatusLine(szLine, sizeof(szLine));
	Msg(eDLL_T::CLIENT, "%s\n", szLine);

	const uint64 nVerifyTasks = RegionCull_SumCounters(s_WorkerVerifyTasks);
	if (nVerifyTasks != 0)
	{
		const uint64 nOriginalCycles = s_nOriginalCycles.load();
		const uint64 nOptimizedCycles = s_nOptimizedCycles.load();
		// The original is timed with its scheduler commits and completion
		// calls, the shadow runs with commits disabled and always second (warm
		// cache), so this ratio is not an equivalent-work speedup.
		Msg(eDLL_T::CLIENT, "R1Delta cull: pairwise cycles original=%llu optimized=%llu perTaskOriginal=%llu perTaskOptimized=%llu ratio=%.3f (not scheduler-equivalent; original includes commits, shadow runs second)\n",
			static_cast<unsigned long long>(nOriginalCycles),
			static_cast<unsigned long long>(nOptimizedCycles),
			static_cast<unsigned long long>(nOriginalCycles / nVerifyTasks),
			static_cast<unsigned long long>(nOptimizedCycles / nVerifyTasks),
			nOriginalCycles ? static_cast<double>(nOptimizedCycles) / static_cast<double>(nOriginalCycles) : 0.0);
	}

	if (s_nMismatchState.load(std::memory_order_acquire) == MISMATCH_READY)
	{
		const RegionCullMismatch_t& record = s_FirstMismatch;
		Msg(eDLL_T::CLIENT, "R1Delta cull: first mismatch worker=%u task=%u range=%u originalRanges=%u optimizedRanges=%u "
			"originalFirst=%u originalItems=%u optimizedFirst=%u optimizedItems=%u\n",
			record.m_nWorkerIndex, record.m_nTaskIndex, record.m_nRangeIndex,
			record.m_nExpectedCount, record.m_nActualCount,
			record.m_nExpectedFirst, record.m_nExpectedItems,
			record.m_nActualFirst, record.m_nActualItems);
	}
}

static ConCommand r1delta_cull_status("r1delta_cull_status", CullStatus_f,
	"Print region-cull optimization counters and the first verification mismatch", FCVAR_NONE);

//-----------------------------------------------------------------------------
// Purpose: the traversal reads five constant tables of the client by address;
//          they must be the ones it was recovered from
//-----------------------------------------------------------------------------
static void RegionCull_CheckTables(void)
{
	struct TableCheck_t
	{
		const void* m_pData;
		size_t m_nSize;
		uint64 m_nExpected;
		const char* m_pszName;
		uint32 m_nRVA;
	};

	const TableCheck_t checks[] =
	{
		{ g_pRegionCullSilhouetteCodes, sizeof(uint32) * kSilhouetteCodeCount, kSilhouetteCodesHash, "silhouette codes", 0x80A080 },
		{ g_pRegionCullEdgeEvents, sizeof(uint32) * kEdgeEventCount, kEdgeEventsHash, "edge events", 0x80A180 },
		{ g_pRegionCullCornerSelectMasks, sizeof(Vec4) * kCornerSelectMaskCount, kCornerMasksHash, "corner masks", 0x813800 },
		{ g_pRegionCullAbsoluteValueMask, sizeof(Vec4), kAbsoluteValueMaskHash, "absolute value mask", 0x813900 },
		{ g_pRegionCullXyzMask, sizeof(Vec4), kXyzMaskHash, "xyz mask", 0x8137A0 },
	};

	for (const TableCheck_t& check : checks)
	{
		const uint64 nHash = HashTableBytes(check.m_pData, check.m_nSize);
		if (nHash != check.m_nExpected)
		{
			Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE,
				"R1Delta cull: %s table at client+0x%X does not match the supported client.dll (hash %016llX, expected %016llX)\n",
				check.m_pszName, check.m_nRVA,
				static_cast<unsigned long long>(nHash), static_cast<unsigned long long>(check.m_nExpected));
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: reads one scheduler import out of the client's IAT; it must land
//          in vstdlib.dll
//-----------------------------------------------------------------------------
static void* RegionCull_ReadImport(void* const* ppSlot, const char* pszName)
{
	void* const pTarget = *ppSlot;
	const QWORD nTarget = reinterpret_cast<QWORD>(pTarget);
	const QWORD nBase = g_VstdlibDll.GetModuleBase();

	if (!pTarget || nTarget < nBase || nTarget >= nBase + g_VstdlibDll.GetModuleSize())
	{
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE,
			"R1Delta cull: client.dll import %s at client+0x%llX does not point into vstdlib.dll (%p)\n",
			pszName, static_cast<unsigned long long>(g_ClientDll.GetRVA(reinterpret_cast<QWORD>(ppSlot))), pTarget);
	}
	return pTarget;
}

//-----------------------------------------------------------------------------
// Purpose: resolves the scheduler imports once the client's imports are bound
//          and lets the replacement serve tasks
//-----------------------------------------------------------------------------
static void RegionCull_HostInit(void)
{
	CullEnv env;
	env.nodes = g_ppRegionCullNodes;
	env.items = g_ppRegionCullItems;
	env.regionArena = g_pRegionCullArena;
	env.tasks = g_pRegionCullTasks;
	env.workerOutputs = g_pRegionCullWorkerOutputs;
	env.silhouetteCodes = g_pRegionCullSilhouetteCodes;
	env.edgeEvents = g_pRegionCullEdgeEvents;
	env.xyzMask = g_pRegionCullXyzMask;
	env.absoluteValueMask = g_pRegionCullAbsoluteValueMask;
	env.cornerSelectMasks = g_pRegionCullCornerSelectMasks;
	env.viewOrigin = g_pRegionCullViewOrigin;
	env.projectionNormal = g_pRegionCullProjectionNormal;
	env.sidePlanes = g_pRegionCullSidePlanes;
	env.sidePlaneCount = g_pRegionCullSidePlaneCount;
	env.individualTestThreshold = g_pRegionCullIndividualTestThreshold;
	env.taskSplitThreshold = g_pRegionCullTaskSplitThreshold;
	env.regionEdgePlanes = g_pRegionCullEdgePlanes;

	env.scheduler.slots = g_pRegionCullTasks;
	env.scheduler.appendBegin = reinterpret_cast<int32(*)(uint32)>(
		RegionCull_ReadImport(g_ppWT_AppendTaskItems_Begin, "WT_AppendTaskItems_Begin"));
	env.scheduler.appendEnd = reinterpret_cast<void(*)(uint32, uint32)>(
		RegionCull_ReadImport(g_ppWT_AppendTaskItems_End, "WT_AppendTaskItems_End"));
	env.scheduler.tryDoTaskItem = reinterpret_cast<int64(*)(uint32, uint32, void(*)())>(
		RegionCull_ReadImport(g_ppWT_TryDoTaskItem, "WT_TryDoTaskItem"));
	env.scheduler.abortCondition = reinterpret_cast<void(*)()>(
		RegionCull_ReadImport(g_ppWT_DefaultAbortCondition, "WT_DefaultAbortCondition"));

	s_Env = env;
	s_bEnvResolved.store(true, std::memory_order_release);

	Msg(eDLL_T::CLIENT, "R1Delta cull: optimized region-cull task installed at client+0x%llX\n",
		static_cast<unsigned long long>(REGION_CULL_TASK_RVA));
}

ON_DLL_LOAD_CLIENT("client.dll", VRegionCullBindings, [](CModule&)
{
	g_ppRegionCullNodes = g_ClientDll.Offset(0x17A57E8).RCast<const region_cull::HierarchyNode* const*>();
	g_ppRegionCullItems = g_ClientDll.Offset(0x17A5810).RCast<const region_cull::ItemBounds* const*>();
	g_pRegionCullArena = g_ClientDll.Offset(0xFE7640).RCast<const uint8*>();
	g_pRegionCullTasks = g_ClientDll.Offset(0x1027580).RCast<region_cull::CullTask*>();
	g_pRegionCullWorkerOutputs = g_ClientDll.Offset(0x102F580).RCast<uint8*>();
	g_pRegionCullSilhouetteCodes = g_ClientDll.Offset(0x80A080).RCast<const uint32*>();
	g_pRegionCullEdgeEvents = g_ClientDll.Offset(0x80A180).RCast<const uint32*>();
	g_pRegionCullXyzMask = g_ClientDll.Offset(0x8137A0).RCast<const region_cull::Vec4*>();
	g_pRegionCullCornerSelectMasks = g_ClientDll.Offset(0x813800).RCast<const region_cull::Vec4*>();
	g_pRegionCullAbsoluteValueMask = g_ClientDll.Offset(0x813900).RCast<const region_cull::Vec4*>();
	g_pRegionCullViewOrigin = g_ClientDll.Offset(0xE62C00).RCast<const region_cull::Vec4*>();
	g_pRegionCullProjectionNormal = g_ClientDll.Offset(0xE62C30).RCast<const region_cull::Vec4*>();
	g_pRegionCullSidePlanes = g_ClientDll.Offset(0xE62C40).RCast<const region_cull::Vec4*>();
	g_pRegionCullSidePlaneCount = g_ClientDll.Offset(0xE62CC0).RCast<const uint32*>();
	g_pRegionCullIndividualTestThreshold = g_ClientDll.Offset(0xE62D10).RCast<const uint32*>();
	g_pRegionCullTaskSplitThreshold = g_ClientDll.Offset(0xE62D14).RCast<const uint32*>();
	g_pRegionCullEdgePlanes = g_ClientDll.Offset(0xF675A0).RCast<const region_cull::Vec4*>();

	g_ppWT_DefaultAbortCondition = g_ClientDll.Offset(0x7ED7D8).RCast<void* const*>();
	g_ppWT_TryDoTaskItem = g_ClientDll.Offset(0x7ED7F0).RCast<void* const*>();
	g_ppWT_AppendTaskItems_End = g_ClientDll.Offset(0x7ED810).RCast<void* const*>();
	g_ppWT_AppendTaskItems_Begin = g_ClientDll.Offset(0x7ED818).RCast<void* const*>();
	LogVarAdr("g_ppRegionCullNodes", g_ppRegionCullNodes);
	LogVarAdr("g_ppRegionCullItems", g_ppRegionCullItems);
	LogVarAdr("g_pRegionCullArena", g_pRegionCullArena);
	LogVarAdr("g_pRegionCullTasks", g_pRegionCullTasks);
	LogVarAdr("g_pRegionCullWorkerOutputs", g_pRegionCullWorkerOutputs);
	LogVarAdr("g_pRegionCullViewOrigin", g_pRegionCullViewOrigin);
	LogVarAdr("g_pRegionCullEdgePlanes", g_pRegionCullEdgePlanes);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VRegionCullPatches, VRegionCullBindings, [](CModule&)
{
	RegionCull_CheckTables();
	RegisterCrashReportStateLine(&RegionCull_CrashStateLine);
	Host_AddInitCallback(&RegionCull_HostInit);
});
