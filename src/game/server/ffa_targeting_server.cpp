//=============================================================================//
//
// Purpose: Server side of the FFA (free for all) targeting rules
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/ffa_targeting_server.h"
#include "game/server/util_server.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/midfunction_jump.h"

// CBaseEntity members.
constexpr ptrdiff_t SERVER_BOSS_PLAYER_HANDLE_OFFSET = 0x560;
constexpr ptrdiff_t SERVER_TEAM_OFFSET = 0x47C;

// CGlobalEntityList entry: entity pointer, serial number.
constexpr size_t SERVER_ENTITY_ENTRY_SIZE = 48;
constexpr ptrdiff_t SERVER_ENTITY_ENTRY_SERIAL_OFFSET = 8;
constexpr uint32 ENTITY_HANDLE_INVALID = 0xFFFFFFFF;
constexpr uint32 ENTITY_HANDLE_INDEX_MASK = 0xFFFF;
constexpr uint32 ENTITY_HANDLE_SERIAL_SHIFT = 16;
constexpr uint32 MAX_SERVER_ENTITIES = 0x4000;

// Replaced instructions at the smart ammo team gates.
constexpr size_t SMARTAMMO_OWNER_GATE_SIZE = 13;  // cmp [rbx+47Ch], eax; jnz accept; jmp reject
constexpr size_t SMARTAMMO_PLAYER_GATE_SIZE = 12; // cmp [rbx+47Ch], eax; jz reject

// Bridge continuations, read by ffa_targeting_bridges.asm.
extern "C" uintp g_pFfaServerSmartAmmoAccept = 0;
extern "C" uintp g_pFfaServerSmartAmmoReject = 0;
extern "C" void FFA_ServerSmartAmmoBridge();

static CMidFunctionJump s_SmartAmmoOwnerGateJump;
static CMidFunctionJump s_SmartAmmoPlayerGateJump;

//-----------------------------------------------------------------------------
// Purpose: resolves an entity handle through the server's entity list
//-----------------------------------------------------------------------------
void* Server_EntityFromHandle(const uint32 nHandle)
{
	if (nHandle == ENTITY_HANDLE_INVALID)
		return nullptr;

	const uint32 nIndex = nHandle & ENTITY_HANDLE_INDEX_MASK;

	if (nIndex >= MAX_SERVER_ENTITIES)
		return nullptr;

	const uint8* const pEntry = g_pServerEntityList + static_cast<size_t>(nIndex) * SERVER_ENTITY_ENTRY_SIZE;

	if (*reinterpret_cast<const uint32*>(pEntry + SERVER_ENTITY_ENTRY_SERIAL_OFFSET) != (nHandle >> ENTITY_HANDLE_SERIAL_SHIFT))
		return nullptr;

	return *reinterpret_cast<void* const*>(pEntry);
}

static void* Server_GetBossPlayer(void* pEntity)
{
	return Server_EntityFromHandle(*reinterpret_cast<const uint32*>(
		static_cast<const uint8*>(pEntity) + SERVER_BOSS_PLAYER_HANDLE_OFFSET));
}


static void* Server_GetOwner(void* pEntity)
{
	return static_cast<const CBaseEntity*>(pEntity)->CBaseEntity::GetOwnerEntity();
}

static bool Server_IsPlayer(void* pEntity)
{
	// Preserve the original nullable metadata guards; dispatch itself uses
	// CBaseEntity's recovered virtual contract rather than an erased slot.
	const void* const* const pVTable = *reinterpret_cast<const void* const* const*>(pEntity);
	if (!pVTable || !pVTable[86])
		return false;

	return static_cast<const CBaseEntity*>(pEntity)->IsPlayer();
}

static bool Server_IsAlive(void* pEntity)
{
	return static_cast<const CBaseEntity*>(pEntity)->IsAliveForTargeting();
}

static const FfaEntityApi_t s_ServerEntityApi =
{
	&Server_IsPlayer,
	&Server_GetBossPlayer,
	&Server_GetOwner,
	&Server_IsAlive,
};

//-----------------------------------------------------------------------------
// Purpose: relation of a smart ammo candidate and the attacker; called by
//          FFA_ServerSmartAmmoBridge
//-----------------------------------------------------------------------------
extern "C" unsigned char FFA_ServerLiveRelationThunk(void* pFirst, void* pSecond)
{
	return static_cast<unsigned char>(FFA_ResolveRelation(s_ServerEntityApi, FFA_IsServerFfaBased(), pFirst, pSecond, true));
}

//-----------------------------------------------------------------------------
// Purpose: the game's observer target rule, with the FFA exception: a target
//          that is not a player, or an active player that is not observing,
//          and on the observer's team (or any player in FFA modes)
//-----------------------------------------------------------------------------
bool Server_IsObserverTarget(CBaseEntity* const pObserver, CBaseEntity* const pCandidate)
{
	const uint8* const pCandidateBytes = reinterpret_cast<const uint8*>(pCandidate);

	const bool bEligible = !FFA_IsPlayer(s_ServerEntityApi, pCandidate) ||
		(pCandidate != pObserver &&
			*reinterpret_cast<const int*>(pCandidateBytes + FFA_PLAYER_OBSERVER_MODE_OFFSET) == 0 &&
			pCandidateBytes[FFA_PLAYER_ACTIVE_OFFSET] != 0);

	if (!bEligible)
		return false;

	const bool bSameTeam = *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(pObserver) + SERVER_TEAM_OFFSET) ==
		*reinterpret_cast<const int*>(pCandidateBytes + SERVER_TEAM_OFFSET);

	return bSameTeam || FFA_IsValidObserverTarget(s_ServerEntityApi, true, pObserver, pCandidate);
}



ON_DLL_LOAD("server_local.dll", VFfaTargetingServer, [](CModule&)
{
	g_ServerSmartAmmoOwnerGate = Module_CheckedRVA(g_ServerDll, 0x5C0186, "39 83 7C 04 00 00 75 18 E9 8A 03 00 00");
	g_ServerSmartAmmoPlayerGate = Module_CheckedRVA(g_ServerDll, 0x5C019A, "39 83 7C 04 00 00 0F 84 77 03 00 00");
	g_ServerSmartAmmoAccept = Module_CheckedRVA(g_ServerDll, 0x5C01A6, "4C 8D B3 D8 01 00 00 4D 85 F6 0F 84 67 03 00 00");
	g_ServerSmartAmmoReject = Module_CheckedRVA(g_ServerDll, 0x5C051D, "4C 8B B4 24 00 01 00 00 0F 28 BC 24 A0 00 00 00 B0 01");
	g_pServerEntityList = g_ServerDll.Offset(0xD425C8).RCast<uint8*>();
	LogFunAdr("SmartAmmo owner team gate", g_ServerSmartAmmoOwnerGate.RCast<void*>());
	LogFunAdr("SmartAmmo player team gate", g_ServerSmartAmmoPlayerGate.RCast<void*>());
	LogVarAdr("g_pServerEntityList", g_pServerEntityList);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VFfaTargetingServerPatches, VFfaTargetingServer, [](CModule&)
{
		g_pFfaServerSmartAmmoAccept = g_ServerSmartAmmoAccept.GetPtr();
		g_pFfaServerSmartAmmoReject = g_ServerSmartAmmoReject.GetPtr();

		// Both gates compare the candidate's team with the attacker's and
		// reject on equality ('cmp [rbx+47Ch], eax' then jnz accept / jmp
		// reject, and 'cmp' then jz reject); the bridge decides by owner.
		s_SmartAmmoOwnerGateJump.Install(g_ServerSmartAmmoOwnerGate, SMARTAMMO_OWNER_GATE_SIZE, &FFA_ServerSmartAmmoBridge, "server smart ammo owner team gate");
		s_SmartAmmoPlayerGateJump.Install(g_ServerSmartAmmoPlayerGate, SMARTAMMO_PLAYER_GATE_SIZE, &FFA_ServerSmartAmmoBridge, "server smart ammo player team gate");

});

ON_DLL_UNLOAD("server_local.dll", VFfaTargetingServerCleanup, [](CModule&)
{
		s_SmartAmmoOwnerGateJump.Remove();
		s_SmartAmmoPlayerGateJump.Remove();
});

