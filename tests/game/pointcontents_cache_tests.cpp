//===========================================================================//
//
// Purpose: Unit tests for CGameMovementPointContentsCache (64-player
//          replacement for CGameMovement::m_CachedGetPointContents[16][3]).
//
//===========================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "game/shared/maxplayers_pointcontents_cache.h"

void PointContentsCache_RunTests()
{
	CGameMovementPointContentsCache cache;

	// All 64 player indices (0..63, entity indices 1..64) x 3 slots cache independently.
	int nEvalCount = 0;
	for (int nPlayer = 0; nPlayer < GAMEMOVEMENT_PC_CACHE_PLAYERS; ++nPlayer)
	{
		for (int nSlot = 0; nSlot < GAMEMOVEMENT_PC_CACHE_SLOTS; ++nSlot)
		{
			const float vecPos[3] = { static_cast<float>(nPlayer * 10), static_cast<float>(nSlot * 5), 641.0f };
			const int nExpected = (nPlayer + 1) * 10 + nSlot;
			const int nFirst = cache.GetOrCompute(nPlayer, nSlot, vecPos, [&]() { ++nEvalCount; return nExpected; });
			::Check(nFirst == nExpected, "point contents cache: initial miss returns computed value");
		}
	}
	::Check(nEvalCount == GAMEMOVEMENT_PC_CACHE_PLAYERS * GAMEMOVEMENT_PC_CACHE_SLOTS,
		"point contents cache: initial fill evaluates each (player, slot) once");

	// Re-querying entity index 21 (index 20, the mp_angel_city crash index) and
	// index 63 within distance^2 <= 1.0 hits the cache without re-evaluating.
	const int nCountBeforeHits = nEvalCount;
	{
		const float vecNear[3] = { 200.5f, 0.5f, 641.5f }; // dx^2+dy^2+dz^2 = 0.75 <= 1.0
		const int nHit = cache.GetOrCompute(20, 0, vecNear, [&]() { ++nEvalCount; return 999; });
		::Check(nHit == 210, "point contents cache: player index 20 slot 0 hits within dist^2 <= 1.0");
	}
	{
		const float vecExact[3] = { 630.0f, 10.0f, 641.0f };
		const int nHit = cache.GetOrCompute(63, 2, vecExact, [&]() { ++nEvalCount; return 999; });
		::Check(nHit == 642, "point contents cache: player index 63 slot 2 hits");
	}
	::Check(nEvalCount == nCountBeforeHits, "point contents cache: cache hits do not invoke evaluator");

	// Moving farther than distance^2 > 1.0 re-evaluates and updates the cached entry.
	{
		const float vecFar[3] = { 202.0f, 0.0f, 641.0f }; // dx^2 = 4.0 > 1.0
		const int nMiss = cache.GetOrCompute(20, 0, vecFar, [&]() { ++nEvalCount; return 0x20; });
		::Check(nMiss == 0x20, "point contents cache: distance^2 > 1.0 recomputes");
		::Check(nEvalCount == nCountBeforeHits + 1, "point contents cache: miss increments eval count");

		const int nHit2 = cache.GetOrCompute(20, 0, vecFar, [&]() { ++nEvalCount; return 0x10; });
		::Check(nHit2 == 0x20 && nEvalCount == nCountBeforeHits + 1, "point contents cache: updated point is cached");
	}

	// InvalidateAll (called on ProcessMovement) invalidates all 64 slots in O(1).
	cache.InvalidateAll();
	{
		const int nBeforeInv = nEvalCount;
		const float vecPos[3] = { 202.0f, 0.0f, 641.0f };
		const int nAfterInv = cache.GetOrCompute(20, 0, vecPos, [&]() { ++nEvalCount; return 0x10; });
		::Check(nAfterInv == 0x10 && nEvalCount == nBeforeInv + 1, "point contents cache: InvalidateAll forces recompute");
	}

	// Out-of-range player indices and slots safely bypass the cache without OOB writes.
	{
		const int nBeforeOob = nEvalCount;
		const float vecPos[3] = { 0.0f, 0.0f, 0.0f };
		::Check(cache.GetOrCompute(-1, 0, vecPos, [&]() { ++nEvalCount; return 7; }) == 7,
			"point contents cache: negative player index falls back safely");
		::Check(cache.GetOrCompute(GAMEMOVEMENT_PC_CACHE_PLAYERS, 0, vecPos, [&]() { ++nEvalCount; return 8; }) == 8,
			"point contents cache: player index >= 64 falls back safely");
		::Check(cache.GetOrCompute(0, -1, vecPos, [&]() { ++nEvalCount; return 9; }) == 9,
			"point contents cache: negative slot falls back safely");
		::Check(cache.GetOrCompute(0, GAMEMOVEMENT_PC_CACHE_SLOTS, vecPos, [&]() { ++nEvalCount; return 10; }) == 10,
			"point contents cache: slot >= 3 falls back safely");
		::Check(nEvalCount == nBeforeOob + 4, "point contents cache: out-of-range queries never cache");
	}

	// Client/server movement objects own distinct caches. Invalidating one
	// must not discard another object's current per-player query.
	{
		CGameMovementPointContentsCache other;
		const float point[3] = { 10.0f, 20.0f, 30.0f };
		const float boundary[3] = { 11.0f, 20.0f, 30.0f };
		int calls = 0;
		::Check(other.GetOrCompute(63, 2, point, [&]() { ++calls; return 0x20; }) == 0x20,
			"point contents cache: second movement object computes independently");
		cache.InvalidateAll();
		::Check(other.GetOrCompute(63, 2, boundary, [&]() { ++calls; return 0; }) == 0x20 && calls == 1,
			"point contents cache: distance squared exactly one hits and other object's invalidation is isolated");
		other.InvalidateAll();
		::Check(other.GetOrCompute(63, 2, point, [&]() { ++calls; return 0x10; }) == 0x10 && calls == 2,
			"point contents cache: own move invalidates the highest player and cache slot");
	}
}
