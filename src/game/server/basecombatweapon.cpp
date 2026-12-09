//=============================================================================//
// Purpose: Server weapon guards.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/ffa_targeting_server.h"
#include <atomic>

// CBaseCombatWeapon::m_hOwner.
constexpr ptrdiff_t SERVER_WEAPON_OWNER_HANDLE_OFFSET = 0xA70;

//-----------------------------------------------------------------------------
// Purpose: CBaseCombatWeapon::WeaponLOSCondition (shared by every weapon
//          class), which CAI_BaseNPC::WeaponLOSCondition (+0x2BDAB0) runs on
//          the NPC's active weapon. It reads the owner through m_hOwner
//          without a check, so an active weapon whose owner handle no longer
//          resolves stopped the server (and a listen host's game) with a
//          null read. Such a weapon has no line of sight.
//-----------------------------------------------------------------------------
DECLARE_HOOK(CBaseCombatWeapon_WeaponLOSCondition, "server_local.dll + 0x0B5D50 : 48 8B C4 48 89 58 10 48 89 70 18 55 57 41 54 41 56 41 57 48 8D A8 48 FF FF FF",
	[](auto& hook, void* thisptr, const float* pOwnerPos, const float* pTargetPos, unsigned char nArg, unsigned char bSetConditions) -> bool
{
	const uint32 nOwnerHandle = *reinterpret_cast<const uint32*>(static_cast<const uint8*>(thisptr) + SERVER_WEAPON_OWNER_HANDLE_OFFSET);
	if (Server_EntityFromHandle(nOwnerHandle))
		return hook.Original(thisptr, pOwnerPos, pTargetPos, nArg, bSetConditions);

	constexpr int OWNERLESS_WARNING_BUDGET = 8;
	static std::atomic<int> s_nBudget = OWNERLESS_WARNING_BUDGET;
	if (s_nBudget.fetch_sub(1) > 0)
		Warning(eDLL_T::SERVER, "R1Delta: weapon %p (owner handle %08X) is an NPC's active weapon without an owner; no line of sight\n",
			thisptr, nOwnerHandle);

	return false;
});
