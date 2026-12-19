//=============================================================================//
//
// Purpose: Prediction parity fixes.
//   - server CBaseAnimating::DoMuzzleFlash (+0x8ED40) skips its parity update
//     when the private client-side-animation byte (+0x86D) is set (from
//     net_client_side_weapon_animations). The client still predicts
//     m_nMuzzleFlashParity on CWeaponX/CBaseViewModel, so keep the server's
//     authoritative parity in step even with client-side weapon animations.
//   - client stance blend time (+0x4F5860) returns predicted curtimeCopy with
//     its fractional tick remainder while the server quantizes curtime to the
//     60 Hz grid (server_local.dll+0x4DD910). During duck transitions the
//     interpolated punch-spring parameters differed and produced
//     m_vecPunchWeapon_AngleVel prediction errors. Quantize the client time
//     the same way.
//
//=============================================================================//
#include "core/stdafx.h"

namespace
{
constexpr ptrdiff_t BASEANIMATING_CLIENT_SIDE_ANIMATION_FLAG_OFFSET = 0x86D;
constexpr ptrdiff_t CLIENT_GLOBALS_RVA = 0xB55170;
constexpr ptrdiff_t GLOBALS_CURTIME_COPY_OFFSET = 0x18;
constexpr float STANCE_BLEND_TICK_SECONDS = 0.0166667f; // matches server 0x4DD910

static const uint8* const* g_ppClientGlobals;
}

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

ON_DLL_LOAD_CLIENT("client.dll", VClientPredictionTimeBindings, [](CModule& module)
{
	g_ppClientGlobals = module.Offset(CLIENT_GLOBALS_RVA).RCast<const uint8* const*>();
	LogVarAdr("g_ppClientGlobals", g_ppClientGlobals);
});

//-----------------------------------------------------------------------------
// client.dll+0x4F5860: time used by the stance blend in C_HL2Player
//-----------------------------------------------------------------------------
DECLARE_HOOK(Client_StanceBlendTime, "client.dll + 0x4F5860 : 48 83 EC 38 80 3D ?? ?? ?? ?? 00 75 26 48 8B 05",
	[](auto& hook) -> float
{
	const float flTime = hook.Original();

	// The non-predictable branch already returns curtime quantized to the tick
	// grid; only the predictable branch returns raw curtimeCopy (which carries
	// the command's fractional tick remainder).
	const uint8* const pGlobals = g_ppClientGlobals ? *g_ppClientGlobals : nullptr;
	if (pGlobals && flTime == *reinterpret_cast<const float*>(pGlobals + GLOBALS_CURTIME_COPY_OFFSET))
		return flTime - fmodf(flTime, STANCE_BLEND_TICK_SECONDS);
	return flTime;
}, [] { return true; });
