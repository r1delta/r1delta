//=============================================================================//
//
// Purpose: Unit tests for O(N) compact-surface scaling
//          (src/vphysics/physicscollision_scale_logic.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "game_tests.h"
#include "vphysics/physicscollision_scale_logic.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace
{
	struct MockPoint_t
	{
		float x, y, z, pad;
	};
	static_assert(sizeof(MockPoint_t) == SCALE_POINT_SIZE, "MockPoint_t size");

	struct MockTri_t
	{
		uint32 info;
		uint32 e0, e1, e2;
	};
	static_assert(sizeof(MockTri_t) == SCALE_TRI_SIZE, "MockTri_t size");

	struct MockNode_t
	{
		int32 offsetRight;
		int32 offsetLedge;
		float cx, cy, cz, radius;
		uint8 box[3], pad;
	};
	static_assert(sizeof(MockNode_t) == SCALE_NODE_SIZE, "MockNode_t size");

	// Exact reference implementation of stock vphysics.dll+0xA9770 / 0x9EA00.
	static void ScalePointOnce_Stock(uint8* const pPoint, const float flScale, std::vector<uint8*>& scaled)
	{
		for (uint8* const p : scaled)
		{
			if (p == pPoint)
				return;
		}
		scaled.push_back(pPoint);
		ScaleSurface_Mul(pPoint, 0, 3, flScale);
	}

	static void WalkNode_Stock(uint8* const pNode, const float flScale, std::vector<uint8*>& scaled)
	{
		const int32 nRight = ScaleSurface_Read<int32>(pNode, SCALE_NODE_RIGHT_OFFSET);
		if (nRight != 0)
		{
			WalkNode_Stock(pNode + SCALE_NODE_SIZE, flScale, scaled);
			WalkNode_Stock(pNode + nRight, flScale, scaled);
		}
		const int32 nLedge = ScaleSurface_Read<int32>(pNode, SCALE_NODE_LEDGE_OFFSET);
		if (nLedge != 0)
		{
			uint8* const pLedge = pNode + nLedge;
			uint8* const pPoints = pLedge + ScaleSurface_Read<int32>(pLedge, SCALE_LEDGE_POINTS_OFFSET);
			const int nTris = ScaleSurface_Read<int16>(pLedge, SCALE_LEDGE_TRICOUNT_OFFSET);
			for (int i = 0; i < nTris; ++i)
			{
				const uint8* const pTri = pLedge + SCALE_LEDGE_TRIS_OFFSET + SCALE_TRI_SIZE * i;
				for (ptrdiff_t nEdge = 4; nEdge <= 12; nEdge += 4)
					ScalePointOnce_Stock(pPoints + SCALE_POINT_SIZE * ScaleSurface_Read<uint16>(pTri, nEdge), flScale, scaled);
			}
		}
		ScaleSurface_Mul(pNode, SCALE_NODE_CENTER_OFFSET, 4, flScale);
	}

	static void ScaleCompactSurface_StockRef(void* const pSurface, const float flScale)
	{
		uint8* const pBytes = static_cast<uint8*>(pSurface);
		const int32 nRoot = ScaleSurface_Read<int32>(pBytes, SCALE_SURFACE_ROOT_OFFSET);
		if (nRoot != 0)
		{
			std::vector<uint8*> scaled;
			WalkNode_Stock(pBytes + nRoot, flScale, scaled);
		}
		ScaleSurface_Mul(pBytes, SCALE_SURFACE_MASS_CENTER_OFFSET, 3, flScale);
		ScaleSurface_Mul(pBytes, SCALE_SURFACE_RADIUS_OFFSET, 1, flScale);
	}

	// Builds a synthetic IVP_Compact_Surface with nTetras tetrahedron ledges
	// (plus an optional shared point pool and virtual outer hull at the root).
	static std::vector<uint8> BuildSyntheticSurface(const int nTetras, const bool bWithRootHull, const bool bSharedPool)
	{
		const size_t nHeaderSize = SCALE_SURFACE_HEADER_SIZE;
		const size_t nLedgeNoPts = 16 + 4 * SCALE_TRI_SIZE; // 80 bytes
		const size_t nLedgeWithPts = nLedgeNoPts + 4 * SCALE_POINT_SIZE; // 144 bytes

		const size_t nLedgesTotal = static_cast<size_t>(nTetras) + (bWithRootHull ? 1u : 0u);
		const size_t nNodes = (nTetras <= 1) ? 1u : static_cast<size_t>(2 * nTetras - 1);

		size_t nCur = nHeaderSize;
		std::vector<size_t> ledgeOffs(nLedgesTotal, 0);
		for (size_t i = 0; i < nLedgesTotal; ++i)
		{
			ledgeOffs[i] = nCur;
			nCur += bSharedPool ? nLedgeNoPts : nLedgeWithPts;
		}
		const size_t nSharedPoolOff = nCur;
		if (bSharedPool)
			nCur += 8 * SCALE_POINT_SIZE; // 8 shared points referenced by all ledges

		const size_t nRootOff = nCur;
		const size_t nTotalBytes = nRootOff + nNodes * SCALE_NODE_SIZE;
		std::vector<uint8> buf(nTotalBytes, 0);

		// Header: mass_center = (1.5, -2.25, 3.75), inertia = (1, 2, 3), radius = 12.5
		const float hdrFloats[7] = { 1.5f, -2.25f, 3.75f, 1.0f, 2.0f, 3.0f, 12.5f };
		std::memcpy(buf.data(), hdrFloats, sizeof(hdrFloats));
		const uint32 nSizeWord = (static_cast<uint32>(nTotalBytes) << 8) | 250u;
		std::memcpy(buf.data() + SCALE_SURFACE_BYTESIZE_OFFSET, &nSizeWord, 4);
		const int32 nRootI32 = static_cast<int32>(nRootOff);
		std::memcpy(buf.data() + SCALE_SURFACE_ROOT_OFFSET, &nRootI32, 4);

		// Populate ledges
		static constexpr uint16 kTetraTris[4][3] = { {0, 1, 2}, {1, 0, 3}, {2, 1, 3}, {0, 2, 3} };
		for (size_t li = 0; li < nLedgesTotal; ++li)
		{
			uint8* const pLedge = buf.data() + ledgeOffs[li];
			const int32 nPtOff = bSharedPool
				? static_cast<int32>(nSharedPoolOff - ledgeOffs[li])
				: static_cast<int32>(nLedgeNoPts);
			std::memcpy(pLedge + SCALE_LEDGE_POINTS_OFFSET, &nPtOff, 4);
			const int16 nTris = 4;
			std::memcpy(pLedge + SCALE_LEDGE_TRICOUNT_OFFSET, &nTris, 2);

			for (int t = 0; t < 4; ++t)
			{
				MockTri_t tri{};
				tri.info = static_cast<uint32>(t);
				const uint16 nBase = bSharedPool ? static_cast<uint16>((li + static_cast<size_t>(t)) & 3u) : 0u;
				tri.e0 = static_cast<uint32>(kTetraTris[t][0] + nBase) | (0x1234u << 16);
				tri.e1 = static_cast<uint32>(kTetraTris[t][1] + nBase) | (0x2345u << 16);
				tri.e2 = static_cast<uint32>(kTetraTris[t][2] + nBase) | (0x3456u << 16);
				std::memcpy(pLedge + SCALE_LEDGE_TRIS_OFFSET + SCALE_TRI_SIZE * t, &tri, sizeof(tri));
			}

			if (!bSharedPool)
			{
				for (int p = 0; p < 4; ++p)
				{
					MockPoint_t pt{
						static_cast<float>(li) * 0.25f + static_cast<float>(p) + 0.5f,
						-static_cast<float>(li) * 0.125f - static_cast<float>(p),
						static_cast<float>(p) * 3.5f - 1.25f,
						999.0f // padding sentinel: must NOT be scaled!
					};
					std::memcpy(pLedge + nLedgeNoPts + SCALE_POINT_SIZE * p, &pt, sizeof(pt));
				}
			}
		}

		if (bSharedPool)
		{
			for (int p = 0; p < 8; ++p)
			{
				MockPoint_t pt{ static_cast<float>(p + 1) * 2.0f, -static_cast<float>(p + 1), static_cast<float>(p) * 0.5f, 777.0f };
				std::memcpy(buf.data() + nSharedPoolOff + SCALE_POINT_SIZE * p, &pt, sizeof(pt));
			}
		}

		// Build a balanced binary ledge tree in pre-order (left child = next node).
		size_t nNextNode = 0;
		auto buildTree = [&](auto&& self, const int lo, const int hi) -> size_t
		{
			const size_t myIdx = nNextNode++;
			const size_t myOff = nRootOff + myIdx * SCALE_NODE_SIZE;
			MockNode_t node{};
			node.cx = static_cast<float>(lo + hi) * 0.5f;
			node.cy = -static_cast<float>(lo);
			node.cz = static_cast<float>(hi);
			node.radius = static_cast<float>(hi - lo + 1) * 1.25f;
			node.box[0] = 128; node.box[1] = 200; node.box[2] = 250; node.pad = 0;

			if (lo == hi)
			{
				node.offsetRight = 0;
				node.offsetLedge = static_cast<int32>(ledgeOffs[static_cast<size_t>(lo)] - myOff);
				std::memcpy(buf.data() + myOff, &node, sizeof(node));
				return 1;
			}

			const int mid = (lo + hi) / 2;
			const size_t leftCount = self(self, lo, mid);
			const size_t rightCount = self(self, mid + 1, hi);
			node.offsetRight = static_cast<int32>((1 + leftCount) * SCALE_NODE_SIZE);
			node.offsetLedge = (myIdx == 0 && bWithRootHull)
				? static_cast<int32>(ledgeOffs[static_cast<size_t>(nTetras)] - myOff)
				: 0;
			std::memcpy(buf.data() + myOff, &node, sizeof(node));
			return 1 + leftCount + rightCount;
		};

		if (nTetras > 0)
			buildTree(buildTree, 0, nTetras - 1);

		return buf;
	}
}

void PhysicsCollisionScale_RunTests()
{
	// 1. Multi-ledge surface with root virtual hull: bit-exact match vs stock O(N^2) reference.
	{
		std::vector<uint8> fastBuf = BuildSyntheticSurface(64, true, false);
		std::vector<uint8> stockBuf = fastBuf;

		ScaleCompactSurfaceStats_t stats{};
		ScaleCompactSurface_Fast(fastBuf.data(), 2.35f, &stats);
		ScaleCompactSurface_StockRef(stockBuf.data(), 2.35f);

		::Check(fastBuf == stockBuf, "vphysics_scale: 64-tetra surface with root hull matches stock bit-for-bit");
		::Check(stats.m_nUniquePoints == 65 * 4, "vphysics_scale: 64 tetras + root hull scaled 260 unique points");
		::Check(stats.m_nPointRefs == 65 * 12, "vphysics_scale: visited all 780 triangle corner refs");
		// Verify inertia (+0x0C..+0x14) untouched and mass_center/radius scaled.
		::Check(std::fabs(ScaleSurface_Read<float>(fastBuf.data(), 0x00) - 1.5f * 2.35f) < 1e-5f,
			"vphysics_scale: mass_center.x scaled");
		::Check(std::fabs(ScaleSurface_Read<float>(fastBuf.data(), 0x0C) - 1.0f) < 1e-6f,
			"vphysics_scale: rotation_inertia untouched");
		::Check(std::fabs(ScaleSurface_Read<float>(fastBuf.data(), 0x18) - 12.5f * 2.35f) < 1e-5f,
			"vphysics_scale: upper_limit_radius scaled");
	}

	// 2. Shared point pool across many ledges: each shared point scaled EXACTLY ONCE (not multiplied repeatedly!).
	{
		std::vector<uint8> fastBuf = BuildSyntheticSurface(40, true, true);
		std::vector<uint8> stockBuf = fastBuf;

		ScaleCompactSurfaceStats_t stats{};
		ScaleCompactSurface_Fast(fastBuf.data(), 1.75f, &stats);
		ScaleCompactSurface_StockRef(stockBuf.data(), 1.75f);

		::Check(fastBuf == stockBuf, "vphysics_scale: shared point pool matches stock bit-for-bit");
		::Check(stats.m_nUniquePoints <= 8 && stats.m_nUniquePoints >= 4,
			"vphysics_scale: shared points deduplicated to unique pool entries");
	}

	// 3. Zero root offset (degenerate header-only surface): scales header without crashing.
	{
		std::vector<uint8> fastBuf(SCALE_SURFACE_HEADER_SIZE, 0);
		const float hdr[7] = { 2.0f, -4.0f, 8.0f, 1.0f, 1.0f, 1.0f, 5.0f };
		std::memcpy(fastBuf.data(), hdr, sizeof(hdr));
		std::vector<uint8> stockBuf = fastBuf;

		ScaleCompactSurface_Fast(fastBuf.data(), 0.5f);
		ScaleCompactSurface_StockRef(stockBuf.data(), 0.5f);
		::Check(fastBuf == stockBuf, "vphysics_scale: zero-root surface matches stock bit-for-bit");
	}

	// 4. Large 32,742-tetrahedron Kings Canyon chalk rock scale test (130,968 unique points, 392,904 refs):
	//    verifies O(N) hash table handles growth, scales every point exactly once, and leaves padding intact.
	{
		constexpr int kChalkTris = 32742;
		std::vector<uint8> buf = BuildSyntheticSurface(kChalkTris, false, false);
		ScaleCompactSurfaceStats_t stats{};
		ScaleCompactSurface_Fast(buf.data(), 2.0f, &stats);

		::Check(stats.m_nUniquePoints == static_cast<uint64>(kChalkTris) * 4u,
			"vphysics_scale: 32,742-tetra chalk rock scales all 130,968 unique points");
		::Check(stats.m_nPointRefs == static_cast<uint64>(kChalkTris) * 12u,
			"vphysics_scale: 32,742-tetra chalk rock visits all 392,904 edge refs");
		// Spot-check first and last ledge points + untouched padding sentinel (999.0f).
		const size_t nFirstPtOff = SCALE_SURFACE_HEADER_SIZE + 80;
		const size_t nLastPtOff = SCALE_SURFACE_HEADER_SIZE + static_cast<size_t>(kChalkTris - 1) * 144 + 80;
		::Check(std::fabs(ScaleSurface_Read<float>(buf.data(), static_cast<ptrdiff_t>(nFirstPtOff)) - 0.5f * 2.0f) < 1e-5f,
			"vphysics_scale: chalk rock first point scaled by 2.0");
		::Check(std::fabs(ScaleSurface_Read<float>(buf.data(), static_cast<ptrdiff_t>(nFirstPtOff + 12)) - 999.0f) < 1e-5f,
			"vphysics_scale: chalk rock first point pad untouched");
		const float flExpectedLastX = (static_cast<float>(kChalkTris - 1) * 0.25f + 0.5f) * 2.0f;
		::Check(std::fabs(ScaleSurface_Read<float>(buf.data(), static_cast<ptrdiff_t>(nLastPtOff)) - flExpectedLastX) < 1e-2f,
			"vphysics_scale: chalk rock last point scaled by 2.0");
		::Check(std::fabs(ScaleSurface_Read<float>(buf.data(), static_cast<ptrdiff_t>(nLastPtOff + 12)) - 999.0f) < 1e-5f,
			"vphysics_scale: chalk rock last point pad untouched");
	}
}
