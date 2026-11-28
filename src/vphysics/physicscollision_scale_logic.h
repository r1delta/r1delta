//=============================================================================//
//
// Purpose: Engine-free O(N) compact-surface scaling logic for scaled static
//          props (see docs/re/vphysics_scale.md).
//
//=============================================================================//
#ifndef VPHYSICS_PHYSICSCOLLISION_SCALE_LOGIC_H
#define VPHYSICS_PHYSICSCOLLISION_SCALE_LOGIC_H

#include "tier0/platform.h"
#include <cstring>
#include <vector>

// Compact surface (IVP_Compact_Surface):
//   +0x00 float   mass_center[3]
//   +0x0C float   rotation_inertia[3]
//   +0x18 float   upper_limit_radius
//   +0x1C uint32  max_factor_surface_deviation:8 | byte_size:24
//   +0x20 int32   offset_ledgetree_root
constexpr ptrdiff_t SCALE_SURFACE_MASS_CENTER_OFFSET = 0x00;
constexpr ptrdiff_t SCALE_SURFACE_RADIUS_OFFSET      = 0x18;
constexpr ptrdiff_t SCALE_SURFACE_BYTESIZE_OFFSET    = 0x1C;
constexpr ptrdiff_t SCALE_SURFACE_ROOT_OFFSET        = 0x20;
constexpr size_t    SCALE_SURFACE_HEADER_SIZE        = 48;
constexpr size_t    SCALE_SURFACE_MAX_BYTES          = (1u << 23) - 1;

// Ledge tree node (28 bytes):
//   +0x00 int32   offset_right_node (0 = terminal)
//   +0x04 int32   offset_compact_ledge (0 = none)
//   +0x08 float   center[3], radius
constexpr ptrdiff_t SCALE_NODE_RIGHT_OFFSET  = 0x00;
constexpr ptrdiff_t SCALE_NODE_LEDGE_OFFSET  = 0x04;
constexpr ptrdiff_t SCALE_NODE_CENTER_OFFSET = 0x08;
constexpr ptrdiff_t SCALE_NODE_SIZE          = 28;

// Compact ledge:
//   +0x00 int32   c_point_offset (relative to ledge)
//   +0x0C int16   n_triangles
//   +0x10         16-byte triangles; edge start point indices are uint16 at +4, +8, +12
//   points:       16 bytes each (float x, y, z, pad)
constexpr ptrdiff_t SCALE_LEDGE_POINTS_OFFSET   = 0x00;
constexpr ptrdiff_t SCALE_LEDGE_TRICOUNT_OFFSET = 0x0C;
constexpr ptrdiff_t SCALE_LEDGE_TRIS_OFFSET     = 0x10;
constexpr ptrdiff_t SCALE_TRI_SIZE              = 16;
constexpr ptrdiff_t SCALE_POINT_SIZE            = 16;

struct ScaleCompactSurfaceStats_t
{
	uint64 m_nNodesVisited = 0;
	uint64 m_nLedgesVisited = 0;
	uint64 m_nPointRefs = 0;
	uint64 m_nUniquePoints = 0;
};

template <typename T>
inline T ScaleSurface_Read(const uint8* const pBase, const ptrdiff_t nOffset)
{
	T value;
	std::memcpy(&value, pBase + nOffset, sizeof(T));
	return value;
}

inline void ScaleSurface_Mul(uint8* const pBase, const ptrdiff_t nOffset, const int nCount, const float flScale)
{
	float values[4];
	std::memcpy(values, pBase + nOffset, sizeof(float) * static_cast<size_t>(nCount));

	for (int i = 0; i < nCount; ++i)
		values[i] *= flScale;

	std::memcpy(pBase + nOffset, values, sizeof(float) * static_cast<size_t>(nCount));
}

inline size_t ScaleSurface_ByteSize(const void* const pSurface)
{
	if (!pSurface)
		return 0;

	const uint32 nWord = ScaleSurface_Read<uint32>(static_cast<const uint8*>(pSurface), SCALE_SURFACE_BYTESIZE_OFFSET);
	return static_cast<size_t>(nWord >> 8);
}

//-----------------------------------------------------------------------------
// Purpose: O(1)-amortized flat open-addressing pointer set for point dedup
//-----------------------------------------------------------------------------
class CScalePointerSet
{
public:
	void Reset(const size_t nExpectedUnique)
	{
		size_t nCap = 256;
		const size_t nWanted = nExpectedUnique * 2;
		while (nCap < nWanted && nCap < (size_t(1) << 26))
			nCap <<= 1;

		m_Slots.assign(nCap, 0);
		m_nMask = nCap - 1;
		m_nCount = 0;
	}

	// Returns true if the pointer was newly inserted (not previously seen).
	bool Insert(const uintp nPtr)
	{
		if ((m_nCount + 1) * 2 > m_Slots.size())
			Grow();

		size_t nIdx = Hash(nPtr) & m_nMask;
		for (;;)
		{
			const uintp nCur = m_Slots[nIdx];
			if (nCur == 0)
			{
				m_Slots[nIdx] = nPtr;
				++m_nCount;
				return true;
			}
			if (nCur == nPtr)
				return false;
			nIdx = (nIdx + 1) & m_nMask;
		}
	}

	size_t Size() const { return m_nCount; }

private:
	static size_t Hash(uintp x)
	{
		// 16-byte aligned IVP points have low 4 bits == 0; shift before mixing.
		x >>= 4;
		x ^= x >> 30;
		x *= 0xBF58476D1CE4E5B9ULL;
		x ^= x >> 27;
		x *= 0x94D049BB133111EBULL;
		x ^= x >> 31;
		return static_cast<size_t>(x);
	}

	void Grow()
	{
		std::vector<uintp> oldSlots;
		oldSlots.swap(m_Slots);

		const size_t nNewCap = oldSlots.empty() ? 256 : (oldSlots.size() << 1);
		m_Slots.assign(nNewCap, 0);
		m_nMask = nNewCap - 1;

		for (const uintp nPtr : oldSlots)
		{
			if (nPtr == 0)
				continue;

			size_t nIdx = Hash(nPtr) & m_nMask;
			while (m_Slots[nIdx] != 0)
				nIdx = (nIdx + 1) & m_nMask;
			m_Slots[nIdx] = nPtr;
		}
	}

	std::vector<uintp> m_Slots;
	size_t m_nMask = 0;
	size_t m_nCount = 0;
};

//-----------------------------------------------------------------------------
// Purpose: scales an IVP_Compact_Surface in place in O(N) time with bit-exact
//          equivalence to stock vphysics.dll+0xA9770
//-----------------------------------------------------------------------------
inline void ScaleCompactSurface_Fast(void* const pSurface, const float flScale,
	ScaleCompactSurfaceStats_t* const pOutStats = nullptr)
{
	if (!pSurface)
		return;

	uint8* const pBytes = static_cast<uint8*>(pSurface);
	const int32 nRoot = ScaleSurface_Read<int32>(pBytes, SCALE_SURFACE_ROOT_OFFSET);

	ScaleCompactSurfaceStats_t stats{};

	if (nRoot != 0)
	{
		// Size estimate from byte_size: ~1 point per 48-64 bytes for tetra surfaces.
		const size_t nBytes = ScaleSurface_ByteSize(pBytes);
		const size_t nEstUnique = (nBytes >= SCALE_SURFACE_HEADER_SIZE && nBytes <= SCALE_SURFACE_MAX_BYTES)
			? (nBytes / 48u + 32u)
			: 128u;

		thread_local CScalePointerSet s_SeenPoints;
		thread_local std::vector<uint8*> s_Stack;

		s_SeenPoints.Reset(nEstUnique);
		s_Stack.clear();
		s_Stack.push_back(pBytes + nRoot);

		while (!s_Stack.empty())
		{
			uint8* const pNode = s_Stack.back();
			s_Stack.pop_back();
			++stats.m_nNodesVisited;

			const int32 nRight = ScaleSurface_Read<int32>(pNode, SCALE_NODE_RIGHT_OFFSET);
			if (nRight != 0)
			{
				s_Stack.push_back(pNode + SCALE_NODE_SIZE);
				s_Stack.push_back(pNode + nRight);
			}

			const int32 nLedge = ScaleSurface_Read<int32>(pNode, SCALE_NODE_LEDGE_OFFSET);
			if (nLedge != 0)
			{
				++stats.m_nLedgesVisited;
				uint8* const pLedge = pNode + nLedge;
				uint8* const pPoints = pLedge + ScaleSurface_Read<int32>(pLedge, SCALE_LEDGE_POINTS_OFFSET);
				const int nTris = ScaleSurface_Read<int16>(pLedge, SCALE_LEDGE_TRICOUNT_OFFSET);

				for (int i = 0; i < nTris; ++i)
				{
					const uint8* const pTri = pLedge + SCALE_LEDGE_TRIS_OFFSET + SCALE_TRI_SIZE * i;
					for (ptrdiff_t nEdge = 4; nEdge <= 12; nEdge += 4)
					{
						++stats.m_nPointRefs;
						uint8* const pPoint = pPoints + SCALE_POINT_SIZE * ScaleSurface_Read<uint16>(pTri, nEdge);
						if (s_SeenPoints.Insert(reinterpret_cast<uintp>(pPoint)))
							ScaleSurface_Mul(pPoint, 0, 3, flScale);
					}
				}
			}

			ScaleSurface_Mul(pNode, SCALE_NODE_CENTER_OFFSET, 4, flScale);
		}

		stats.m_nUniquePoints = s_SeenPoints.Size();
	}

	ScaleSurface_Mul(pBytes, SCALE_SURFACE_MASS_CENTER_OFFSET, 3, flScale);
	ScaleSurface_Mul(pBytes, SCALE_SURFACE_RADIUS_OFFSET, 1, flScale);

	if (pOutStats)
		*pOutStats = stats;
}

#endif // VPHYSICS_PHYSICSCOLLISION_SCALE_LOGIC_H
