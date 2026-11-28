//=============================================================================//
// Purpose: Safe vehicle view arrival/blending, viewmodels, weapons and angles.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/c_baseplayer.h"
#include "game/client/vehicle_view_clamp.h"
#include "game/shared/entitylist_base.h"

static const CEntInfo* s_pClientVehicleEntityList;
static void(*CBasePlayer__CalcVehicleView)(C_BasePlayer*, void*, Vector*, QAngle*, float*);
static bool(*CBasePlayer__UsingStandardWeaponsInVehicle)(C_BasePlayer*);

// All view hooks below receive the IClientVehicle secondary interface, not
// the complete C_PropVehicleDriveable (+0x2310). Its driver EHANDLE is +8.
static C_BasePlayer* VehicleView_GetDriver(const IClientVehicle* const pVehicle)
{
	if (!pVehicle)
		return nullptr;
	const uint32 nHandle = *reinterpret_cast<const uint32*>(reinterpret_cast<const byte*>(pVehicle) + 8);
	const uint32 nIndex = nHandle & 0xFFFF;
	if (nHandle == 0xFFFFFFFF || nIndex >= 0x4000 || !s_pClientVehicleEntityList)
		return nullptr;
	const CEntInfo& entry = s_pClientVehicleEntityList[nIndex];
	if (entry.m_SerialNumber != nHandle >> 16)
		return nullptr;
	return reinterpret_cast<C_BasePlayer*>(entry.m_pEntity);
}

static bool VehicleView_BlendRunning(const IClientVehicle* const pVehicle)
{
	return reinterpret_cast<const byte*>(pVehicle)[0xC8 + 0x42] != 0;
}

DECLARE_HOOK(VehicleViewPosition,
	"client.dll + 0x529C30 : 40 53 48 83 EC 50 8B 41 08 4D 8B D9 49 8B D8 4C 8B D1",
	[](auto& hook, IClientVehicle* pVehicle, int nRole, Vector* pOrigin, QAngle* pAngles, float* pFOV) -> void
{
	// Player and driver handles can arrive in different network updates.
	C_BasePlayer* const pDriver = VehicleView_GetDriver(pVehicle);
	if (!pDriver)
		return;
	if (!VehicleView_BlendRunning(pVehicle))
	{
		byte* const pDriverState = reinterpret_cast<byte*>(pDriver);
		if (!pDriverState[0x3688])
			VehicleView_SanitizeAngles(reinterpret_cast<float*>(pDriverState + 0x2B24));
	}
	hook.Original(pVehicle, nRole, pOrigin, pAngles, pFOV);
});

DECLARE_HOOK(VehicleUpdateViewAngles,
	"client.dll + 0x52A3B0 : 48 83 EC 38 48 8B 05 35 AA 67 00 83 78 64 00 74 40",
	[](auto& hook, IClientVehicle* pVehicle, C_BasePlayer* pPlayer, CUserCmd* pCommand) -> void
{
	hook.Original(pVehicle, pPlayer, pCommand);
	if (pCommand)
		VehicleView_SanitizeAngles(reinterpret_cast<float*>(reinterpret_cast<byte*>(pCommand) + 0x0C));
});

// Preserve the caller's view until the driver arrives, then correct the first
// blend frame against that previous view (not the already parent-relative
// local angles). Vehicle views also need their viewmodels placed explicitly.
void C_BasePlayer::CalcVehicleView(C_BasePlayer* const pPlayer, void* pUnset,
	Vector* pOrigin, QAngle* pAngles, float* pFOV)
{
	IClientVehicle* const pVehicle = pPlayer->GetVehicle();
	if (!VehicleView_GetDriver(pVehicle))
	{
		*pFOV = static_cast<float>(pPlayer->GetDefaultFOV());
		pPlayer->CalcViewModelView(*pOrigin, *pAngles);
		return;
	}

	const bool bBlendWasRunning = VehicleView_BlendRunning(pVehicle);
	const QAngle previousAngles = *pAngles;
	CBasePlayer__CalcVehicleView(pPlayer, pUnset, pOrigin, pAngles, pFOV);
	if (!bBlendWasRunning && VehicleView_BlendRunning(pVehicle))
	{
		float* const pAngleDiff = reinterpret_cast<float*>(reinterpret_cast<byte*>(pVehicle) + 0xC8 + 0x58);
		for (int i = 0; i < 3; ++i)
		{
			const float flError = remainderf(previousAngles[i] - (*pAngles)[i], 360.0f);
			pAngleDiff[i] += flError;
			(*pAngles)[i] += flError;
		}
	}
	pPlayer->CalcViewModelView(*pOrigin, *pAngles);
}

bool C_BasePlayer::UsingStandardWeaponsInVehicle()
{
	const IClientVehicle* const pVehicle = GetVehicle();
	// This concrete interface's stock answer is a shared three-byte leaf.
	// Change the actual player query boundary, never that shared implementation.
	if (pVehicle && *reinterpret_cast<const uintp*>(pVehicle) == g_ClientDll.Offset(0x99DD60).GetPtr())
		return true;
	return CBasePlayer__UsingStandardWeaponsInVehicle(this);
}

ON_DLL_LOAD_CLIENT("client.dll", VehicleClientBindings, [](CModule&)
{
	s_pClientVehicleEntityList = g_ClientDll.Offset(0xC92758).RCast<const CEntInfo*>();
});

DECLARE_HOOK(VehicleCalcPlayerView,
	"client.dll + 0x0BC800 : 48 89 5C 24 08 48 89 74 24 18 48 89 54 24 10 57 48 83 EC 40 49 8B D9",
	&CBasePlayer__CalcVehicleView, &C_BasePlayer::CalcVehicleView);
DECLARE_HOOK(VehicleClientStandardWeapons,
	"client.dll + 0x0B6CA0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B 01 48 8B F9",
	&CBasePlayer__UsingStandardWeaponsInVehicle, &C_BasePlayer::UsingStandardWeaponsInVehicle);
