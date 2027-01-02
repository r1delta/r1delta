//=============================================================================//
//
// Purpose: Prediction parity fixes.
//   - #21: On client (client.dll+0x50D0D0), C_WeaponX::FireWeapon unconditionally
//     calls player->DoMuzzleFlash() whenever m_weaponActivity != 3, incrementing
//     predicted m_nMuzzleFlashParity on CBaseViewModel and CWeaponX.
//     On server (server_local.dll+0x5EFDF0), CWeaponX::FireWeapon skipped
//     player->DoMuzzleFlash() whenever IsNetOptimized() was true (default with
//     net_optimize_weapons=2) or m_bClientSideAnimation (+0x86C) was set, and
//     CBaseAnimating::DoMuzzleFlash (+0x8ED40) also skipped the parity increment
//     when +0x86D was set. Patch the two skip branches in CWeaponX::FireWeapon
//     and clear +0x86D around CBaseAnimating::DoMuzzleFlash so server and client
//     predicted m_nMuzzleFlashParity always agree.
//   - #22: DT_Local networked m_vecPunchBase_Angle, m_vecPunchBase_AngleVel,
//     m_vecPunchWeapon_Angle, and m_vecPunchWeapon_AngleVel with SPROP_COORD
//     (1/32 quantization). The exact damped harmonic recoil spring (k=85..185)
//     amplifies a +-0.03125 angle truncation into +-0.18..0.25 velocity drift,
//     exceeding the 0.15f client prediction tolerance on every shot. Switch
//     those four local-player-only SendProps to SPROP_NOSCALE (full 32-bit
//     float) both in the SendPropVector init sites and on the live SendProp
//     structs if CRT static initialization already ran.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

#include <cstring>

namespace
{
constexpr ptrdiff_t BASEANIMATING_CLIENT_SIDE_ANIMATION_FLAG_OFFSET = 0x86D;

// SendProp layout in server_local.dll (verified from SendPropVector 0xF3590):
//   +0x14: int m_nBits
//   +0x48: const char* m_pVarName
//   +0x58: int m_Flags (SPROP_COORD = 0x2, SPROP_NOSCALE = 0x4)
constexpr ptrdiff_t SENDPROP_BITS_OFFSET = 0x14;
constexpr ptrdiff_t SENDPROP_VARNAME_OFFSET = 0x48;
constexpr ptrdiff_t SENDPROP_FLAGS_OFFSET = 0x58;
constexpr int SPROP_COORD = 0x2;
constexpr int SPROP_NOSCALE = 0x4;

struct PunchSendPropSite_t
{
	uintptr_t nCodeRva;
	uintptr_t nPropRva;
	const char* pszName;
};

constexpr PunchSendPropSite_t s_PunchSendPropSites[] =
{
	{ 0x51E372, 0xE9E918, "m_vecPunchBase_Angle" },
	{ 0x51E3B2, 0xE9E9A0, "m_vecPunchBase_AngleVel" },
	{ 0x51E3F2, 0xE9EA28, "m_vecPunchWeapon_Angle" },
	{ 0x51E432, 0xE9EAB0, "m_vecPunchWeapon_AngleVel" },
};
}

//-----------------------------------------------------------------------------
// server_local.dll+0x5F0269: CWeaponX::FireWeapon DoMuzzleFlash gate
//   call sub_1800B7990        ; e8 22 77 ac ff
//   test al, al               ; 84 c0
//   jnz  short loc_1805F0287  ; 75 15  <-- patch to NOPs
//   cmp  [rdi+86Ch], r14b     ; 44 38 b7 6c 08 00 00
//   jnz  short loc_1805F0287  ; 75 0c  <-- patch to NOPs
//   mov  rax, [rsi]           ; 48 8b 06
//   mov  rcx, rsi             ; 48 8b ce
//   call qword ptr [rax+A68h] ; ff 90 68 0a 00 00  (player->DoMuzzleFlash())
//-----------------------------------------------------------------------------
ON_DLL_LOAD("server_local.dll", VServerMuzzleFlashParityPatch, [](CModule& module)
{
	CMemory pGate = Module_CheckedRVA(module, 0x5F0269,
		"E8 22 77 AC FF 84 C0 75 15 44 38 B7 6C 08 00 00 75 0C 48 8B 06 48 8B CE FF 90 68 0A 00 00");
	pGate.Offset(0x7).Patch({ 0x90, 0x90 });  // bypass IsNetOptimized() skip
	pGate.Offset(0x10).Patch({ 0x90, 0x90 }); // bypass m_bClientSideAnimation skip
});

//-----------------------------------------------------------------------------
// server_local.dll DT_Local punch vector precision patch (#22)
//   Each site sets SendPropVector(flags=0x20082, nBits=-1):
//     C7 44 24 28 82 00 02 00  mov dword ptr [rsp+28h], 20082h  -> 20084h
//     C7 44 24 20 FF FF FF FF  mov dword ptr [rsp+20h], -1      -> 32
//   Also update the constructed SendProp structs directly if CRT static init
//   already executed sub_18051DFE0 before ON_DLL_LOAD.
//-----------------------------------------------------------------------------
ON_DLL_LOAD("server_local.dll", VServerPunchPrecisionPatch, [](CModule& module)
{
	for (const PunchSendPropSite_t& site : s_PunchSendPropSites)
	{
		CMemory pCode = Module_CheckedRVA(module, site.nCodeRva,
			"C7 44 24 28 82 00 02 00 C7 44 24 20 FF FF FF FF");
		pCode.Offset(0x4).Patch({ 0x84, 0x00, 0x02, 0x00 }); // SPROP_NOSCALE
		pCode.Offset(0xC).Patch({ 0x20, 0x00, 0x00, 0x00 }); // nBits = 32

		uint8* const pProp = module.Offset(site.nPropRva).RCast<uint8*>();
		const char* const pszVarName = *reinterpret_cast<const char* const*>(pProp + SENDPROP_VARNAME_OFFSET);
		if (pszVarName && strcmp(pszVarName, site.pszName) == 0)
		{
			int* const pFlags = reinterpret_cast<int*>(pProp + SENDPROP_FLAGS_OFFSET);
			int* const pBits = reinterpret_cast<int*>(pProp + SENDPROP_BITS_OFFSET);
			*pFlags = (*pFlags & ~SPROP_COORD) | SPROP_NOSCALE;
			*pBits = 0; // matches SendPropVector(0xF3590): (flags & 0x1026) != 0 -> m_nBits = 0
		}
	}
});

//-----------------------------------------------------------------------------
// server_local.dll+0x8ED40: CBaseAnimating::DoMuzzleFlash
//-----------------------------------------------------------------------------
DECLARE_HOOK(Server_DoMuzzleFlash, "server_local.dll + 0x8ED40 : 40 53 48 83 EC 20 80 B9 6D 08 00 00 00 48 8B D9 75 68",
	[](auto& hook, void* pEntity) -> void
{
	uint8* const pSuppressFlag = static_cast<uint8*>(pEntity) + BASEANIMATING_CLIENT_SIDE_ANIMATION_FLAG_OFFSET;
	const uint8 nSaved = *pSuppressFlag;
	if (nSaved != 0)
		*pSuppressFlag = 0;

	hook.Original(pEntity);

	if (nSaved != 0)
		*pSuppressFlag = nSaved;
}, [] { return true; });
