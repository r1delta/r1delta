//=============================================================================//
// Purpose: Native driveable vehicle entry/exit, model loading and passenger helpers.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/vehicle_base.h"
#include "game/server/vehicle_wheels.h"
#include "engine/modelloader.h"

static void(*CPropVehicle__Spawn)(CPropVehicle* pVehicle);
static void(*CPropVehicleDriveable__Think)(CPropVehicleDriveable* pVehicle);
static void(*CBaseServerVehicle__HandleEntryExitFinish)(IServerVehicle* pVehicle, bool bExitAnimOn);
static void(*CBaseServerVehicle__ResetIdleSequence)(IServerVehicle* pVehicle);
static void(*CBaseServerVehicle__HandlePassengerExit)(IServerVehicle* pVehicle, CBaseCombatCharacter* pPassenger,
	const Vector* pExitPoint, const QAngle* pExitAngles);

bool CPropVehicleDriveable::IsFourWheelVehicle(const IServerVehicle* const pVehicle)
{
	// Native type discrimination only: never patch the shared return-false
	// implementation or mutate an object's dispatch table.
	return pVehicle && *reinterpret_cast<const uintp*>(pVehicle) == g_ServerDll.Offset(0x886660).GetPtr();
}

bool CPropVehicleDriveable::ExitPassenger(CBaseEntity* const pVehicle, CBaseCombatCharacter* const pPassenger,
	const Vector* const pExitPoint, const QAngle* const pExitAngles)
{
	IServerVehicle* const pServerVehicle = pVehicle ? pVehicle->GetServerVehicle() : nullptr;
	if (!IsFourWheelVehicle(pServerVehicle))
		return false;
	CBaseServerVehicle__HandlePassengerExit(pServerVehicle, pPassenger, pExitPoint, pExitAngles);
	return true;
}

void CPropVehicleDriveable::FinishEntryExitAnim()
{
	const byte* const pState = reinterpret_cast<const byte*>(this);
	const bool bEntering = pState[3348] != 0;
	const bool bExiting = pState[3349] != 0;
	if (!bEntering && !bExiting)
		return;

	StudioFrameAdvance();
	if (!pState[2084] && *reinterpret_cast<const int*>(pState + 2104) >= 0)
		return;

	IServerVehicle* const pServerVehicle = GetServerVehicle();
	CBaseServerVehicle__HandleEntryExitFinish(pServerVehicle, bExiting);
	CBaseServerVehicle__ResetIdleSequence(pServerVehicle);
	if (!bExiting)
		TurnOn(this);
}

void CPropVehicleDriveable::Think(CPropVehicleDriveable* const pVehicle)
{
	CPropVehicleDriveable__Think(pVehicle);
	VehicleWheels_LiftSunkWheels(pVehicle);
	pVehicle->FinishEntryExitAnim();
}

void CPropVehicle::Spawn(CPropVehicle* const pVehicle)
{
	const string_t modelName = pVehicle->GetModelName();
	if (STRING(modelName) && *STRING(modelName))
		g_pModelLoader->GetModelForName(STRING(modelName), 2);
	CPropVehicle__Spawn(pVehicle);
}

static void(*CPropVehicleDriveable__TurnOn)(CPropVehicleDriveable* pVehicle);

void CPropVehicleDriveable::TurnOn(CPropVehicleDriveable* pVehicle)
{
	CPropVehicleDriveable__TurnOn(pVehicle);
}

ON_DLL_LOAD("server_local.dll", VServerVehicleBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x269E50, "40 53 48 83 EC 20 C6 81 0C 0D 00 00 00 48 8B D9").GetPtr(CPropVehicleDriveable__TurnOn);
	Module_CheckedRVA(g_ServerDll, 0x270C50, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55").GetPtr(CBaseServerVehicle__HandleEntryExitFinish);
	Module_CheckedRVA(g_ServerDll, 0x270B70, "40 57 48 83 EC 30 48 8B 49 48 48 8B 01").GetPtr(CBaseServerVehicle__ResetIdleSequence);
	Module_CheckedRVA(g_ServerDll, 0x26F980, "48 89 5C 24 10 48 89 6C 24 18 48 89 7C 24 20 41 56").GetPtr(CBaseServerVehicle__HandlePassengerExit);
	LogFunAdr("CPropVehicleDriveable::TurnOn", CPropVehicleDriveable__TurnOn);
});

DECLARE_HOOK(VehicleDriveableThink,
	"server_local.dll + 0x269950 : 48 89 5C 24 18 56 41 56 41 57 48 83 EC 70 48 89 AC 24 90 00 00 00",
	&CPropVehicleDriveable__Think, static_cast<decltype(CPropVehicleDriveable__Think)>(&CPropVehicleDriveable::Think));

DECLARE_HOOK(VehicleSpawn,
	"server_local.dll + 0x266D30 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B 01",
	&CPropVehicle__Spawn, static_cast<decltype(CPropVehicle__Spawn)>(&CPropVehicle::Spawn));
