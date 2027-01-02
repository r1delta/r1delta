//=============================================================================//
//
// Purpose: Pure, engine-independent core for R1Delta's 32-bit-wide static
//          prop system (.wprops binary format, 4-way solid collision BVH,
//          SSE frustum culling, Apex-style distance-bucketed gather, and
//          per-prop LOD / fade selection).
//
//=============================================================================//
#ifndef WIDE_STATICPROPS_CORE_H
#define WIDE_STATICPROPS_CORE_H

#include "tier0/platform.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <limits>
#include <vector>

namespace wide_props
{

constexpr uint32 WPROPS_MAGIC = 0x50525057u; // 'WPRP'
constexpr uint32 WPROPS_VERSION = 1u;
constexpr uint32 WPROPS_MAX_PROPS = 500000u;
constexpr size_t WPROPS_MODEL_NAME_BYTES = 128;

constexpr uint32 WIDE_PROP_TAG_MASK = 0xE0000000u;
constexpr uint32 WIDE_PROP_TAG_VALUE = 0x60000000u;
constexpr uint32 WIDE_PROP_INDEX_MASK = 0x1FFFFFFFu;
// Distinct from stock 0..40960 indices so tr->hitbox - 1 routes cleanly through GetStaticPropByIndex.
constexpr int32 WIDE_PROP_INDEX_BASE = 0x100000;

#pragma pack(push, 1)
struct WPropsHeader_t
{
	uint32 magic;
	uint32 version;
	uint32 numModels;
	uint32 numProps;
	uint32 numSolidProps;
	uint32 numCells;
	uint32 numCellNodes;
	uint32 numCellRefs;
	uint32 numCsmNodes;
	uint32 numCsmRefs;
	uint32 flags;
	uint32 reserved0;
	float sunDir[3];
	uint32 reserved1;
};

struct WPropRecord_t
{
	float origin[3];          // +0x00
	float angles[3];          // +0x0C
	float scale;              // +0x18
	float fade;               // +0x1C
	float lightingOrigin[3];  // +0x20
	uint32 probeIndex;        // +0x2C
	uint16 modelIndex;        // +0x30
	uint8 skin;               // +0x32
	uint8 flags;              // +0x33
	uint16 cubemap;           // +0x34
	uint8 solid;              // +0x36
	uint8 pad0;               // +0x37
	uint8 diffuse[4];         // +0x38
	uint32 collisionAdd;      // +0x3C
	uint32 collisionRemove;   // +0x40
	uint32 pad1;              // +0x44
};

struct WPropBounds_t
{
	float mins[3];            // +0x00
	float maxs[3];            // +0x0C
};

struct WAabbNode_t
{
	float mins[3];            // +0x00
	uint32 firstChild;        // +0x0C
	float maxs[3];            // +0x10
	uint32 firstRef;          // +0x1C
	uint16 numChildren;       // +0x20
	uint16 numRefs;           // +0x22
	uint32 totalRefs;         // +0x24
};
#pragma pack(pop)

static_assert(sizeof(WPropsHeader_t) == 64);
static_assert(sizeof(WPropRecord_t) == 72);
static_assert(offsetof(WPropRecord_t, probeIndex) == 0x2C);
static_assert(offsetof(WPropRecord_t, modelIndex) == 0x30);
static_assert(offsetof(WPropRecord_t, solid) == 0x36);
static_assert(offsetof(WPropRecord_t, diffuse) == 0x38);
static_assert(sizeof(WPropBounds_t) == 24);
static_assert(sizeof(WAabbNode_t) == 40);
static_assert(offsetof(WAabbNode_t, firstChild) == 0x0C);
static_assert(offsetof(WAabbNode_t, maxs) == 0x10);
static_assert(offsetof(WAabbNode_t, firstRef) == 0x1C);
static_assert(offsetof(WAabbNode_t, totalRefs) == 0x24);

struct WPropsView_t
{
	WPropsHeader_t header{};
	const char* modelNames = nullptr;
	const WPropRecord_t* props = nullptr;
	const WPropBounds_t* bounds = nullptr;
	const WAabbNode_t* cellNodes = nullptr;
	const uint32* cellRefs = nullptr;
	const WAabbNode_t* csmNodes = nullptr;
	const uint32* csmRefs = nullptr;
};

inline bool ParseWProps(const uint8* pData, const size_t nBytes, WPropsView_t& out, const char** ppszError = nullptr)
{
	auto fail = [ppszError](const char* pszMsg) -> bool {
		if (ppszError)
			*ppszError = pszMsg;
		return false;
	};

	if (!pData || nBytes < sizeof(WPropsHeader_t))
		return fail("file shorter than 64-byte WPRP header");

	WPropsHeader_t hdr{};
	memcpy(&hdr, pData, sizeof(hdr));
	if (hdr.magic != WPROPS_MAGIC)
		return fail("bad WPRP magic");
	if (hdr.version != WPROPS_VERSION)
		return fail("unsupported WPRP version");
	if (hdr.numProps > WPROPS_MAX_PROPS)
		return fail("prop count exceeds WPROPS_MAX_PROPS (500000)");
	if (hdr.numModels > 65535u)
		return fail("model count exceeds 65535");
	if (hdr.numCells > hdr.numCellNodes)
		return fail("numCells exceeds numCellNodes");

	const uint64 nModelBytes = static_cast<uint64>(hdr.numModels) * WPROPS_MODEL_NAME_BYTES;
	const uint64 nPropBytes = static_cast<uint64>(hdr.numProps) * sizeof(WPropRecord_t);
	const uint64 nBoundsBytes = static_cast<uint64>(hdr.numProps) * sizeof(WPropBounds_t);
	const uint64 nCellNodeBytes = static_cast<uint64>(hdr.numCellNodes) * sizeof(WAabbNode_t);
	const uint64 nCellRefBytes = static_cast<uint64>(hdr.numCellRefs) * sizeof(uint32);
	const uint64 nCsmNodeBytes = static_cast<uint64>(hdr.numCsmNodes) * sizeof(WAabbNode_t);
	const uint64 nCsmRefBytes = static_cast<uint64>(hdr.numCsmRefs) * sizeof(uint32);

	const uint64 nExpected = sizeof(WPropsHeader_t)
		+ nModelBytes + nPropBytes + nBoundsBytes
		+ nCellNodeBytes + nCellRefBytes
		+ nCsmNodeBytes + nCsmRefBytes;
	if (static_cast<uint64>(nBytes) != nExpected)
		return fail("WPRP byte length does not match header section sizes");

	size_t nOff = sizeof(WPropsHeader_t);
	out.header = hdr;
	out.modelNames = reinterpret_cast<const char*>(pData + nOff);
	nOff += static_cast<size_t>(nModelBytes);
	out.props = reinterpret_cast<const WPropRecord_t*>(pData + nOff);
	nOff += static_cast<size_t>(nPropBytes);
	out.bounds = reinterpret_cast<const WPropBounds_t*>(pData + nOff);
	nOff += static_cast<size_t>(nBoundsBytes);
	out.cellNodes = reinterpret_cast<const WAabbNode_t*>(pData + nOff);
	nOff += static_cast<size_t>(nCellNodeBytes);
	out.cellRefs = reinterpret_cast<const uint32*>(pData + nOff);
	nOff += static_cast<size_t>(nCellRefBytes);
	out.csmNodes = reinterpret_cast<const WAabbNode_t*>(pData + nOff);
	nOff += static_cast<size_t>(nCsmNodeBytes);
	out.csmRefs = reinterpret_cast<const uint32*>(pData + nOff);

	// Validate finite bounds/transforms, node/ref ranges, and acyclicity once
	// on load so runtime traversals never bounds-fault, NaN-corrupt, or loop.
	auto isFinite3 = [](const float v[3]) -> bool {
		return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
	};

	auto checkTree = [&isFinite3](const WAabbNode_t* pNodes, uint32 nNodes, const uint32* pRefs, uint32 nRefs, uint32 nProps) -> bool {
		auto hasNoNaN3 = [](const float v[3]) -> bool {
			return !std::isnan(v[0]) && !std::isnan(v[1]) && !std::isnan(v[2]);
		};
		for (uint32 i = 0; i < nNodes; ++i)
		{
			const WAabbNode_t& n = pNodes[i];
			// Empty cell roots (numChildren == 0 && totalRefs == 0) may store +-inf
			// sentinel bounds; active nodes must have strictly finite bounds, and no
			// node may contain NaN.
			if (!hasNoNaN3(n.mins) || !hasNoNaN3(n.maxs))
				return false;
			if ((n.numChildren > 0 || n.totalRefs > 0) && (!isFinite3(n.mins) || !isFinite3(n.maxs)))
				return false;
			if (n.numChildren > 0 && static_cast<uint64>(n.firstChild) + n.numChildren > nNodes)
				return false;
			if (n.totalRefs > 0 && static_cast<uint64>(n.firstRef) + n.totalRefs > nRefs)
				return false;
			if (n.numRefs > n.totalRefs)
				return false;
		}
		for (uint32 i = 0; i < nRefs; ++i)
		{
			if (pRefs[i] >= nProps)
				return false;
		}
		// Iterative 3-color DFS cycle check (0=unvisited, 1=active, 2=done).
		std::vector<uint8> state(nNodes, 0);
		struct Frame_t { uint32 node; uint32 nextChild; };
		std::vector<Frame_t> stack;
		stack.reserve(64);
		for (uint32 root = 0; root < nNodes; ++root)
		{
			if (state[root] != 0)
				continue;
			state[root] = 1;
			stack.push_back({ root, 0 });
			while (!stack.empty())
			{
				Frame_t& top = stack.back();
				const WAabbNode_t& cur = pNodes[top.node];
				if (top.nextChild < cur.numChildren)
				{
					const uint32 child = cur.firstChild + top.nextChild++;
					if (state[child] == 1)
						return false; // cycle detected
					if (state[child] == 0)
					{
						state[child] = 1;
						stack.push_back({ child, 0 });
					}
				}
				else
				{
					state[top.node] = 2;
					stack.pop_back();
				}
			}
		}
		return true;
	};

	if (hdr.numProps > 0)
	{
		for (uint32 i = 0; i < hdr.numProps; ++i)
		{
			if (out.props[i].modelIndex >= hdr.numModels)
				return fail("prop modelIndex out of range");
			if (!isFinite3(out.props[i].origin) || !isFinite3(out.props[i].angles)
				|| !isFinite3(out.bounds[i].mins) || !isFinite3(out.bounds[i].maxs))
			{
				return fail("prop has non-finite origin, angles, or bounds");
			}
		}
	}
	if (!checkTree(out.cellNodes, hdr.numCellNodes, out.cellRefs, hdr.numCellRefs, hdr.numProps))
		return fail("cell AABB tree has invalid bounds, cycle, or out-of-range index");
	if (hdr.numCsmNodes > 0 && !checkTree(out.csmNodes, hdr.numCsmNodes, out.csmRefs, hdr.numCsmRefs, hdr.numProps))
		return fail("CSM AABB tree has invalid bounds, cycle, or out-of-range index");

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: Tag helpers for distinguishing wide solid CStaticProp objects from
//          native CStaticProp objects (0x40000000 | u16) and normal entities.
//-----------------------------------------------------------------------------
inline bool IsWidePropTag(const uint32 nTagged)
{
	return (nTagged & WIDE_PROP_TAG_MASK) == WIDE_PROP_TAG_VALUE;
}

inline uint32 MakeWidePropTag(const uint32 nSolidIdx)
{
	return WIDE_PROP_TAG_VALUE | (nSolidIdx & WIDE_PROP_INDEX_MASK);
}

inline uint32 DecodeWidePropTag(const uint32 nTagged)
{
	return nTagged & WIDE_PROP_INDEX_MASK;
}

//-----------------------------------------------------------------------------
// Purpose: Exact TFO engine.dll 0x1BDDF0 fade math.
//          Returns false when the prop is culled past fade end.
//-----------------------------------------------------------------------------
inline bool ComputePropFade(
	const float flDistSq,
	const float flInvFadeScaleSq,
	const float flFadeDistSq,
	const float flFadeRangeFraction,
	float& flOutAlpha,
	uint8& nOutFading)
{
	if (flFadeDistSq <= 0.0f)
		return false;

	const float flRangeFactor = (flFadeRangeFraction + 1.0f) * (flFadeRangeFraction + 1.0f);
	const float flEndFactor = flRangeFactor * 0.99607843f - 0.003921569f;
	const float flScaledDistSq = flDistSq * flInvFadeScaleSq;
	if (flScaledDistSq > flFadeDistSq * flEndFactor)
		return false;

	if (flScaledDistSq <= flFadeDistSq)
	{
		nOutFading = 0;
		flOutAlpha = 1.0f;
	}
	else
	{
		nOutFading = 1;
		const float flMaxSq = flFadeDistSq * flRangeFactor;
		const float flDenom = flMaxSq - flFadeDistSq;
		flOutAlpha = (flDenom > 1e-6f) ? std::clamp((flMaxSq - flScaledDistSq) / flDenom, 0.0f, 1.0f) : 0.0f;
	}
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: Select per-prop LOD matching engine.dll 0xD8C60 + 0x1BDDF0.
//          lodSteps[0..7] holds squared switch distances (initialized to FLT_MAX;
//          entries < rootLod are -FLT_MAX).
//-----------------------------------------------------------------------------
inline uint8 SelectPropLod(const float flEffDistSq, const float lodSteps[8], const int nRootLod, const int nValidLods)
{
	if (nValidLods <= 1)
		return static_cast<uint8>((std::max)(0, nRootLod));

	const int nStart = std::clamp(nRootLod, 0, nValidLods - 1);
	for (int i = nStart; i < nValidLods - 1; ++i)
	{
		if (flEffDistSq < lodSteps[i])
			return static_cast<uint8>(i);
	}
	return static_cast<uint8>(nValidLods - 1);
}

//-----------------------------------------------------------------------------
// Purpose: Classify an AABB against 4 frustum planes passing through viewOrigin
//          with inward normals planes[0..3] (matching client.dll 0x26BD70 and
//          culling_region_core.h outsideFourPlanes).
//          Returns 0 = outside, 1 = partial, 2 = completely inside.
//-----------------------------------------------------------------------------
inline int ClassifyBox4Planes(
	const __m128 vOrigin,
	const __m128 planes[4],
	const float mins[3],
	const float maxs[3])
{
	const __m128 vMin = _mm_sub_ps(_mm_setr_ps(mins[0], mins[1], mins[2], 0.0f), vOrigin);
	const __m128 vMax = _mm_sub_ps(_mm_setr_ps(maxs[0], maxs[1], maxs[2], 0.0f), vOrigin);

	bool bAllInside = true;
	for (int i = 0; i < 4; ++i)
	{
		const __m128 pMin = _mm_mul_ps(vMin, planes[i]);
		const __m128 pMax = _mm_mul_ps(vMax, planes[i]);

		// Farthest corner along plane normal: if dot < 0, entire box is outside.
		const __m128 hi = _mm_max_ps(pMin, pMax);
		alignas(16) float fHi[4];
		_mm_store_ps(fHi, hi);
		if (fHi[0] + fHi[1] + fHi[2] < 0.0f)
			return 0;

		if (bAllInside)
		{
			// Nearest corner along plane normal: if dot < 0, box straddles this plane.
			const __m128 lo = _mm_min_ps(pMin, pMax);
			alignas(16) float fLo[4];
			_mm_store_ps(fLo, lo);
			if (fLo[0] + fLo[1] + fLo[2] < 0.0f)
				bAllInside = false;
		}
	}
	return bAllInside ? 2 : 1;
}

//-----------------------------------------------------------------------------
// Purpose: Apex-style 256-bucket distance gather with configurable budget.
//          Preserves near/large props first when budget > 0, then outputs
//          selected prop indices sorted ascending (keeping model/skin/cubemap
//          order contiguous for minimal instanced draw batches).
//-----------------------------------------------------------------------------
struct GatherCandidate_t
{
	uint32 propIndex;
	float distSq;
	float scaledDist;
};

struct GatherScratch_t
{
	static constexpr uint32 NUM_BUCKETS = 256;
	std::vector<uint32> buckets[NUM_BUCKETS];

	void Clear()
	{
		for (uint32 i = 0; i < NUM_BUCKETS; ++i)
			buckets[i].clear();
	}
};

inline void GatherBucketedProps(
	const std::vector<GatherCandidate_t>& candidates,
	const uint32 nBudget,
	const float flMaxScaledDist,
	GatherScratch_t& scratch,
	std::vector<uint32>& outSelected)
{
	outSelected.clear();
	if (candidates.empty())
		return;

	if (nBudget == 0 || candidates.size() <= nBudget)
	{
		outSelected.reserve(candidates.size());
		for (const GatherCandidate_t& c : candidates)
			outSelected.push_back(c.propIndex);
		std::sort(outSelected.begin(), outSelected.end());
		return;
	}

	scratch.Clear();
	const float flInvMax = (flMaxScaledDist > 1e-4f) ? (255.0f / flMaxScaledDist) : 0.0f;
	for (const GatherCandidate_t& c : candidates)
	{
		const float flScaled = c.scaledDist * flInvMax;
		uint32 nBucket = 255u;
		if (flScaled <= 0.0f)
			nBucket = 0u;
		else if (flScaled < 255.0f)
			nBucket = static_cast<uint32>(flScaled);
		scratch.buckets[nBucket].push_back(c.propIndex);
	}

	outSelected.reserve(nBudget);
	for (uint32 b = 0; b < GatherScratch_t::NUM_BUCKETS; ++b)
	{
		const auto& bucket = scratch.buckets[b];
		if (bucket.empty())
			continue;
		const size_t nRem = nBudget - outSelected.size();
		if (bucket.size() <= nRem)
		{
			outSelected.insert(outSelected.end(), bucket.begin(), bucket.end());
		}
		else
		{
			outSelected.insert(outSelected.end(), bucket.begin(), bucket.begin() + nRem);
			break;
		}
		if (outSelected.size() >= nBudget)
			break;
	}

	std::sort(outSelected.begin(), outSelected.end());
}

//-----------------------------------------------------------------------------
// Purpose: Flat binary BVH over solid wide static props (world-space AABBs).
//          Built in ~25 ms for 200k props; lock-free immutable queries for
//          CSpatialPartition Box, Sphere, Swept Ray/Hull, and Point queries.
//-----------------------------------------------------------------------------
class WideSolidBvh
{
public:
	static constexpr uint32 LEAF_SIZE = 8;

	struct Node_t
	{
		float mins[3];
		uint32 first;  // leaf: offset into m_Indices; internal: left child index (right = left + 1)
		float maxs[3];
		uint32 count;  // >0 => leaf with 'count' items; 0 => internal node
	};

	void Clear()
	{
		decltype(m_Nodes)().swap(m_Nodes);
		decltype(m_Indices)().swap(m_Indices);
		decltype(m_ItemBounds)().swap(m_ItemBounds);
	}

	bool Empty() const { return m_Nodes.empty(); }
	uint32 NodeCount() const { return static_cast<uint32>(m_Nodes.size()); }
	uint32 ItemCount() const { return static_cast<uint32>(m_Indices.size()); }

	void Build(const WPropBounds_t* pBounds, const uint32 nCount)
	{
		Clear();
		if (!pBounds || nCount == 0)
			return;

		m_ItemBounds.assign(pBounds, pBounds + nCount);
		m_Indices.resize(nCount);
		for (uint32 i = 0; i < nCount; ++i)
			m_Indices[i] = i;

		m_Nodes.reserve((nCount / LEAF_SIZE) * 2 + 16);
		m_Nodes.emplace_back();
		BuildNode(0, 0, nCount);
	}

	template <typename Fn>
	bool QueryBox(const float qMins[3], const float qMaxs[3], Fn&& fn) const
	{
		if (m_Nodes.empty())
			return true;

		uint32 stack[128];
		uint32 sp = 0;
		stack[sp++] = 0;

		while (sp > 0)
		{
			const Node_t& node = m_Nodes[stack[--sp]];
			if (!OverlapAabb(node.mins, node.maxs, qMins, qMaxs))
				continue;

			if (node.count > 0)
			{
				const uint32 nEnd = node.first + node.count;
				for (uint32 i = node.first; i < nEnd; ++i)
				{
					const uint32 idx = m_Indices[i];
					const WPropBounds_t& b = m_ItemBounds[idx];
					if (OverlapAabb(b.mins, b.maxs, qMins, qMaxs))
					{
						if (!fn(idx))
							return false;
					}
				}
			}
			else if (sp + 2 <= 128)
			{
				stack[sp++] = node.first + 1;
				stack[sp++] = node.first;
			}
		}
		return true;
	}

	template <typename Fn>
	bool QueryPoint(const float pt[3], Fn&& fn) const
	{
		return QueryBox(pt, pt, std::forward<Fn>(fn));
	}

	template <typename Fn>
	bool QuerySphere(const float center[3], const float flRadius, Fn&& fn) const
	{
		if (m_Nodes.empty() || flRadius < 0.0f)
			return true;

		const float flRadSq = flRadius * flRadius;
		uint32 stack[128];
		uint32 sp = 0;
		stack[sp++] = 0;

		while (sp > 0)
		{
			const Node_t& node = m_Nodes[stack[--sp]];
			if (DistSqPointAabb(center, node.mins, node.maxs) > flRadSq)
				continue;

			if (node.count > 0)
			{
				const uint32 nEnd = node.first + node.count;
				for (uint32 i = node.first; i < nEnd; ++i)
				{
					const uint32 idx = m_Indices[i];
					const WPropBounds_t& b = m_ItemBounds[idx];
					if (DistSqPointAabb(center, b.mins, b.maxs) <= flRadSq)
					{
						if (!fn(idx))
							return false;
					}
				}
			}
			else if (sp + 2 <= 128)
			{
				stack[sp++] = node.first + 1;
				stack[sp++] = node.first;
			}
		}
		return true;
	}

	template <typename Fn>
	bool QueryRay(const float start[3], const float delta[3], const float extents[3], const bool bIsSwept, Fn&& fn) const
	{
		if (m_Nodes.empty())
			return true;

		if (!bIsSwept)
		{
			const float qMins[3] = { start[0] - extents[0], start[1] - extents[1], start[2] - extents[2] };
			const float qMaxs[3] = { start[0] + extents[0], start[1] + extents[1], start[2] + extents[2] };
			return QueryBox(qMins, qMaxs, std::forward<Fn>(fn));
		}

		float invDir[3];
		for (int a = 0; a < 3; ++a)
			invDir[a] = (std::fabs(delta[a]) > 1e-12f) ? (1.0f / delta[a]) : std::numeric_limits<float>::infinity();

		uint32 stack[128];
		uint32 sp = 0;
		stack[sp++] = 0;

		while (sp > 0)
		{
			const Node_t& node = m_Nodes[stack[--sp]];
			if (!IntersectRayInflatedAabb(start, delta, invDir, extents, node.mins, node.maxs))
				continue;

			if (node.count > 0)
			{
				const uint32 nEnd = node.first + node.count;
				for (uint32 i = node.first; i < nEnd; ++i)
				{
					const uint32 idx = m_Indices[i];
					const WPropBounds_t& b = m_ItemBounds[idx];
					if (IntersectRayInflatedAabb(start, delta, invDir, extents, b.mins, b.maxs))
					{
						if (!fn(idx))
							return false;
					}
				}
			}
			else if (sp + 2 <= 128)
			{
				stack[sp++] = node.first + 1;
				stack[sp++] = node.first;
			}
		}
		return true;
	}

	static bool OverlapAabb(const float aMin[3], const float aMax[3], const float bMin[3], const float bMax[3])
	{
		return aMin[0] <= bMax[0] && aMax[0] >= bMin[0]
			&& aMin[1] <= bMax[1] && aMax[1] >= bMin[1]
			&& aMin[2] <= bMax[2] && aMax[2] >= bMin[2];
	}

	static float DistSqPointAabb(const float p[3], const float lo[3], const float hi[3])
	{
		float d2 = 0.0f;
		for (int a = 0; a < 3; ++a)
		{
			if (p[a] < lo[a])
			{
				const float d = lo[a] - p[a];
				d2 += d * d;
			}
			else if (p[a] > hi[a])
			{
				const float d = p[a] - hi[a];
				d2 += d * d;
			}
		}
		return d2;
	}

	static bool IntersectRayInflatedAabb(
		const float start[3],
		const float delta[3],
		const float invDir[3],
		const float extents[3],
		const float lo[3],
		const float hi[3])
	{
		float tMin = 0.0f;
		float tMax = 1.0f;
		for (int a = 0; a < 3; ++a)
		{
			const float bLo = lo[a] - extents[a];
			const float bHi = hi[a] + extents[a];
			if (std::fabs(delta[a]) <= 1e-12f)
			{
				if (start[a] < bLo || start[a] > bHi)
					return false;
			}
			else
			{
				float t1 = (bLo - start[a]) * invDir[a];
				float t2 = (bHi - start[a]) * invDir[a];
				if (t1 > t2)
					std::swap(t1, t2);
				tMin = (std::max)(tMin, t1);
				tMax = (std::min)(tMax, t2);
				if (tMin > tMax)
					return false;
			}
		}
		return true;
	}

private:
	void BuildNode(const uint32 nNodeIdx, const uint32 nBegin, const uint32 nEnd)
	{
		float lo[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
		float hi[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		float cLo[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
		float cHi[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

		for (uint32 i = nBegin; i < nEnd; ++i)
		{
			const WPropBounds_t& b = m_ItemBounds[m_Indices[i]];
			for (int a = 0; a < 3; ++a)
			{
				lo[a] = (std::min)(lo[a], b.mins[a]);
				hi[a] = (std::max)(hi[a], b.maxs[a]);
				const float c = 0.5f * (b.mins[a] + b.maxs[a]);
				cLo[a] = (std::min)(cLo[a], c);
				cHi[a] = (std::max)(cHi[a], c);
			}
		}

		Node_t& node = m_Nodes[nNodeIdx];
		memcpy(node.mins, lo, sizeof(lo));
		memcpy(node.maxs, hi, sizeof(hi));

		const uint32 nCount = nEnd - nBegin;
		if (nCount <= LEAF_SIZE)
		{
			node.first = nBegin;
			node.count = nCount;
			return;
		}

		int nAxis = 0;
		float flSpan = cHi[0] - cLo[0];
		for (int a = 1; a < 3; ++a)
		{
			const float s = cHi[a] - cLo[a];
			if (s > flSpan)
			{
				flSpan = s;
				nAxis = a;
			}
		}

		if (flSpan < 1e-4f)
		{
			// Coincident centroids: split by index midpoint so depth stays O(log N).
			const uint32 nMid = nBegin + nCount / 2;
			const uint32 nLeft = static_cast<uint32>(m_Nodes.size());
			m_Nodes[nNodeIdx].first = nLeft;
			m_Nodes[nNodeIdx].count = 0;
			m_Nodes.emplace_back();
			m_Nodes.emplace_back();
			BuildNode(nLeft, nBegin, nMid);
			BuildNode(nLeft + 1, nMid, nEnd);
			return;
		}

		const uint32 nMid = nBegin + nCount / 2;
		std::nth_element(
			m_Indices.begin() + nBegin,
			m_Indices.begin() + nMid,
			m_Indices.begin() + nEnd,
			[this, nAxis](const uint32 a, const uint32 b) {
				const WPropBounds_t& ba = m_ItemBounds[a];
				const WPropBounds_t& bb = m_ItemBounds[b];
				return (ba.mins[nAxis] + ba.maxs[nAxis]) < (bb.mins[nAxis] + bb.maxs[nAxis]);
			});

		const uint32 nLeft = static_cast<uint32>(m_Nodes.size());
		m_Nodes[nNodeIdx].first = nLeft;
		m_Nodes[nNodeIdx].count = 0;
		m_Nodes.emplace_back();
		m_Nodes.emplace_back();
		BuildNode(nLeft, nBegin, nMid);
		BuildNode(nLeft + 1, nMid, nEnd);
	}

	std::vector<Node_t> m_Nodes;
	std::vector<uint32> m_Indices;
	std::vector<WPropBounds_t> m_ItemBounds;
};

} // namespace wide_props

#endif // WIDE_STATICPROPS_CORE_H
