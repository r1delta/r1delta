//=============================================================================//
//
// Purpose: Client side of the FFA (free for all) targeting rules
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/ffa_targeting_client.h"
#include "game/client/c_baseentity.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/midfunction_jump.h"


// Replaced instructions at each site.
constexpr size_t SMARTAMMO_GATE_SIZE = 8;               // cmp eax, esi; jz reject
constexpr size_t MINIMAP_CLASSIFICATION_SITE_SIZE = 8;  // movss xmm2, [rdi+1A3Ch]
constexpr size_t MINIMAP_VISIBILITY_GATE_SIZE = 8;      // cmp ecx, edx; jz show

// Bridge continuations, read by ffa_targeting_bridges.asm.
extern "C" uintp g_pFfaClientSmartAmmoAccept = 0;
extern "C" uintp g_pFfaClientSmartAmmoReject = 0;
extern "C" uintp g_pFfaClientMinimapClassificationContinue = 0;
extern "C" uintp g_pFfaClientMinimapDefaultVisibilityShow = 0;
extern "C" uintp g_pFfaClientMinimapDefaultVisibilityEnemy = 0;

extern "C" void FFA_ClientSmartAmmoBridge();
extern "C" void FFA_ClientMinimapClassificationBridge();
extern "C" void FFA_ClientMinimapDefaultVisibilityBridge();

static CMidFunctionJump s_SmartAmmoGateJump;
static CMidFunctionJump s_MinimapClassificationJump;
static CMidFunctionJump s_MinimapDefaultVisibilityJump;

static bool Client_IsPlayer(void* pEntity)
{
	// The existing FFA native-object validation also rejects absent vptrs and
	// missing IsPlayer entries. Inspect metadata only; dispatch stays virtual.
	void** const pTable = *reinterpret_cast<void***>(pEntity);
	if (!pTable || !pTable[169])
		return false;
	return static_cast<C_BaseEntity*>(pEntity)->IsPlayer();
}

static void* Client_GetBossPlayer(void* pEntity)
{
	return static_cast<C_BaseEntity*>(pEntity)->GetBossPlayer();
}

static void* Client_GetOwner(void* pEntity)
{
	return static_cast<C_BaseEntity*>(pEntity)->GetOwnerEntity();
}

static bool Client_IsAlive(void* pEntity)
{
	return static_cast<C_BaseEntity*>(pEntity)->IsAliveForTargeting();
}

static const FfaEntityApi_t s_ClientEntityApi =
{
	&Client_IsPlayer,
	&Client_GetBossPlayer,
	&Client_GetOwner,
	&Client_IsAlive,
};

void* FfaClient_ResolveOwningPlayer(void* pEntity)
{
	return FFA_ResolveOwningPlayer(s_ClientEntityApi, pEntity);
}

//-----------------------------------------------------------------------------
// Purpose: relation of a smart ammo candidate and the attacker (both owners
//          must be alive); called by FFA_ClientSmartAmmoBridge
//-----------------------------------------------------------------------------
extern "C" unsigned char FFA_ClientLiveRelationThunk(void* pFirst, void* pSecond)
{
	return static_cast<unsigned char>(FFA_ResolveRelation(s_ClientEntityApi, FFA_IsClientFfaBased(), pFirst, pSecond, true));
}

//-----------------------------------------------------------------------------
// Purpose: relation of a minimap entity and the local player; called by the
//          minimap bridges
//-----------------------------------------------------------------------------
extern "C" unsigned char FFA_ClientRelationThunk(void* pFirst, void* pSecond)
{
	return static_cast<unsigned char>(FFA_ResolveRelation(s_ClientEntityApi, FFA_IsClientFfaBased(), pFirst, pSecond, false));
}


ON_DLL_LOAD_CLIENT("client.dll", VFfaTargetingClientBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x0A77E0, "8B 81 3C 02 00 00 83 F8 FF 74 24 0F B7 C8 81 F9 00 40 00 00");

	g_ClientSmartAmmoGate = Module_CheckedRVA(g_ClientDll, 0x4D0C56, "3B C6 0F 84 62 05 00 00");
	g_ClientSmartAmmoAccept = Module_CheckedRVA(g_ClientDll, 0x4D0C5E, "4C 89 BC 24 00 01 00 00");
	g_ClientSmartAmmoReject = Module_CheckedRVA(g_ClientDll, 0x4D11C0, "0F 28 BC 24 A0 00 00 00");

	g_ClientMinimapClassificationSite = Module_CheckedRVA(g_ClientDll, 0x38F4B4, "F3 0F 10 97 3C 1A 00 00");
	g_ClientMinimapClassificationContinue = Module_CheckedRVA(g_ClientDll, 0x38F4BC, "89 44 24 28 0F 28 F2");
	g_ClientMinimapDefaultVisibilityGate = Module_CheckedRVA(g_ClientDll, 0x38F8DC, "3B CA 0F 84 4D 01 00 00");
	g_ClientMinimapDefaultVisibilityShow = Module_CheckedRVA(g_ClientDll, 0x38FA31, "44 0F B6 B5 D8 00 00 00");
	g_ClientMinimapDefaultVisibilityEnemy = Module_CheckedRVA(g_ClientDll, 0x38F8E4, "83 7C 24 34 00 74 0F");
	LogFunAdr("SmartAmmo team gate", g_ClientSmartAmmoGate.RCast<void*>());
	LogFunAdr("Minimap classification site", g_ClientMinimapClassificationSite.RCast<void*>());
	LogFunAdr("Minimap default visibility gate", g_ClientMinimapDefaultVisibilityGate.RCast<void*>());
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VFfaTargetingClientPatches, VFfaTargetingClientBindings, [](CModule&)
{
	g_pFfaClientSmartAmmoAccept = g_ClientSmartAmmoAccept.GetPtr();
	g_pFfaClientSmartAmmoReject = g_ClientSmartAmmoReject.GetPtr();
	g_pFfaClientMinimapClassificationContinue = g_ClientMinimapClassificationContinue.GetPtr();
	g_pFfaClientMinimapDefaultVisibilityShow = g_ClientMinimapDefaultVisibilityShow.GetPtr();
	g_pFfaClientMinimapDefaultVisibilityEnemy = g_ClientMinimapDefaultVisibilityEnemy.GetPtr();

	// Smart ammo rejects a candidate on the attacker's team; the bridge
	// decides by owning player instead.
	s_SmartAmmoGateJump.Install(g_ClientSmartAmmoGate, SMARTAMMO_GATE_SIZE,
		&FFA_ClientSmartAmmoBridge, "client smart ammo team gate");
	// The minimap colors an object friendly or enemy by team; the bridge
	// re-colors it by owning player and then runs the replaced load.
	s_MinimapClassificationJump.Install(g_ClientMinimapClassificationSite, MINIMAP_CLASSIFICATION_SITE_SIZE,
		&FFA_ClientMinimapClassificationBridge, "client minimap classification");
	// Objects of the local player's team are shown by default.
	s_MinimapDefaultVisibilityJump.Install(g_ClientMinimapDefaultVisibilityGate, MINIMAP_VISIBILITY_GATE_SIZE,
		&FFA_ClientMinimapDefaultVisibilityBridge, "client minimap default visibility team gate");

});

ON_DLL_UNLOAD("client.dll", VFfaTargetingClientCleanup, [](CModule&)
{
	s_SmartAmmoGateJump.Remove();
	s_MinimapClassificationJump.Remove();
	s_MinimapDefaultVisibilityJump.Remove();
});
