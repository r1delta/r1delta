//=============================================================================//
// Purpose: Scanner divebomb physics guard.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/hl2/npc_basescanner.h"
#include <atomic>

static void(*CNPC_BaseScanner__MoveToDivebomb)(void* thisptr, float flInterval);
// CNPC_CScanner: physics object of the divebomb move.
constexpr ptrdiff_t SCANNER_PHYSICS_OBJECT_OFFSET = 600;


//-----------------------------------------------------------------------------
// Purpose: a scanner without a physics object cannot divebomb
//-----------------------------------------------------------------------------
void CNPC_BaseScanner::MoveToDivebomb(void* thisptr, float flInterval)
{
	if (!thisptr)
		return;

	if (!*reinterpret_cast<void* const*>(static_cast<const uint8*>(thisptr) + SCANNER_PHYSICS_OBJECT_OFFSET))
	{
		static std::atomic<int> s_nBudget = 64;

		if (s_nBudget.fetch_sub(1) > 0)
			Warning(eDLL_T::SERVER, "R1Delta: scanner divebomb skipped ent=%p frame=%.4f with no physics object\n", thisptr, flInterval);

		return;
	}

	CNPC_BaseScanner__MoveToDivebomb(thisptr, flInterval);
}

DECLARE_HOOK(VServerScannerDivebomb, "server_local.dll + 0x441880 : 48 89 5C 24 08 55 48 8B EC 48 83 EC 70 48 8B 01 48 8B D9", &CNPC_BaseScanner__MoveToDivebomb, static_cast<decltype(CNPC_BaseScanner__MoveToDivebomb)>(&CNPC_BaseScanner::MoveToDivebomb));
