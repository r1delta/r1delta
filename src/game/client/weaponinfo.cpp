//=============================================================================//
//
// Purpose: Guards the unchecked weapon-info dictionary lookup in
//          C_BaseCombatWeapon / C_WeaponX (client.dll+0xA8920).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/weaponinfo.h"

#include <atomic>

constexpr int WEAPON_INFO_WARNING_BUDGET = 16;

static const void* g_pWeaponInfoDict;

//-----------------------------------------------------------------------------
// Purpose: skips activity setup when m_hWeaponFileInfo is not in the weapon
//          dictionary (matches default FileWeaponInfo_t where byte +0xAD is 0)
//-----------------------------------------------------------------------------
DECLARE_HOOK(WeaponSetIdealActivity,
	"client.dll + 0xA8920 : 48 89 5C 24 10 57 48 83 EC 50 0F B7 81 88 23 00 00 8B FA",
	[](auto& hook, void* const thisptr, const int nActivity, const float flDuration) -> void
{
	if (!thisptr)
		return;

	const uint16 nIndex = WeaponInfo::ReadField<uint16>(thisptr, WeaponInfo::kWeaponHandleOffset);

	if (WeaponInfo::ResolveRecord(g_pWeaponInfoDict, nIndex))
	{
		hook.Original(thisptr, nActivity, flDuration);
		return;
	}

	static std::atomic<int> s_nBudget = WEAPON_INFO_WARNING_BUDGET;
	static std::atomic<unsigned> s_nHits = 0;

	const unsigned nHit = s_nHits.fetch_add(1, std::memory_order_relaxed) + 1;

	if (s_nBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
	{
		DevWarning(eDLL_T::CLIENT,
			"R1Delta: weapon info index 0x%04X is not in the client weapon table (%u entries); "
			"skipping activity %d (hit #%u)\n",
			static_cast<unsigned>(nIndex),
			static_cast<unsigned>(WeaponInfo::NumElements(g_pWeaponInfoDict)),
			nActivity, nHit);
	}
});

ON_DLL_LOAD_CLIENT("client.dll", WeaponInfoDictionaryBinding, [](CModule& module)
{
	g_pWeaponInfoDict = module.Offset(0xB8E9D8).RCast<const void*>();
});
