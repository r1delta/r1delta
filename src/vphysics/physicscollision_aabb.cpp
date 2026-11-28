//=============================================================================//
//
// Purpose: Cached AABB evaluation for vphysics compact ledge trees
//          (see physicscollision_aabb.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "vphysics/physicscollision_aabb.h"
#include "vphysics/physics_collide.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"

#include <xmmintrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

class IVP_Compact_Ledgetree_Node;
class CTraceSolver;

static ConVar phys_aabb_cache("phys_aabb_cache", "1", 0,
	"1 = cache local AABBs and lazily deduplicated vertices per vphysics ledge-tree root for CollideGetAABB and IVP BVH builds, 0 = stock traversal.");
static ConVar phys_aabb_cache_verify("phys_aabb_cache_verify", "0", 0,
	"1 = verify every cached vphysics AABB against stock traversal and log any mismatch > 1e-3.");

// IVP_Compact_Ledgetree_Node layout (28 bytes, matches physicscollision_traceindex.cpp).
constexpr ptrdiff_t AABB_NODE_RIGHT_OFFSET = 0x00;
constexpr ptrdiff_t AABB_NODE_LEDGE_OFFSET = 0x04;
constexpr ptrdiff_t AABB_NODE_SIZE = 28;

// IVP_Compact_Ledge layout.
constexpr ptrdiff_t AABB_LEDGE_POINTS_OFFSET = 0x00;
constexpr ptrdiff_t AABB_LEDGE_TRICOUNT_OFFSET = 0x0C;
constexpr ptrdiff_t AABB_LEDGE_TRIS_OFFSET = 0x10;
constexpr ptrdiff_t AABB_TRI_SIZE = 16;
constexpr ptrdiff_t AABB_TRI_EDGE0_OFFSET = 4;
constexpr ptrdiff_t AABB_POINT_SIZE = 16;
constexpr uint32 AABB_EDGE_START_MASK = 0xFFFF;

constexpr ptrdiff_t COMPACT_SURFACE_ROOT_OFFSET = 0x20;

// CTraceSolver offsets (verified in 0x3E510, 0x3F2F3..0x3F390):
// 3x4 IVP-to-Source world transform at +0x30 (row0), +0x40 (row1), +0x50 (row2).
constexpr ptrdiff_t SOLVER_MATRIX_ROW0_OFFSET = 0x30;
constexpr ptrdiff_t SOLVER_MATRIX_ROW1_OFFSET = 0x40;
constexpr ptrdiff_t SOLVER_MATRIX_ROW2_OFFSET = 0x50;

constexpr float AABB_VERIFY_EPSILON = 1.0e-3f;
constexpr int64 AABB_VERIFY_LOG_LIMIT = 20;

namespace
{
	struct VertexCloud_t
	{
		float m_vLocalMins[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
		float m_vLocalMaxs[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		bool m_bHasVerts = false;

		// Populated lazily only when a non-axis-aligned transform queries this root,
		// so unrotated static prop clusters cost zero vertex storage or dedup time.
		std::atomic<bool> m_bCloudReady{ false };
		std::vector<float> m_vecX;
		std::vector<float> m_vecY;
		std::vector<float> m_vecZ;
	};

	struct LedgeTreeAabbEntry_t
	{
		const void* m_pRoot = nullptr;
		std::mutex m_CloudMutex;
		// Vertices from terminal nodes only (exact match for CollideGetAABB 0x453F0).
		VertexCloud_t m_Terminal;
		// Vertices from all nodes with offset_ledge != 0 (exact match for IVP 0x9EF30).
		// Only distinct from m_Terminal when an internal node carries a ledge.
		bool m_bHasInternalLedges = false;
		VertexCloud_t m_All;
	};
}

static SRWLOCK s_AabbLock = SRWLOCK_INIT;
static std::unordered_map<const void*, std::shared_ptr<LedgeTreeAabbEntry_t>> s_AabbCache;

static thread_local bool t_bInStockAabb = false;
static thread_local std::vector<const uint8*> t_WalkStack;
static thread_local std::vector<const float*> t_PointPtrs;

static std::atomic<int64> s_nCollideCalls{ 0 };
static std::atomic<int64> s_nCollideFastAxis{ 0 };
static std::atomic<int64> s_nIvpCalls{ 0 };
static std::atomic<int64> s_nIvpFastAxis{ 0 };
static std::atomic<int64> s_nEntriesBuilt{ 0 };
static std::atomic<int64> s_nCloudsBuilt{ 0 };
static std::atomic<int64> s_nEntriesForgotten{ 0 };
static std::atomic<int64> s_nAabbVerified{ 0 };
static std::atomic<int64> s_nAabbVerifyMismatches{ 0 };

template <typename T>
static T PhysAabb_Read(const void* const pBase, const ptrdiff_t nOffset)
{
	T value;
	memcpy(&value, static_cast<const uint8*>(pBase) + nOffset, sizeof(T));
	return value;
}

static void PhysAabb_AccumulateLedgeBounds(const uint8* const pLedge, VertexCloud_t& cloud)
{
	const int32 nPointsOffset = PhysAabb_Read<int32>(pLedge, AABB_LEDGE_POINTS_OFFSET);
	const uint8* const pPoints = pLedge + nPointsOffset;
	const int nTris = PhysAabb_Read<int16>(pLedge, AABB_LEDGE_TRICOUNT_OFFSET);
	if (nTris <= 0)
		return;

	float minX = cloud.m_vLocalMins[0], minY = cloud.m_vLocalMins[1], minZ = cloud.m_vLocalMins[2];
	float maxX = cloud.m_vLocalMaxs[0], maxY = cloud.m_vLocalMaxs[1], maxZ = cloud.m_vLocalMaxs[2];

	for (int t = 0; t < nTris; ++t)
	{
		const uint8* const pTri = pLedge + AABB_LEDGE_TRIS_OFFSET + AABB_TRI_SIZE * t;
		for (int e = 0; e < 3; ++e)
		{
			const uint32 nEdge = PhysAabb_Read<uint32>(pTri, AABB_TRI_EDGE0_OFFSET + 4 * e);
			const float* const pPt = reinterpret_cast<const float*>(pPoints + AABB_POINT_SIZE * (nEdge & AABB_EDGE_START_MASK));
			const float x = pPt[0], y = pPt[1], z = pPt[2];
			if (x < minX) minX = x;
			if (x > maxX) maxX = x;
			if (y < minY) minY = y;
			if (y > maxY) maxY = y;
			if (z < minZ) minZ = z;
			if (z > maxZ) maxZ = z;
		}
	}

	cloud.m_vLocalMins[0] = minX; cloud.m_vLocalMins[1] = minY; cloud.m_vLocalMins[2] = minZ;
	cloud.m_vLocalMaxs[0] = maxX; cloud.m_vLocalMaxs[1] = maxY; cloud.m_vLocalMaxs[2] = maxZ;
	cloud.m_bHasVerts = true;
}

static void PhysAabb_CollectLedgePointPtrs(const uint8* const pLedge, std::vector<const float*>& vecPtrs)
{
	const int32 nPointsOffset = PhysAabb_Read<int32>(pLedge, AABB_LEDGE_POINTS_OFFSET);
	const uint8* const pPoints = pLedge + nPointsOffset;
	const int nTris = PhysAabb_Read<int16>(pLedge, AABB_LEDGE_TRICOUNT_OFFSET);

	for (int t = 0; t < nTris; ++t)
	{
		const uint8* const pTri = pLedge + AABB_LEDGE_TRIS_OFFSET + AABB_TRI_SIZE * t;
		for (int e = 0; e < 3; ++e)
		{
			const uint32 nEdge = PhysAabb_Read<uint32>(pTri, AABB_TRI_EDGE0_OFFSET + 4 * e);
			const float* const pPt = reinterpret_cast<const float*>(pPoints + AABB_POINT_SIZE * (nEdge & AABB_EDGE_START_MASK));
			vecPtrs.push_back(pPt);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: fast bounds-only build (zero heap allocations per vertex)
//-----------------------------------------------------------------------------
static std::shared_ptr<LedgeTreeAabbEntry_t> PhysAabb_BuildEntry(const void* const pRoot)
{
	auto pEntry = std::make_shared<LedgeTreeAabbEntry_t>();
	pEntry->m_pRoot = pRoot;

	t_WalkStack.clear();
	t_WalkStack.push_back(static_cast<const uint8*>(pRoot));

	std::vector<const uint8*> vecInternalLedges;

	while (!t_WalkStack.empty())
	{
		const uint8* const pNode = t_WalkStack.back();
		t_WalkStack.pop_back();

		const int32 nRight = PhysAabb_Read<int32>(pNode, AABB_NODE_RIGHT_OFFSET);
		const int32 nLedge = PhysAabb_Read<int32>(pNode, AABB_NODE_LEDGE_OFFSET);

		if (nRight == 0)
		{
			if (nLedge != 0)
				PhysAabb_AccumulateLedgeBounds(pNode + nLedge, pEntry->m_Terminal);
		}
		else
		{
			if (nLedge != 0)
				vecInternalLedges.push_back(pNode + nLedge);

			t_WalkStack.push_back(pNode + nRight);
			t_WalkStack.push_back(pNode + AABB_NODE_SIZE);
		}
	}

	if (!vecInternalLedges.empty())
	{
		pEntry->m_bHasInternalLedges = true;
		pEntry->m_All.m_bHasVerts = pEntry->m_Terminal.m_bHasVerts;
		memcpy(pEntry->m_All.m_vLocalMins, pEntry->m_Terminal.m_vLocalMins, sizeof(pEntry->m_All.m_vLocalMins));
		memcpy(pEntry->m_All.m_vLocalMaxs, pEntry->m_Terminal.m_vLocalMaxs, sizeof(pEntry->m_All.m_vLocalMaxs));
		for (const uint8* const pLedge : vecInternalLedges)
			PhysAabb_AccumulateLedgeBounds(pLedge, pEntry->m_All);
	}

	return pEntry;
}

//-----------------------------------------------------------------------------
// Purpose: lazily builds deduplicated SoA vertex cloud for rotated queries
//          using a flat pointer sort+unique (zero per-vertex heap allocations)
//-----------------------------------------------------------------------------
static void PhysAabb_EnsureCloud(LedgeTreeAabbEntry_t& entry, VertexCloud_t& cloud, const bool bIncludeInternal)
{
	if (cloud.m_bCloudReady.load(std::memory_order_acquire))
		return;

	std::lock_guard<std::mutex> lock(entry.m_CloudMutex);
	if (cloud.m_bCloudReady.load(std::memory_order_relaxed))
		return;

	t_WalkStack.clear();
	t_PointPtrs.clear();
	t_WalkStack.push_back(static_cast<const uint8*>(entry.m_pRoot));

	while (!t_WalkStack.empty())
	{
		const uint8* const pNode = t_WalkStack.back();
		t_WalkStack.pop_back();

		const int32 nRight = PhysAabb_Read<int32>(pNode, AABB_NODE_RIGHT_OFFSET);
		const int32 nLedge = PhysAabb_Read<int32>(pNode, AABB_NODE_LEDGE_OFFSET);

		if (nRight == 0)
		{
			if (nLedge != 0)
				PhysAabb_CollectLedgePointPtrs(pNode + nLedge, t_PointPtrs);
		}
		else
		{
			if (bIncludeInternal && nLedge != 0)
				PhysAabb_CollectLedgePointPtrs(pNode + nLedge, t_PointPtrs);

			t_WalkStack.push_back(pNode + nRight);
			t_WalkStack.push_back(pNode + AABB_NODE_SIZE);
		}
	}

	std::sort(t_PointPtrs.begin(), t_PointPtrs.end());
	t_PointPtrs.erase(std::unique(t_PointPtrs.begin(), t_PointPtrs.end()), t_PointPtrs.end());

	const size_t nUnique = t_PointPtrs.size();
	if (nUnique > 0)
	{
		const size_t nPadded = (nUnique + 3u) & ~static_cast<size_t>(3u);
		cloud.m_vecX.resize(nPadded);
		cloud.m_vecY.resize(nPadded);
		cloud.m_vecZ.resize(nPadded);

		for (size_t i = 0; i < nUnique; ++i)
		{
			const float* const pPt = t_PointPtrs[i];
			cloud.m_vecX[i] = pPt[0];
			cloud.m_vecY[i] = pPt[1];
			cloud.m_vecZ[i] = pPt[2];
		}

		const float flLastX = cloud.m_vecX[nUnique - 1];
		const float flLastY = cloud.m_vecY[nUnique - 1];
		const float flLastZ = cloud.m_vecZ[nUnique - 1];
		for (size_t i = nUnique; i < nPadded; ++i)
		{
			cloud.m_vecX[i] = flLastX;
			cloud.m_vecY[i] = flLastY;
			cloud.m_vecZ[i] = flLastZ;
		}
	}

	++s_nCloudsBuilt;
	cloud.m_bCloudReady.store(true, std::memory_order_release);
}

static std::shared_ptr<LedgeTreeAabbEntry_t> PhysAabb_GetOrBuild(const void* const pRoot)
{
	AcquireSRWLockShared(&s_AabbLock);
	const auto it = s_AabbCache.find(pRoot);
	if (it != s_AabbCache.end())
	{
		std::shared_ptr<LedgeTreeAabbEntry_t> pCached = it->second;
		ReleaseSRWLockShared(&s_AabbLock);
		return pCached;
	}
	ReleaseSRWLockShared(&s_AabbLock);

	std::shared_ptr<LedgeTreeAabbEntry_t> pBuilt = PhysAabb_BuildEntry(pRoot);

	AcquireSRWLockExclusive(&s_AabbLock);
	auto [insertedIt, bInserted] = s_AabbCache.emplace(pRoot, pBuilt);
	std::shared_ptr<LedgeTreeAabbEntry_t> pResult = insertedIt->second;
	ReleaseSRWLockExclusive(&s_AabbLock);

	if (bInserted)
		++s_nEntriesBuilt;

	return pResult;
}

//-----------------------------------------------------------------------------
// Purpose: exact transformed AABB of a vertex cloud under a 3x4 row-major matrix
//-----------------------------------------------------------------------------
static bool PhysAabb_EvalCloud(LedgeTreeAabbEntry_t& entry, VertexCloud_t& cloud, const bool bIncludeInternal,
	const float m00, const float m01, const float m02, const float tx,
	const float m10, const float m11, const float m12, const float ty,
	const float m20, const float m21, const float m22, const float tz,
	float* const pMins, float* const pMaxs)
{
	if (!cloud.m_bHasVerts)
		return false;

	// O(1) exact path for axis-aligned or 90-degree rotations (at most one
	// non-zero element per matrix row): covers every unrotated prop, every
	// solid prop cluster, and every 90-degree-aligned prop.
	const bool bRow0Axis = ((m00 != 0.0f) + (m01 != 0.0f) + (m02 != 0.0f)) <= 1;
	const bool bRow1Axis = ((m10 != 0.0f) + (m11 != 0.0f) + (m12 != 0.0f)) <= 1;
	const bool bRow2Axis = ((m20 != 0.0f) + (m21 != 0.0f) + (m22 != 0.0f)) <= 1;

	if (bRow0Axis && bRow1Axis && bRow2Axis)
	{
		const float rows[3][3] = { { m00, m01, m02 }, { m10, m11, m12 }, { m20, m21, m22 } };
		const float trans[3] = { tx, ty, tz };

		for (int r = 0; r < 3; ++r)
		{
			float flMin = trans[r];
			float flMax = trans[r];
			for (int c = 0; c < 3; ++c)
			{
				const float coeff = rows[r][c];
				if (coeff == 0.0f)
					continue;
				const float a = coeff * cloud.m_vLocalMins[c];
				const float b = coeff * cloud.m_vLocalMaxs[c];
				flMin += std::min(a, b);
				flMax += std::max(a, b);
			}
			pMins[r] = std::min(pMins[r], flMin);
			pMaxs[r] = std::max(pMaxs[r], flMax);
		}
		return true;
	}

	// General rotation: ensure deduplicated SoA vertex cloud, then 4-wide SSE scan.
	PhysAabb_EnsureCloud(entry, cloud, bIncludeInternal);
	const size_t nCount = cloud.m_vecX.size();
	if (nCount == 0)
		return false;

	const __m128 vm00 = _mm_set1_ps(m00), vm01 = _mm_set1_ps(m01), vm02 = _mm_set1_ps(m02);
	const __m128 vm10 = _mm_set1_ps(m10), vm11 = _mm_set1_ps(m11), vm12 = _mm_set1_ps(m12);
	const __m128 vm20 = _mm_set1_ps(m20), vm21 = _mm_set1_ps(m21), vm22 = _mm_set1_ps(m22);

	__m128 vMinX = _mm_set1_ps(FLT_MAX), vMaxX = _mm_set1_ps(-FLT_MAX);
	__m128 vMinY = _mm_set1_ps(FLT_MAX), vMaxY = _mm_set1_ps(-FLT_MAX);
	__m128 vMinZ = _mm_set1_ps(FLT_MAX), vMaxZ = _mm_set1_ps(-FLT_MAX);

	const float* const pX = cloud.m_vecX.data();
	const float* const pY = cloud.m_vecY.data();
	const float* const pZ = cloud.m_vecZ.data();

	for (size_t i = 0; i < nCount; i += 4)
	{
		const __m128 vx = _mm_loadu_ps(pX + i);
		const __m128 vy = _mm_loadu_ps(pY + i);
		const __m128 vz = _mm_loadu_ps(pZ + i);

		const __m128 rx = _mm_add_ps(_mm_add_ps(_mm_mul_ps(vx, vm00), _mm_mul_ps(vy, vm01)), _mm_mul_ps(vz, vm02));
		const __m128 ry = _mm_add_ps(_mm_add_ps(_mm_mul_ps(vx, vm10), _mm_mul_ps(vy, vm11)), _mm_mul_ps(vz, vm12));
		const __m128 rz = _mm_add_ps(_mm_add_ps(_mm_mul_ps(vx, vm20), _mm_mul_ps(vy, vm21)), _mm_mul_ps(vz, vm22));

		vMinX = _mm_min_ps(vMinX, rx);
		vMaxX = _mm_max_ps(vMaxX, rx);
		vMinY = _mm_min_ps(vMinY, ry);
		vMaxY = _mm_max_ps(vMaxY, ry);
		vMinZ = _mm_min_ps(vMinZ, rz);
		vMaxZ = _mm_max_ps(vMaxZ, rz);
	}

	const auto hmin = [](__m128 v) -> float
	{
		__m128 shuf = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
		__m128 m = _mm_min_ps(v, shuf);
		shuf = _mm_movehl_ps(shuf, m);
		return _mm_cvtss_f32(_mm_min_ss(m, shuf));
	};

	const auto hmax = [](__m128 v) -> float
	{
		__m128 shuf = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 3, 0, 1));
		__m128 m = _mm_max_ps(v, shuf);
		shuf = _mm_movehl_ps(shuf, m);
		return _mm_cvtss_f32(_mm_max_ss(m, shuf));
	};

	pMins[0] = std::min(pMins[0], hmin(vMinX) + tx);
	pMaxs[0] = std::max(pMaxs[0], hmax(vMaxX) + tx);
	pMins[1] = std::min(pMins[1], hmin(vMinY) + ty);
	pMaxs[1] = std::max(pMaxs[1], hmax(vMaxY) + ty);
	pMins[2] = std::min(pMins[2], hmin(vMinZ) + tz);
	pMaxs[2] = std::max(pMaxs[2], hmax(vMaxZ) + tz);

	return false;
}

static void PhysAabb_Compare(const char* const pszCaller, const void* const pRoot,
	const float* const pStockMins, const float* const pStockMaxs,
	const float* const pFastMins, const float* const pFastMaxs)
{
	++s_nAabbVerified;
	float flMaxDiff = 0.0f;
	for (int k = 0; k < 3; ++k)
	{
		flMaxDiff = std::max(flMaxDiff, std::fabs(pStockMins[k] - pFastMins[k]));
		flMaxDiff = std::max(flMaxDiff, std::fabs(pStockMaxs[k] - pFastMaxs[k]));
	}

	if (flMaxDiff > AABB_VERIFY_EPSILON)
	{
		const int64 nMiss = ++s_nAabbVerifyMismatches;
		if (nMiss <= AABB_VERIFY_LOG_LIMIT)
		{
			Warning(eDLL_T::SERVER, "phys_aabb_cache mismatch (%s, root=%p, maxDiff=%.5f): stock=(%.3f %.3f %.3f)..(%.3f %.3f %.3f) fast=(%.3f %.3f %.3f)..(%.3f %.3f %.3f)\n",
				pszCaller, pRoot, flMaxDiff,
				pStockMins[0], pStockMins[1], pStockMins[2], pStockMaxs[0], pStockMaxs[1], pStockMaxs[2],
				pFastMins[0], pFastMins[1], pFastMins[2], pFastMaxs[0], pFastMaxs[1], pFastMaxs[2]);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: CollideGetAABB multi-ledge traversal hook (vphysics.dll+0x453F0)
//-----------------------------------------------------------------------------
// A free traversal utility; pSolver is its fourth argument, not its receiver.
DECLARE_HOOK(Physics_ComputeCollideLedgeTree,
	"vphysics.dll + 0x453F0 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 4C 24 20 55",
	[](auto& hook, float* const pMins, float* const pMaxs,
		const IVP_Compact_Ledgetree_Node* const pNode, const CTraceSolver* const pSolver) -> void
{
	if (t_bInStockAabb || !phys_aabb_cache.GetBool() || !pNode || !pSolver || !pMins || !pMaxs)
	{
		hook.Original(pMins, pMaxs, pNode, pSolver);
		return;
	}

	++s_nCollideCalls;
	const std::shared_ptr<LedgeTreeAabbEntry_t> pEntry = PhysAabb_GetOrBuild(pNode);
	if (!pEntry->m_Terminal.m_bHasVerts)
	{
		t_bInStockAabb = true;
		hook.Original(pMins, pMaxs, pNode, pSolver);
		t_bInStockAabb = false;
		return;
	}

	const float* const pRow0 = reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(pSolver) + SOLVER_MATRIX_ROW0_OFFSET);
	const float* const pRow1 = reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(pSolver) + SOLVER_MATRIX_ROW1_OFFSET);
	const float* const pRow2 = reinterpret_cast<const float*>(reinterpret_cast<const uint8*>(pSolver) + SOLVER_MATRIX_ROW2_OFFSET);

	if (phys_aabb_cache_verify.GetBool())
	{
		float stockMins[3] = { pMins[0], pMins[1], pMins[2] };
		float stockMaxs[3] = { pMaxs[0], pMaxs[1], pMaxs[2] };
		t_bInStockAabb = true;
		hook.Original(stockMins, stockMaxs, pNode, pSolver);
		t_bInStockAabb = false;

		if (PhysAabb_EvalCloud(*pEntry, pEntry->m_Terminal, false,
			pRow0[0], pRow0[1], pRow0[2], pRow0[3],
			pRow1[0], pRow1[1], pRow1[2], pRow1[3],
			pRow2[0], pRow2[1], pRow2[2], pRow2[3],
			pMins, pMaxs))
		{
			++s_nCollideFastAxis;
		}
		PhysAabb_Compare("CollideGetAABB", pNode, stockMins, stockMaxs, pMins, pMaxs);
		return;
	}

	if (PhysAabb_EvalCloud(*pEntry, pEntry->m_Terminal, false,
		pRow0[0], pRow0[1], pRow0[2], pRow0[3],
		pRow1[0], pRow1[1], pRow1[2], pRow1[3],
		pRow2[0], pRow2[1], pRow2[2], pRow2[3],
		pMins, pMaxs))
	{
		++s_nCollideFastAxis;
	}
});

//-----------------------------------------------------------------------------
// Purpose: IVP static BVH transformed AABB hook (vphysics.dll+0x9EF30)
//-----------------------------------------------------------------------------
DECLARE_HOOK(Physics_ComputeIvpLedgeTree,
	"vphysics.dll + 0x9EF30 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20",
	[](auto& hook, const IVP_Compact_Ledgetree_Node* const pNode, float* const pMins,
		float* const pMaxs, const float* const pMatrix) -> void
{
	if (t_bInStockAabb || !phys_aabb_cache.GetBool() || !pNode || !pMatrix || !pMins || !pMaxs)
	{
		hook.Original(pNode, pMins, pMaxs, pMatrix);
		return;
	}

	++s_nIvpCalls;
	const std::shared_ptr<LedgeTreeAabbEntry_t> pEntry = PhysAabb_GetOrBuild(pNode);
	const bool bUseAll = pEntry->m_bHasInternalLedges;
	VertexCloud_t& cloud = bUseAll ? pEntry->m_All : pEntry->m_Terminal;
	if (!cloud.m_bHasVerts)
	{
		t_bInStockAabb = true;
		hook.Original(pNode, pMins, pMaxs, pMatrix);
		t_bInStockAabb = false;
		return;
	}

	// Matrix layout verified in 0x9EC20..0x9ECBC: rows at +0x00/+0x10/+0x20, translation at +0x30.
	if (phys_aabb_cache_verify.GetBool())
	{
		float stockMins[3] = { pMins[0], pMins[1], pMins[2] };
		float stockMaxs[3] = { pMaxs[0], pMaxs[1], pMaxs[2] };
		t_bInStockAabb = true;
		hook.Original(pNode, stockMins, stockMaxs, pMatrix);
		t_bInStockAabb = false;

		if (PhysAabb_EvalCloud(*pEntry, cloud, bUseAll,
			pMatrix[0], pMatrix[1], pMatrix[2], pMatrix[12],
			pMatrix[4], pMatrix[5], pMatrix[6], pMatrix[13],
			pMatrix[8], pMatrix[9], pMatrix[10], pMatrix[14],
			pMins, pMaxs))
		{
			++s_nIvpFastAxis;
		}
		PhysAabb_Compare("IvpLedgeTree", pNode, stockMins, stockMaxs, pMins, pMaxs);
		return;
	}

	if (PhysAabb_EvalCloud(*pEntry, cloud, bUseAll,
		pMatrix[0], pMatrix[1], pMatrix[2], pMatrix[12],
		pMatrix[4], pMatrix[5], pMatrix[6], pMatrix[13],
		pMatrix[8], pMatrix[9], pMatrix[10], pMatrix[14],
		pMins, pMaxs))
	{
		++s_nIvpFastAxis;
	}
});

//-----------------------------------------------------------------------------
// Purpose: cache eviction before the native owner frees a compact surface
//-----------------------------------------------------------------------------
void PhysAabbCache_ForgetSurface(const IVP_Compact_Surface* const pCompactSurface)
{
	const uint8* const pSurface = reinterpret_cast<const uint8*>(pCompactSurface);
	if (!pSurface)
		return;

	const int32 nRootOffset = PhysAabb_Read<int32>(pSurface, COMPACT_SURFACE_ROOT_OFFSET);
	if (nRootOffset == 0)
		return;

	const void* const pRoot = pSurface + nRootOffset;

	AcquireSRWLockExclusive(&s_AabbLock);
	const size_t nErased = s_AabbCache.erase(pRoot);
	ReleaseSRWLockExclusive(&s_AabbLock);

	if (nErased > 0)
		s_nEntriesForgotten += static_cast<int64>(nErased);
}

void PhysAabbCache_Shutdown()
{
	AcquireSRWLockExclusive(&s_AabbLock);
	s_AabbCache.clear();
	ReleaseSRWLockExclusive(&s_AabbLock);
}

static void PhysAabbCache_Stats_f(const CCommand& /*args*/)
{
	AcquireSRWLockShared(&s_AabbLock);
	const size_t nHeld = s_AabbCache.size();
	size_t nBytes = 0;
	for (const auto& kv : s_AabbCache)
	{
		const LedgeTreeAabbEntry_t& e = *kv.second;
		nBytes += sizeof(LedgeTreeAabbEntry_t)
			+ (e.m_Terminal.m_vecX.capacity() + e.m_Terminal.m_vecY.capacity() + e.m_Terminal.m_vecZ.capacity()) * sizeof(float)
			+ (e.m_All.m_vecX.capacity() + e.m_All.m_vecY.capacity() + e.m_All.m_vecZ.capacity()) * sizeof(float);
	}
	ReleaseSRWLockShared(&s_AabbLock);

	Msg(eDLL_T::SERVER, "phys_aabb_cache_stats: CollideGetAABB %lld (axis-fast %lld), IVP BVH %lld (axis-fast %lld), "
		"built %lld (clouds %lld), forgotten %lld, held %zu (%zu KiB), verified %lld (mismatch %lld)\n",
		s_nCollideCalls.load(), s_nCollideFastAxis.load(), s_nIvpCalls.load(), s_nIvpFastAxis.load(),
		s_nEntriesBuilt.load(), s_nCloudsBuilt.load(), s_nEntriesForgotten.load(), nHeld, nBytes / 1024,
		s_nAabbVerified.load(), s_nAabbVerifyMismatches.load());
}

static ConCommand phys_aabb_cache_stats("phys_aabb_cache_stats", PhysAabbCache_Stats_f,
	"Prints statistics for the vphysics ledge-tree AABB cache (phys_aabb_cache)", FCVAR_NONE);

ON_DLL_UNLOAD("vphysics.dll", PhysicsAabbCacheShutdown, [](CModule&)
{
	PhysAabbCache_Shutdown();
});
