//=============================================================================//
//
// Purpose: 64-player replacement storage for CGameMovement's per-player point
//          contents cache (m_CachedGetPointContents[16][3] at +0x48 and
//          m_CachedGetPointContentsPoint[16][3] at +0x108).
//
// Stock server_local.dll (+0x156AA0) and client.dll (+0x1D4F30) index both
// [16][3] arrays by (entindex - 1) without a bounds check. On a 64-slot game:
//   - entindex 17 (index 16) clobbers m_bInStuckTest (+0x34A) and +0x34C..
//   - entindex 21 (index 20, slot 0) writes point.z to +0x3E0, overwriting the
//     low 32 bits of ITraceListData* m_pTraceListData (+0x3E0) and crashing
//     CGameMovement::SetupMovementBounds on both server and client
//     (e.g. mp_angel_city spawn z=641.0f -> 0x44204000).
//   - entindex 22..64 writes past the 0x4A0-byte CGameMovement object into
//     g_GameMovementB and neighbouring statics.
//
// ProcessMovement resets the cache on every move, so keeping a generation
// counter per movement object invalidates all 64 players in O(1).
//
//=============================================================================//
#ifndef SHARED_MAXPLAYERS_POINTCONTENTS_CACHE_H
#define SHARED_MAXPLAYERS_POINTCONTENTS_CACHE_H

#include "tier0/platform.h"
#include "public/engine/maxplayers.h"

constexpr int GAMEMOVEMENT_PC_CACHE_SLOTS = 3;
constexpr int GAMEMOVEMENT_PC_CACHE_PLAYERS = MAX_CLIENTS_SDK;
constexpr float GAMEMOVEMENT_PC_CACHE_DIST_SQR = 1.0f;
constexpr int GAMEMOVEMENT_PC_MASK_WATER = 0x30; // CONTENTS_WATER | CONTENTS_SLIME

class CGameMovementPointContentsCache
{
public:
	void InvalidateAll()
	{
		if (++m_nGeneration == 0)
		{
			for (int i = 0; i < GAMEMOVEMENT_PC_CACHE_PLAYERS; ++i)
			{
				for (int j = 0; j < GAMEMOVEMENT_PC_CACHE_SLOTS; ++j)
					m_Entries[i][j].m_nGeneration = 0;
			}
			m_nGeneration = 1;
		}
	}

	template<typename EvalFn>
	int GetOrCompute(const int nPlayerIndex, const int nSlot, const float vecPoint[3], EvalFn&& evalFn)
	{
		if (nPlayerIndex < 0 || nPlayerIndex >= GAMEMOVEMENT_PC_CACHE_PLAYERS ||
			nSlot < 0 || nSlot >= GAMEMOVEMENT_PC_CACHE_SLOTS)
		{
			return evalFn();
		}

		Entry_t& entry = m_Entries[nPlayerIndex][nSlot];
		if (entry.m_nGeneration == m_nGeneration)
		{
			const float dx = vecPoint[0] - entry.m_vecPoint[0];
			const float dy = vecPoint[1] - entry.m_vecPoint[1];
			const float dz = vecPoint[2] - entry.m_vecPoint[2];
			if (dx * dx + dy * dy + dz * dz <= GAMEMOVEMENT_PC_CACHE_DIST_SQR)
				return entry.m_nContents;
		}

		const int nContents = evalFn();
		entry.m_nGeneration = m_nGeneration;
		entry.m_nContents = nContents;
		entry.m_vecPoint[0] = vecPoint[0];
		entry.m_vecPoint[1] = vecPoint[1];
		entry.m_vecPoint[2] = vecPoint[2];
		return nContents;
	}

private:
	struct Entry_t
	{
		uint64 m_nGeneration = 0;
		int m_nContents = 0;
		float m_vecPoint[3] = {};
	};

	uint64 m_nGeneration = 1;
	Entry_t m_Entries[GAMEMOVEMENT_PC_CACHE_PLAYERS][GAMEMOVEMENT_PC_CACHE_SLOTS];
};

#endif // SHARED_MAXPLAYERS_POINTCONTENTS_CACHE_H
