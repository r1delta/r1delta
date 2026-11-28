//=============================================================================//
// Purpose: Server animation model guards.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/baseanimating.h"
#include "security/guard.h"
#include <atomic>

static void*(*CBaseAnimating__GetModelPtr)(void* thisptr);
static void**(*CBaseAnimating__SetupBones)(void* thisptr, void* pBoneToWorldOut, unsigned int nMaxBones, unsigned int nBoneMask);
static void*(*CBaseAnimating__GetBoneCache)(void* thisptr, bool bForceRebuild, unsigned int nBoneMask);


CStudioHdr* CBaseAnimating::GetModelPtr()
{
	return static_cast<CStudioHdr*>(CBaseAnimating__GetModelPtr(this));
}
//-----------------------------------------------------------------------------
// Purpose: false (and a bounded warning) for an entity without a model
//-----------------------------------------------------------------------------
static bool Guard_HasStudioHdr(void* const pEntity, const char* const pszContext)
{
	if (!pEntity)
		return false;

	if (static_cast<CBaseAnimating*>(pEntity)->GetModelPtr())
		return true;

	static std::atomic<int> s_nBudget = 64;

	if (s_nBudget.fetch_sub(1) > 0)
		Warning(eDLL_T::SERVER, "R1Delta: server model bone guard skipped %s ent=%p with no studio hdr\n", pszContext, pEntity);

	return false;
}

void** CBaseAnimating::SetupBones(void* thisptr, void* pBoneToWorldOut, unsigned int nBoneMask, unsigned int nBoneMergeMask)
{
	if (!Guard_HasStudioHdr(thisptr, "SetupBones"))
		return nullptr;

	return CBaseAnimating__SetupBones(thisptr, pBoneToWorldOut, nBoneMask, nBoneMergeMask);
}

void* CBaseAnimating::GetBoneCache(void* thisptr, bool bForceRebuild, unsigned int nBoneMask)
{
	if (!Guard_HasStudioHdr(thisptr, "BoneCache"))
		return nullptr;

	return CBaseAnimating__GetBoneCache(thisptr, bForceRebuild, nBoneMask);
}

ON_DLL_LOAD("server_local.dll", VServerGuards, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x081F40, "40 53 48 83 EC 20 48 83 B9 18 0A 00 00 00 48 8B D9").GetPtr(CBaseAnimating__GetModelPtr);
	LogFunAdr("CBaseAnimating::GetModelPtr", CBaseAnimating__GetModelPtr);
});

DECLARE_HOOK(VServerSetupBones, "server_local.dll + 0x08A120 : 48 89 5C 24 10 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55", &CBaseAnimating__SetupBones, static_cast<decltype(CBaseAnimating__SetupBones)>(&CBaseAnimating::SetupBones));
DECLARE_HOOK(VServerGetBoneCache, "server_local.dll + 0x08D000 : 48 89 5C 24 08 48 89 6C 24 18 56 57 41 54 41 56 41 57", &CBaseAnimating__GetBoneCache, static_cast<decltype(CBaseAnimating__GetBoneCache)>(&CBaseAnimating::GetBoneCache));

// Reject negative bodygroup indices (stock only tests signed nGroup < numbodyparts).
DECLARE_HOOK(CBaseAnimating_GetBodyGroupModelCount,
	"server_local.dll + 0x08C160 : 40 53 48 83 EC 20 48 63 DA E8 D2 5D FF FF 48 85 C0 75 08 33 C0 48 83 C4",
	[](auto& hook, void* pThis, int nGroup) -> int
{
	if (nGroup < 0 && !Sec_GuardDisabled("bodygroup_bounds"))
	{
		Sec_Refused("bodygroup_bounds", "server GetBodyGroupModelCount(%d) negative index", nGroup);
		return 0;
	}
	return hook.Original(pThis, nGroup);
});

DECLARE_HOOK(CBaseAnimating_GetBodyGroupState,
	"server_local.dll + 0x08C0F0 : 48 89 5C 24 08 57 48 83 EC 20 8B B9 5C 06 00 00 48 63 DA E8 38 5E FF FF",
	[](auto& hook, void* pThis, int nGroup) -> int
{
	if (nGroup < 0 && !Sec_GuardDisabled("bodygroup_bounds"))
	{
		Sec_Refused("bodygroup_bounds", "server GetBodyGroupState(%d) negative index", nGroup);
		return 0;
	}
	return hook.Original(pThis, nGroup);
});

// Reject negative managed entity array IDs (stock only tests signed idx < count,
// causing arbitrary OOB pointer dereference / write on negative idx).
DECLARE_HOOK(Server_AddToScriptManagedEntArray,
	"server_local.dll + 0x27D020 : 40 57 48 83 EC 20 48 63 F9 3B 3D F9 15 AC 00 7C 13 8B D7 48 8D 0D 1E CB",
	[](auto& hook, int nArrayId, void* pEntity) -> int64
{
	if (nArrayId < 0 && !Sec_GuardDisabled("script_managed_array"))
	{
		Sec_Refused("script_managed_array", "AddToScriptManagedEntArray(%d) negative index", nArrayId);
		return hook.Original(INT_MAX, pEntity);
	}
	return hook.Original(nArrayId, pEntity);
});

DECLARE_HOOK(Server_RemoveFromScriptManagedEntArray,
	"server_local.dll + 0x27D0F0 : 40 53 48 83 EC 20 48 63 D9 3B 1D 29 15 AC 00 7C 13 8B D3 48 8D 0D AE CA",
	[](auto& hook, int nArrayId, void* pEntity) -> int64
{
	if (nArrayId < 0 && !Sec_GuardDisabled("script_managed_array"))
	{
		Sec_Refused("script_managed_array", "RemoveFromScriptManagedEntArray(%d) negative index", nArrayId);
		return hook.Original(INT_MAX, pEntity);
	}
	return hook.Original(nArrayId, pEntity);
});
