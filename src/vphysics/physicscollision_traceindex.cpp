//=============================================================================//
//
// Purpose: Faster vphysics box traces against large collision models for
//          every caller (see physicscollision_traceindex.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <vector>
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "vphysics/physicscollision_aabb.h"
#include "vphysics/physics_collide.h"
#include "gametrace.h"
#include "vphysics/physicscollision_traceindex.h"

static int64(*v_CTraceSolver__SweepLedge)(CTraceSolver*, const IVP_Compact_Ledgetree_Node*) = nullptr;
// Return address of TraceBox's native call to SweepLedgeTree.
static CMemory g_pTraceBoxSweepReturn;

int64 CTraceSolver::SweepLedge(const IVP_Compact_Ledgetree_Node* const pNode)
{
	return v_CTraceSolver__SweepLedge(this, pNode);
}

static decltype(&CPhysicsCollision::TraceBox) CPhysicsCollision__TraceBox = nullptr;
static decltype(&CPhysCollideCompactSurface::Destruct) CPhysCollideCompactSurface__Destruct = nullptr;

static ConVar phys_trace_index("phys_trace_index", "1", 0,
	"1 = vphysics box traces against large collision models (solid prop clusters, big props) pick their ledges through an index, 0 = stock traversal.");
static ConVar phys_trace_index_verify("phys_trace_index_verify", "0", 0,
	"Every Nth indexed trace is repeated with the stock traversal and both results are compared (0 = off; phys_trace_index_stats prints the counts).");

// Leaves per index node.
constexpr int PHYSTRACE_BVH_LEAF_SIZE = 4;
// Inches the swept box is grown by for the ledge selection (the stock sweep
// treats contact within its own tolerance as a hit).
constexpr float PHYSTRACE_SELECT_MARGIN = 1.0f;
// A ledge whose first possible contact lies past the trace's current hit
// fraction by more than this cannot shorten the trace.
constexpr float PHYSTRACE_FRACTION_SLACK = 1.0e-4f;
// Mismatches of the verification that are logged one by one.
constexpr int64 PHYSTRACE_VERIFY_LOG_LIMIT = 20;
// Collides with fewer ledges keep the stock traversal: its walk is short, and
// the index lookup would cost about as much as it saves.
constexpr size_t PHYSTRACE_MIN_INDEXED_LEDGES = 24;
// Seconds between progress lines while traces run (long build stages log
// nothing else), checked every PHYSTRACE_PROGRESS_CALLS calls.
constexpr uint64 PHYSTRACE_PROGRESS_SECONDS = 30;
constexpr int64 PHYSTRACE_PROGRESS_CALLS = 65536;

// IVP compact surface points: IVP = (x, -z, y) * 0.0254 of the Source
// coordinates of the collision model.
constexpr float PHYSTRACE_IVP_METERS_PER_INCH = 0.0254f;

// Compact ledge tree node (28 bytes): int offset to the right child (0 =
// terminal), int offset to the ledge; the left child follows the node.
constexpr ptrdiff_t LEDGETREE_NODE_RIGHT_OFFSET = 0x00;
constexpr ptrdiff_t LEDGETREE_NODE_LEDGE_OFFSET = 0x04;
constexpr ptrdiff_t LEDGETREE_NODE_SIZE = 28;
// Compact ledge: int offset to its point pool, short triangle count at +0xC,
// triangles of 16 bytes from +0x10; edge words at +4, +8, +0xC of a triangle,
// the start point index in their low 16 bits; points are 16 bytes (x, y, z).
constexpr ptrdiff_t COMPACT_LEDGE_POINTS_OFFSET = 0x00;
constexpr ptrdiff_t COMPACT_LEDGE_TRICOUNT_OFFSET = 0x0C;
constexpr ptrdiff_t COMPACT_LEDGE_TRIS_OFFSET = 0x10;
constexpr ptrdiff_t COMPACT_TRI_SIZE = 16;
constexpr ptrdiff_t COMPACT_TRI_EDGE0_OFFSET = 4;
constexpr ptrdiff_t COMPACT_POINT_SIZE = 16;
constexpr uint32 COMPACT_EDGE_START_MASK = 0xFFFF;
// A flat ledge is one triangle stored with both windings.
constexpr int COMPACT_FLAT_LEDGE_TRIS = 2;

// trace_t fields TraceBox writes (it clears the first 0x70 bytes).
constexpr ptrdiff_t TRACE_ENDPOS_OFFSET = 0x10;
constexpr ptrdiff_t TRACE_NORMAL_OFFSET = 0x20;
constexpr ptrdiff_t TRACE_FRACTION_OFFSET = 0x30;
constexpr ptrdiff_t TRACE_CONTENTS_OFFSET = 0x34;
constexpr ptrdiff_t TRACE_ALLSOLID_OFFSET = 0x3A;
constexpr ptrdiff_t TRACE_STARTSOLID_OFFSET = 0x3B;
// The trace TraceBox's solver records hits in (TraceBox 0x40070 stores it).
constexpr ptrdiff_t TRACE_SOLVER_TRACE_OFFSET = 0xA8;

//-----------------------------------------------------------------------------
// Collision index of one compact surface, in Source units of the model
//-----------------------------------------------------------------------------
struct PhysTraceLedge_t
{
	float m_vMins[3];
	float m_vMaxs[3];
	float m_vTri[3][3];      // The triangle of a flat ledge.
	const void* m_pNode;     // Terminal ledge tree node.
	bool m_bFlat;
};

struct PhysTraceBvhNode_t
{
	float m_vMins[3];
	float m_vMaxs[3];
	int m_nFirst;   // Leaf: first ledge; inner: right child (left follows).
	int m_nCount;   // Ledge count; 0 for inner nodes.
};

struct PhysTraceIndex_t
{
	const void* m_pCollide;   // The CPhysCollide whose trace built it; dropped when vphysics destroys that.
	bool m_bStock;            // Too few ledges: the stock traversal is used.
	std::vector<PhysTraceLedge_t> m_Ledges;
	std::vector<PhysTraceBvhNode_t> m_Nodes;
};

// Swept box of the current TraceBox call, in the model's Source space.
struct PhysTraceSweep_t
{
	bool m_bValid;
	const void* m_pCollide;
	float m_vStart[3];
	float m_vDelta[3];
	float m_vHalf[3];   // Extents grown by the selection margin.
};

struct PhysTraceCandidate_t
{
	float m_flEnter;
	const void* m_pNode;
};

static SRWLOCK s_IndexLock = SRWLOCK_INIT;
static std::unordered_map<const void*, PhysTraceIndex_t*> s_Indexes;
// Roots of the indexes by the collide that built them.
static std::unordered_multimap<const void*, const void*> s_RootsByCollide;

static thread_local PhysTraceSweep_t t_Sweep;
static thread_local bool t_bStockTraversal = false;
static thread_local std::vector<PhysTraceCandidate_t> t_Candidates;
static thread_local std::vector<int> t_Stack;

static std::atomic<int64> s_nTraceBox{ 0 };
static std::atomic<int64> s_nAccelerated{ 0 };
static std::atomic<int64> s_nLedgeCandidates{ 0 };
static std::atomic<int64> s_nLedgeSweeps{ 0 };
static std::atomic<int64> s_nVerified{ 0 };
static std::atomic<int64> s_nVerifyMismatch{ 0 };
static std::atomic<int64> s_nCollidesIndexed{ 0 };
static std::atomic<int64> s_nVerifyCounter{ 0 };
static std::atomic<uint64> s_nNextProgressMs{ 0 };
static std::atomic<int64> s_nCollidesForgotten{ 0 };

//-----------------------------------------------------------------------------
// Purpose: true when this process builds a graph (progress lines are logged)
//-----------------------------------------------------------------------------
static bool PhysTraceIndex_IsBuildProcess()
{
	static const bool s_bBuildProcess = []() {
		const ICommandLine* const pCommandLine = CommandLine();
		return pCommandLine && (pCommandLine->CheckParm("-r1delta_rebuild_ain_on_load") != nullptr
			|| pCommandLine->CheckParm("-r1delta_dump_rebuilt_ain") != nullptr);
	}();

	return s_bBuildProcess;
}

//-----------------------------------------------------------------------------
// Purpose: statistics since the previous call
//-----------------------------------------------------------------------------
PhysTraceIndexStats_t PhysTraceIndex_TakeStats()
{
	PhysTraceIndexStats_t stats;
	stats.m_nTraceBox = s_nTraceBox.exchange(0);
	stats.m_nAccelerated = s_nAccelerated.exchange(0);
	stats.m_nLedgeCandidates = s_nLedgeCandidates.exchange(0);
	stats.m_nLedgeSweeps = s_nLedgeSweeps.exchange(0);
	stats.m_nVerified = s_nVerified.exchange(0);
	stats.m_nVerifyMismatch = s_nVerifyMismatch.exchange(0);
	stats.m_nCollidesIndexed = s_nCollidesIndexed.exchange(0);
	return stats;
}

//-----------------------------------------------------------------------------
// Purpose: frees the collision indexes
//-----------------------------------------------------------------------------
void PhysTraceIndex_Shutdown()
{
	AcquireSRWLockExclusive(&s_IndexLock);

	for (auto& entry : s_Indexes)
		delete entry.second;

	s_Indexes.clear();
	s_RootsByCollide.clear();
	ReleaseSRWLockExclusive(&s_IndexLock);
}

//-----------------------------------------------------------------------------
// Purpose: compact surface helpers
//-----------------------------------------------------------------------------
template <typename T>
static T PhysTraceIndex_Read(const void* const pBase, const ptrdiff_t nOffset)
{
	T value;
	memcpy(&value, static_cast<const uint8*>(pBase) + nOffset, sizeof(T));
	return value;
}

static const uint8* PhysTraceIndex_NodeLedge(const void* const pNode)
{
	return static_cast<const uint8*>(pNode) + PhysTraceIndex_Read<int32>(pNode, LEDGETREE_NODE_LEDGE_OFFSET);
}

// IVP point of a compact surface -> Source units of the model.
static void PhysTraceIndex_IvpToSource(const float* const pIvp, float* const pOut)
{
	pOut[0] = pIvp[0] / PHYSTRACE_IVP_METERS_PER_INCH;
	pOut[1] = pIvp[2] / PHYSTRACE_IVP_METERS_PER_INCH;
	pOut[2] = -pIvp[1] / PHYSTRACE_IVP_METERS_PER_INCH;
}

//-----------------------------------------------------------------------------
// Purpose: terminal nodes of a ledge tree
//-----------------------------------------------------------------------------
static void PhysTraceIndex_CollectTerminals(const void* const pRoot, std::vector<const void*>& terminals)
{
	std::vector<const uint8*> stack;
	stack.push_back(static_cast<const uint8*>(pRoot));

	while (!stack.empty())
	{
		const uint8* const pNode = stack.back();
		stack.pop_back();

		const int32 nRight = PhysTraceIndex_Read<int32>(pNode, LEDGETREE_NODE_RIGHT_OFFSET);

		if (nRight == 0)
		{
			terminals.push_back(pNode);
			continue;
		}

		stack.push_back(pNode + nRight);
		stack.push_back(pNode + LEDGETREE_NODE_SIZE);
	}
}

//-----------------------------------------------------------------------------
// Purpose: the exact box (and flat triangle) of a terminal node's ledge
//-----------------------------------------------------------------------------
static PhysTraceLedge_t PhysTraceIndex_MakeLedge(const void* const pNode)
{
	PhysTraceLedge_t ledge{};
	ledge.m_pNode = pNode;

	const uint8* const pLedge = PhysTraceIndex_NodeLedge(pNode);
	const uint8* const pPoints = pLedge + PhysTraceIndex_Read<int32>(pLedge, COMPACT_LEDGE_POINTS_OFFSET);
	const int nTris = PhysTraceIndex_Read<int16>(pLedge, COMPACT_LEDGE_TRICOUNT_OFFSET);

	for (int k = 0; k < 3; ++k)
	{
		ledge.m_vMins[k] = FLT_MAX;
		ledge.m_vMaxs[k] = -FLT_MAX;
	}

	for (int t = 0; t < nTris; ++t)
	{
		const uint8* const pTri = pLedge + COMPACT_LEDGE_TRIS_OFFSET + COMPACT_TRI_SIZE * t;

		for (int e = 0; e < 3; ++e)
		{
			const uint32 nEdge = PhysTraceIndex_Read<uint32>(pTri, COMPACT_TRI_EDGE0_OFFSET + 4 * e);
			const float* const pIvp = reinterpret_cast<const float*>(pPoints + COMPACT_POINT_SIZE * (nEdge & COMPACT_EDGE_START_MASK));

			float vPoint[3];
			PhysTraceIndex_IvpToSource(pIvp, vPoint);

			for (int k = 0; k < 3; ++k)
			{
				ledge.m_vMins[k] = std::min(ledge.m_vMins[k], vPoint[k]);
				ledge.m_vMaxs[k] = std::max(ledge.m_vMaxs[k], vPoint[k]);
			}

			if (t == 0)
				memcpy(ledge.m_vTri[e], vPoint, sizeof(vPoint));
		}
	}

	ledge.m_bFlat = (nTris == COMPACT_FLAT_LEDGE_TRIS);
	return ledge;
}

//-----------------------------------------------------------------------------
// Purpose: builds the index nodes over ledges [nFirst, nFirst + nCount)
//-----------------------------------------------------------------------------
static int PhysTraceIndex_BuildBvh(PhysTraceIndex_t& index, const int nFirst, const int nCount)
{
	const int nNode = static_cast<int>(index.m_Nodes.size());
	index.m_Nodes.push_back(PhysTraceBvhNode_t{});

	PhysTraceBvhNode_t node{};
	for (int k = 0; k < 3; ++k)
	{
		node.m_vMins[k] = FLT_MAX;
		node.m_vMaxs[k] = -FLT_MAX;
	}

	float vCenterMins[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
	float vCenterMaxs[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

	for (int i = nFirst; i < nFirst + nCount; ++i)
	{
		const PhysTraceLedge_t& ledge = index.m_Ledges[i];

		for (int k = 0; k < 3; ++k)
		{
			node.m_vMins[k] = std::min(node.m_vMins[k], ledge.m_vMins[k]);
			node.m_vMaxs[k] = std::max(node.m_vMaxs[k], ledge.m_vMaxs[k]);

			const float flCenter = 0.5f * (ledge.m_vMins[k] + ledge.m_vMaxs[k]);
			vCenterMins[k] = std::min(vCenterMins[k], flCenter);
			vCenterMaxs[k] = std::max(vCenterMaxs[k], flCenter);
		}
	}

	if (nCount <= PHYSTRACE_BVH_LEAF_SIZE)
	{
		node.m_nFirst = nFirst;
		node.m_nCount = nCount;
		index.m_Nodes[nNode] = node;
		return nNode;
	}

	int nAxis = 0;
	for (int k = 1; k < 3; ++k)
	{
		if ((vCenterMaxs[k] - vCenterMins[k]) > (vCenterMaxs[nAxis] - vCenterMins[nAxis]))
			nAxis = k;
	}

	const int nHalf = nCount / 2;
	auto itFirst = index.m_Ledges.begin() + nFirst;
	std::nth_element(itFirst, itFirst + nHalf, itFirst + nCount,
		[nAxis](const PhysTraceLedge_t& a, const PhysTraceLedge_t& b) {
			return (a.m_vMins[nAxis] + a.m_vMaxs[nAxis]) < (b.m_vMins[nAxis] + b.m_vMaxs[nAxis]);
		});

	PhysTraceIndex_BuildBvh(index, nFirst, nHalf);
	node.m_nFirst = PhysTraceIndex_BuildBvh(index, nFirst + nHalf, nCount - nHalf);
	node.m_nCount = 0;
	index.m_Nodes[nNode] = node;
	return nNode;
}

//-----------------------------------------------------------------------------
// Purpose: the index of a ledge tree, built on first use
//-----------------------------------------------------------------------------
static const PhysTraceIndex_t* PhysTraceIndex_GetIndex(const void* const pRoot, const void* const pCollide)
{
	AcquireSRWLockShared(&s_IndexLock);
	const auto it = s_Indexes.find(pRoot);
	const PhysTraceIndex_t* const pFound = (it != s_Indexes.end()) ? it->second : nullptr;
	ReleaseSRWLockShared(&s_IndexLock);

	if (pFound)
		return pFound;

	std::vector<const void*> terminals;
	PhysTraceIndex_CollectTerminals(pRoot, terminals);

	PhysTraceIndex_t* const pIndex = new PhysTraceIndex_t;
	pIndex->m_pCollide = pCollide;
	pIndex->m_bStock = terminals.size() < PHYSTRACE_MIN_INDEXED_LEDGES;

	if (!pIndex->m_bStock)
	{
		pIndex->m_Ledges.reserve(terminals.size());

		for (const void* const pNode : terminals)
			pIndex->m_Ledges.push_back(PhysTraceIndex_MakeLedge(pNode));

		pIndex->m_Nodes.reserve(terminals.size() / 2 + 1);
		PhysTraceIndex_BuildBvh(*pIndex, 0, static_cast<int>(pIndex->m_Ledges.size()));
	}

	AcquireSRWLockExclusive(&s_IndexLock);
	const auto inserted = s_Indexes.emplace(pRoot, pIndex);

	if (inserted.second)
		s_RootsByCollide.emplace(pCollide, pRoot);

	ReleaseSRWLockExclusive(&s_IndexLock);

	// Another thread indexed it first.
	if (!inserted.second)
	{
		delete pIndex;
		return inserted.first->second;
	}

	if (!pIndex->m_bStock)
		++s_nCollidesIndexed;

	return pIndex;
}

//-----------------------------------------------------------------------------
// Purpose: drops the indexes built for a collide that vphysics destroys (its
//          memory may be handed out again to another collide)
//-----------------------------------------------------------------------------
static void PhysTraceIndex_ForgetCollide(const void* const pCollide)
{
	AcquireSRWLockExclusive(&s_IndexLock);

	const auto range = s_RootsByCollide.equal_range(pCollide);

	for (auto it = range.first; it != range.second; ++it)
	{
		const auto index = s_Indexes.find(it->second);

		if (index == s_Indexes.end())
			continue;

		delete index->second;
		s_Indexes.erase(index);
		++s_nCollidesForgotten;
	}

	s_RootsByCollide.erase(range.first, range.second);

	ReleaseSRWLockExclusive(&s_IndexLock);
}

//-----------------------------------------------------------------------------
// Purpose: first fraction of the sweep at which the swept box (grown half
//          extents) overlaps a box; false when it never does in [0, 1]
//-----------------------------------------------------------------------------
static bool PhysTraceIndex_SweepBoxEnter(const PhysTraceSweep_t& sweep, const float* const pMins, const float* const pMaxs, float& flEnter)
{
	float flFirst = 0.0f;
	float flLast = 1.0f;

	for (int k = 0; k < 3; ++k)
	{
		const float flLo = pMins[k] - sweep.m_vHalf[k];
		const float flHi = pMaxs[k] + sweep.m_vHalf[k];
		const float flStart = sweep.m_vStart[k];
		const float flDelta = sweep.m_vDelta[k];

		if (flDelta == 0.0f)
		{
			if (flStart < flLo || flStart > flHi)
				return false;
			continue;
		}

		float t0 = (flLo - flStart) / flDelta;
		float t1 = (flHi - flStart) / flDelta;

		if (t0 > t1)
			std::swap(t0, t1);

		flFirst = std::max(flFirst, t0);
		flLast = std::min(flLast, t1);

		if (flFirst > flLast)
			return false;
	}

	flEnter = flFirst;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: separating axis test of the swept box against a triangle; false
//          when an axis separates them over the whole sweep
//-----------------------------------------------------------------------------
static bool PhysTraceIndex_SweepTriOverlap(const PhysTraceSweep_t& sweep, const float (*pTri)[3])
{
	const float* const v0 = pTri[0];
	const float* const v1 = pTri[1];
	const float* const v2 = pTri[2];
	const float* const d = sweep.m_vDelta;
	const float* const h = sweep.m_vHalf;
	const float* const c = sweep.m_vStart;

	// True when the axis separates the swept box from the triangle.
	auto separates = [&](const float ax, const float ay, const float az) -> bool {
		const float flLen2 = ax * ax + ay * ay + az * az;
		if (flLen2 < 1.0e-12f)
			return false;

		const float p0 = ax * v0[0] + ay * v0[1] + az * v0[2];
		const float p1 = ax * v1[0] + ay * v1[1] + az * v1[2];
		const float p2 = ax * v2[0] + ay * v2[1] + az * v2[2];
		const float flTriMin = std::min(p0, std::min(p1, p2));
		const float flTriMax = std::max(p0, std::max(p1, p2));

		const float flRadius = std::fabs(ax) * h[0] + std::fabs(ay) * h[1] + std::fabs(az) * h[2];
		const float s0 = ax * c[0] + ay * c[1] + az * c[2];
		const float s1 = s0 + ax * d[0] + ay * d[1] + az * d[2];
		const float flBoxMin = std::min(s0, s1) - flRadius;
		const float flBoxMax = std::max(s0, s1) + flRadius;

		// Relative slack against rounding: never call close contact separated.
		const float flSlack = 1.0e-4f * std::sqrt(flLen2);
		return flTriMin > flBoxMax + flSlack || flTriMax < flBoxMin - flSlack;
	};

	const float e[3][3] = {
		{ v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2] },
		{ v2[0] - v1[0], v2[1] - v1[1], v2[2] - v1[2] },
		{ v0[0] - v2[0], v0[1] - v2[1], v0[2] - v2[2] },
	};

	// Triangle normal.
	if (separates(e[0][1] * e[1][2] - e[0][2] * e[1][1], e[0][2] * e[1][0] - e[0][0] * e[1][2], e[0][0] * e[1][1] - e[0][1] * e[1][0]))
		return false;

	for (int i = 0; i < 3; ++i)
	{
		// Edge x box axes.
		if (separates(0.0f, -e[i][2], e[i][1]) || separates(e[i][2], 0.0f, -e[i][0]) || separates(-e[i][1], e[i][0], 0.0f))
			return false;

		// Edge x sweep direction.
		if (separates(e[i][1] * d[2] - e[i][2] * d[1], e[i][2] * d[0] - e[i][0] * d[2], e[i][0] * d[1] - e[i][1] * d[0]))
			return false;
	}

	// Sweep direction x box axes (faces of the swept box).
	if (separates(0.0f, -d[2], d[1]) || separates(d[2], 0.0f, -d[0]) || separates(-d[1], d[0], 0.0f))
		return false;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: replacement traversal: the ledges the swept box can touch go to
//          the stock per ledge sweep, nearest first
//-----------------------------------------------------------------------------
static int64 PhysTraceIndex_SweepIndexed(void* const pSolver, const PhysTraceIndex_t& index, const PhysTraceSweep_t& sweep)
{
	std::vector<PhysTraceCandidate_t>& candidates = t_Candidates;
	std::vector<int>& stack = t_Stack;
	candidates.clear();
	stack.clear();
	stack.push_back(0);

	while (!stack.empty())
	{
		const PhysTraceBvhNode_t& node = index.m_Nodes[stack.back()];
		const int nNode = stack.back();
		stack.pop_back();

		float flEnter;
		if (!PhysTraceIndex_SweepBoxEnter(sweep, node.m_vMins, node.m_vMaxs, flEnter))
			continue;

		if (node.m_nCount == 0)
		{
			stack.push_back(node.m_nFirst);
			stack.push_back(nNode + 1);
			continue;
		}

		for (int i = node.m_nFirst; i < node.m_nFirst + node.m_nCount; ++i)
		{
			const PhysTraceLedge_t& ledge = index.m_Ledges[i];

			if (!PhysTraceIndex_SweepBoxEnter(sweep, ledge.m_vMins, ledge.m_vMaxs, flEnter))
				continue;

			if (ledge.m_bFlat && !PhysTraceIndex_SweepTriOverlap(sweep, ledge.m_vTri))
				continue;

			candidates.push_back(PhysTraceCandidate_t{ flEnter, ledge.m_pNode });
		}
	}

	s_nLedgeCandidates += static_cast<int64>(candidates.size());

	std::sort(candidates.begin(), candidates.end(),
		[](const PhysTraceCandidate_t& a, const PhysTraceCandidate_t& b) { return a.m_flEnter < b.m_flEnter; });

	const uint8* const pTrace = *reinterpret_cast<uint8* const*>(static_cast<uint8*>(pSolver) + TRACE_SOLVER_TRACE_OFFSET);
	int64 nResult = 0;
	int64 nSweeps = 0;

	for (const PhysTraceCandidate_t& candidate : candidates)
	{
		const float flFraction = PhysTraceIndex_Read<float>(pTrace, TRACE_FRACTION_OFFSET);

		if (candidate.m_flEnter > flFraction + PHYSTRACE_FRACTION_SLACK)
			break;

		nResult = static_cast<CTraceSolver*>(pSolver)->SweepLedge(static_cast<const IVP_Compact_Ledgetree_Node*>(candidate.m_pNode));
		++nSweeps;
	}

	s_nLedgeSweeps += nSweeps;
	return nResult;
}

//-----------------------------------------------------------------------------
// Purpose: TraceBox's traversal of the collide's ledge tree
//-----------------------------------------------------------------------------
DECLARE_HOOK(Physics_SweepLedgeTree, "vphysics.dll + 0x3FB60 : 40 53 48 81 EC 40 08 00 00 4C 8B C2 48 8B D9 48 83 C2 08",
	[](auto& hook, CTraceSolver* const thisptr, const IVP_Compact_Ledgetree_Node* const pNode) -> int64
{
	if (t_bStockTraversal || !t_Sweep.m_bValid || hook.ReturnAddress() != g_pTraceBoxSweepReturn.RCast<void*>())
		return hook.Original(thisptr, pNode);

	const PhysTraceIndex_t* const pIndex = PhysTraceIndex_GetIndex(pNode, t_Sweep.m_pCollide);

	if (pIndex->m_bStock)
		return hook.Original(thisptr, pNode);

	++s_nAccelerated;
	return PhysTraceIndex_SweepIndexed(thisptr, *pIndex, t_Sweep);
});

//-----------------------------------------------------------------------------
// Purpose: compares a stock and an indexed result; logs the first mismatches
//-----------------------------------------------------------------------------
static void PhysTraceIndex_CompareTraces(const uint8* const pStock, const uint8* const pIndexed)
{
	++s_nVerified;

	const float flStock = PhysTraceIndex_Read<float>(pStock, TRACE_FRACTION_OFFSET);
	const float flIndexed = PhysTraceIndex_Read<float>(pIndexed, TRACE_FRACTION_OFFSET);
	const bool bSame = std::fabs(flStock - flIndexed) <= 1.0e-5f
		&& pStock[TRACE_STARTSOLID_OFFSET] == pIndexed[TRACE_STARTSOLID_OFFSET]
		&& pStock[TRACE_ALLSOLID_OFFSET] == pIndexed[TRACE_ALLSOLID_OFFSET]
		&& PhysTraceIndex_Read<int32>(pStock, TRACE_CONTENTS_OFFSET) == PhysTraceIndex_Read<int32>(pIndexed, TRACE_CONTENTS_OFFSET);

	if (bSame)
		return;

	const int64 nMismatch = ++s_nVerifyMismatch;

	if (nMismatch > PHYSTRACE_VERIFY_LOG_LIMIT)
		return;

	const float* const pStockNormal = reinterpret_cast<const float*>(pStock + TRACE_NORMAL_OFFSET);
	const float* const pIndexedNormal = reinterpret_cast<const float*>(pIndexed + TRACE_NORMAL_OFFSET);
	const float* const pStockEnd = reinterpret_cast<const float*>(pStock + TRACE_ENDPOS_OFFSET);

	Warning(eDLL_T::SERVER, "phys trace index verify: mismatch %lld: fraction %.6f vs %.6f, startsolid %d vs %d, allsolid %d vs %d, "
		"normal (%.3f %.3f %.3f) vs (%.3f %.3f %.3f), stock end (%.1f %.1f %.1f)\n",
		nMismatch, flStock, flIndexed, pStock[TRACE_STARTSOLID_OFFSET], pIndexed[TRACE_STARTSOLID_OFFSET],
		pStock[TRACE_ALLSOLID_OFFSET], pIndexed[TRACE_ALLSOLID_OFFSET],
		pStockNormal[0], pStockNormal[1], pStockNormal[2], pIndexedNormal[0], pIndexedNormal[1], pIndexedNormal[2],
		pStockEnd[0], pStockEnd[1], pStockEnd[2]);
}

//-----------------------------------------------------------------------------
// Purpose: Source AngleMatrix of (pitch, yaw, roll) in degrees; columns are
//          forward, left, up (identity for no angles)
//-----------------------------------------------------------------------------
static void PhysTraceIndex_AngleMatrix(const float* const pAngles, float (&m)[3][3])
{
	constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
	const float p = pAngles ? pAngles[0] * DEG2RAD : 0.0f;
	const float y = pAngles ? pAngles[1] * DEG2RAD : 0.0f;
	const float r = pAngles ? pAngles[2] * DEG2RAD : 0.0f;
	const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r), cr = std::cos(r);

	m[0][0] = cp * cy; m[0][1] = sr * sp * cy - cr * sy; m[0][2] = cr * sp * cy + sr * sy;
	m[1][0] = cp * sy; m[1][1] = sr * sp * sy + cr * cy; m[1][2] = cr * sp * sy - sr * cy;
	m[2][0] = -sp;     m[2][1] = sr * cp;                m[2][2] = cr * cp;
}

//-----------------------------------------------------------------------------
// Purpose: records the swept box of the call for the traversal
//-----------------------------------------------------------------------------
void CPhysicsCollision::TraceBox(CPhysicsCollision* const thisptr, const Ray_t* const pRay,
	const uint nMask, IConvexInfo* const pConvexInfo, const CPhysCollide* const pCollide,
	const Vector* const pOrigin, const QAngle* const pAngles, const float flScale, CGameTrace* const pTrace)
{
	const int64 nCall = ++s_nTraceBox;

	// The index holds the model's own coordinates: the swept box is moved
	// into them (inverse of the prop's AngleMatrix, origin and scale). A
	// rotated box is replaced by its bounding box there, which is larger, so
	// the selection stays conservative.
	PhysTraceSweep_t& sweep = t_Sweep;
	sweep.m_bValid = phys_trace_index.GetInt() != 0 && flScale > 0.0f && pOrigin && pCollide;
	sweep.m_pCollide = pCollide;

	if (sweep.m_bValid)
	{
		const float* const pStart = pRay->m_Start.Base();
		const float* const pDelta = pRay->m_Delta.Base();
		const float* const pExtents = pRay->m_Extents.Base();
		const bool bIsRay = pRay->m_IsRay;

		float m[3][3];
		PhysTraceIndex_AngleMatrix(pAngles ? pAngles->Base() : nullptr, m);
		const float flInvScale = 1.0f / flScale;

		for (int k = 0; k < 3; ++k)
		{
			float flStart = 0.0f;
			float flDelta = 0.0f;
			float flHalf = 0.0f;

			for (int j = 0; j < 3; ++j)
			{
				flStart += m[j][k] * (pStart[j] - (*pOrigin)[j]);
				flDelta += m[j][k] * pDelta[j];
				flHalf += std::fabs(m[j][k]) * (bIsRay ? 0.0f : pExtents[j]);
			}

			sweep.m_vStart[k] = flStart * flInvScale;
			sweep.m_vDelta[k] = flDelta * flInvScale;
			sweep.m_vHalf[k] = (flHalf + PHYSTRACE_SELECT_MARGIN) * flInvScale;
		}
	}

	const int nVerify = phys_trace_index_verify.GetInt();

	if (sweep.m_bValid && nVerify > 0 && (++s_nVerifyCounter % nVerify) == 0)
	{
		const int64 nAcceleratedBefore = s_nAccelerated.load();
		CGameTrace stock;

		t_bStockTraversal = true;
		CPhysicsCollision__TraceBox(thisptr, pRay, nMask, pConvexInfo, pCollide, pOrigin, pAngles, flScale, &stock);
		t_bStockTraversal = false;

		CPhysicsCollision__TraceBox(thisptr, pRay, nMask, pConvexInfo, pCollide, pOrigin, pAngles, flScale, pTrace);

		// Only traces that took the indexed traversal are compared.
		if (s_nAccelerated.load() != nAcceleratedBefore)
			PhysTraceIndex_CompareTraces(reinterpret_cast<const uint8*>(&stock), reinterpret_cast<const uint8*>(pTrace));
	}
	else
	{
		CPhysicsCollision__TraceBox(thisptr, pRay, nMask, pConvexInfo, pCollide, pOrigin, pAngles, flScale, pTrace);
	}

	sweep.m_bValid = false;

	// Graph builds log progress, looked at every PHYSTRACE_PROGRESS_CALLS calls
	// (a clock read per call costs as much as an indexed sweep).
	if ((nCall % PHYSTRACE_PROGRESS_CALLS) == 0 && PhysTraceIndex_IsBuildProcess())
	{
		const uint64 nNow = GetTickCount64();

		if (nNow >= s_nNextProgressMs.load())
		{
			const bool bFirst = s_nNextProgressMs.exchange(nNow + PHYSTRACE_PROGRESS_SECONDS * 1000) == 0;

			if (!bFirst)
			{
				Msg(eDLL_T::SERVER, "phys trace index progress: TraceBox %lld (indexed %lld), ledges selected %lld, swept %lld, verified %lld (mismatch %lld)\n",
					s_nTraceBox.load(), s_nAccelerated.load(), s_nLedgeCandidates.load(), s_nLedgeSweeps.load(),
					s_nVerified.load(), s_nVerifyMismatch.load());
			}
		}
	}
}

DECLARE_HOOK(Physics_TraceBox,
	"vphysics.dll + 0x40070 : 48 8B C4 55 48 8D A8 18 F8 FF FF 48 81 EC E0 08 00 00",
	&CPhysicsCollision__TraceBox, &CPhysicsCollision::TraceBox);

//-----------------------------------------------------------------------------
// Purpose: retire all derived data before the native owner frees its surfaces
//-----------------------------------------------------------------------------
void CPhysCollideCompactSurface::Destruct(CPhysCollideCompactSurface* const pThis)
{
	static_assert(offsetof(CPhysCollideCompactSurface, m_pCompactSurface) == 0x08);
	static_assert(offsetof(CPhysCollideCompactSurface, m_pScaledCompactSurface) == 0x10);
	static_assert(offsetof(CPhysCollideCompactSurface, m_ScaledSurfaces) == 0x18);
	static_assert(offsetof(CPhysCollideCompactSurface, m_orthoAreas) == 0x38);
	static_assert(offsetof(CPhysCollideCompactSurface, m_pCollideMap) == 0x48);
	static_assert(offsetof(CPhysCollideCompactSurface, m_pScaledCollideMap) == 0x50);
	static_assert(sizeof(scaled_surface_t) == 0x10);
	static_assert(offsetof(scaled_surface_t, m_pSurface) == 0x08);

	PhysTraceIndex_ForgetCollide(pThis);
	PhysAabbCache_ForgetSurface(pThis->m_pCompactSurface);
	for (const scaled_surface_t& surface : pThis->m_ScaledSurfaces)
		PhysAabbCache_ForgetSurface(surface.m_pSurface);

	CPhysCollideCompactSurface__Destruct(pThis);
}

DECLARE_HOOK(PhysCollideCompactSurface_Destruct,
	"vphysics.dll + 0xBD10 : 41 56 48 83 EC 30 48 C7 44 24 20 FE FF FF FF",
	&CPhysCollideCompactSurface__Destruct, &CPhysCollideCompactSurface::Destruct);

//-----------------------------------------------------------------------------
// Purpose: counters of the traces since the start of the process
//-----------------------------------------------------------------------------
static void PhysTraceIndex_Stats_f(const CCommand& /*args*/)
{
	AcquireSRWLockShared(&s_IndexLock);
	size_t nIndexes = s_Indexes.size();
	size_t nBytes = 0;

	for (const auto& entry : s_Indexes)
	{
		nBytes += sizeof(PhysTraceIndex_t) + entry.second->m_Ledges.capacity() * sizeof(PhysTraceLedge_t)
			+ entry.second->m_Nodes.capacity() * sizeof(PhysTraceBvhNode_t);
	}

	ReleaseSRWLockShared(&s_IndexLock);

	Msg(eDLL_T::SERVER, "phys_trace_index_stats: TraceBox %lld, indexed traversals %lld, ledges selected %lld, swept %lld, verified %lld (mismatch %lld), "
		"collides indexed %lld, dropped on destroy %lld, indexes held %zu (%zu KiB)\n",
		s_nTraceBox.load(), s_nAccelerated.load(), s_nLedgeCandidates.load(), s_nLedgeSweeps.load(), s_nVerified.load(),
		s_nVerifyMismatch.load(), s_nCollidesIndexed.load(), s_nCollidesForgotten.load(), nIndexes, nBytes / 1024);
}

static ConCommand phys_trace_index_stats("phys_trace_index_stats", PhysTraceIndex_Stats_f,
	"Prints the counters of the indexed vphysics box traces (phys_trace_index): traces, indexed traversals, ledges selected and swept, verification, indexes held", FCVAR_NONE);

ON_DLL_LOAD("vphysics.dll", VPhysicsCollisionTraceIndexBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_VPhysicsDll, 0x3F960, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 63 7A 04").GetPtr(v_CTraceSolver__SweepLedge);
	// call CTraceSolver::SweepLedgeTree; movaps xmm0, xmm9 (the next instruction is the return address)
	g_pTraceBoxSweepReturn = Module_CheckedRVA(g_VPhysicsDll, 0x40305, "E8 56 F8 FF FF 41 0F 28 C1").Offset(5);
	LogFunAdr("CTraceSolver::SweepLedge", v_CTraceSolver__SweepLedge);
	LogVarAdr("TraceBox SweepLedgeTree return", g_pTraceBoxSweepReturn.RCast<void*>());
});

ON_DLL_UNLOAD("vphysics.dll", PhysicsTraceIndexShutdown, [](CModule&)
{
	PhysTraceIndex_Shutdown();
});

