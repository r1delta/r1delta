//=============================================================================//
// Purpose: Native client animation model-cache access.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/c_baseanimating.h"
#include "security/guard.h"

static CStudioHdr*(*C_BaseAnimating__GetModelPtr)(C_BaseAnimating*);
// Native leaf-system translucency update used after skin/body changes.
static void(*C_BaseAnimating__UpdateTranslucency)(C_BaseAnimating*);

CStudioHdr* C_BaseAnimating::GetModelPtr()
{
	return C_BaseAnimating__GetModelPtr(this);
}

void C_BaseAnimating::SetSkin(const int skin)
{
	int& current = *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x1DF8);
	if (current != skin)
	{
		current = skin;
		C_BaseAnimating__UpdateTranslucency(this);
	}
}

ON_DLL_LOAD_CLIENT("client.dll", VClientBaseAnimatingModelBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x9D1D0, "40 53 48 83 EC 20 48 83 B9 A8 22 00 00 00 48 8B D9").GetPtr(C_BaseAnimating__GetModelPtr);
	LogFunAdr("C_BaseAnimating::GetModelPtr", C_BaseAnimating__GetModelPtr);
	Module_CheckedRVA(module, 0x378B20, "40 53 48 83 EC 20 80 B9 A5 04 00 00 00 48 8B D9 74 60").GetPtr(C_BaseAnimating__UpdateTranslucency);
});

// Reject negative bodygroup indices (stock only tests signed nGroup < numbodyparts).
DECLARE_HOOK(C_BaseAnimating_GetBodyGroupModelCount,
	"client.dll + 0xEB5D0 : 40 53 48 83 EC 20 48 63 DA E8 F2 1B FB FF 48 85 C0 75 08 33 C0 48 83 C4",
	[](auto& hook, void* pThis, int nGroup) -> int
{
	if (nGroup < 0 && !Sec_GuardDisabled("bodygroup_bounds"))
	{
		Sec_Refused("bodygroup_bounds", "client GetBodyGroupModelCount(%d) negative index", nGroup);
		return 0;
	}
	return hook.Original(pThis, nGroup);
}, [] { return !IsDedicated(); });
