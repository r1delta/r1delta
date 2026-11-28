//=============================================================================//
// Purpose: Derive collapsed vehicle suspension travel from wheel geometry.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/fourwheelvehiclephysics.h"
#include "game/server/vehicle_tuning.h"
#include <atomic>
#include <cmath>

static int64(*CFourWheelVehiclePhysics__CalcWheelData)(CFourWheelVehiclePhysics* thisptr, float* pVehicleParams);
constexpr int SUSPENSION_WARNING_BUDGET = 16;
// CFourWheelVehiclePhysics wheel geometry (floats) and the vehicle params
// (float array) the suspension travel goes into.
constexpr ptrdiff_t WHEEL_FRONT_LEFT_Z_OFFSET = 228;
constexpr ptrdiff_t WHEEL_FRONT_RIGHT_Z_OFFSET = 232;
constexpr ptrdiff_t WHEEL_REAR_LEFT_Z_OFFSET = 236;
constexpr ptrdiff_t WHEEL_REAR_RIGHT_Z_OFFSET = 240;
constexpr ptrdiff_t FRONT_TRAVEL_LEFT_OFFSET = 244;
constexpr ptrdiff_t FRONT_TRAVEL_RIGHT_OFFSET = 248;
constexpr ptrdiff_t REAR_TRAVEL_LEFT_OFFSET = 252;
constexpr ptrdiff_t REAR_TRAVEL_RIGHT_OFFSET = 256;
constexpr size_t PARAMS_FRONT_RAYTRACE_Z = 20;
constexpr size_t PARAMS_FRONT_SUSPENSION_TRAVEL = 33;
constexpr size_t PARAMS_REAR_RAYTRACE_Z = 49;
constexpr size_t PARAMS_REAR_SUSPENSION_TRAVEL = 62;

constexpr float COLLAPSED_TRAVEL_MAX = 1.01f;
constexpr float TRAVEL_MIN = 4.0f;
constexpr float TRAVEL_MAX = 96.0f;
constexpr float TRAVEL_DEFAULT = 38.0f;


static float Guard_ReadFloat(const void* const pBase, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<const float*>(static_cast<const uint8*>(pBase) + nOffset);
}

static void Guard_WriteFloat(void* const pBase, const ptrdiff_t nOffset, const float flValue)
{
	*reinterpret_cast<float*>(static_cast<uint8*>(pBase) + nOffset) = flValue;
}

static float Guard_DeriveSuspensionTravel(const float flRaytraceZ, const float flWheelZ)
{
	const float flTravel = fabsf(flRaytraceZ - flWheelZ);
	return std::isfinite(flTravel) && flTravel >= TRAVEL_MIN && flTravel <= TRAVEL_MAX ? flTravel : TRAVEL_DEFAULT;
}

//-----------------------------------------------------------------------------
// Purpose: R1 vehicle scripts leave the suspension travel at zero; derive it
//          from the wheel geometry so the wheels touch the ground
//-----------------------------------------------------------------------------
int64 CFourWheelVehiclePhysics::CalcWheelData(CFourWheelVehiclePhysics* thisptr, float* pVehicleParams)
{
	const int64 nResult = CFourWheelVehiclePhysics__CalcWheelData(thisptr, pVehicleParams);

	if (!thisptr || !pVehicleParams)
		return nResult;

	bool bPatched = false;
	float flFrontTravel = 0.0f;
	float flRearTravel = 0.0f;

	if (Guard_ReadFloat(thisptr, FRONT_TRAVEL_LEFT_OFFSET) <= COLLAPSED_TRAVEL_MAX ||
		Guard_ReadFloat(thisptr, FRONT_TRAVEL_RIGHT_OFFSET) <= COLLAPSED_TRAVEL_MAX)
	{
		const float flWheelZ = (Guard_ReadFloat(thisptr, WHEEL_FRONT_LEFT_Z_OFFSET) + Guard_ReadFloat(thisptr, WHEEL_FRONT_RIGHT_Z_OFFSET)) * 0.5f;
		flFrontTravel = Guard_DeriveSuspensionTravel(pVehicleParams[PARAMS_FRONT_RAYTRACE_Z], flWheelZ);

		Guard_WriteFloat(thisptr, FRONT_TRAVEL_LEFT_OFFSET, flFrontTravel);
		Guard_WriteFloat(thisptr, FRONT_TRAVEL_RIGHT_OFFSET, flFrontTravel);
		pVehicleParams[PARAMS_FRONT_SUSPENSION_TRAVEL] = flFrontTravel;
		bPatched = true;
	}

	if (Guard_ReadFloat(thisptr, REAR_TRAVEL_LEFT_OFFSET) <= COLLAPSED_TRAVEL_MAX ||
		Guard_ReadFloat(thisptr, REAR_TRAVEL_RIGHT_OFFSET) <= COLLAPSED_TRAVEL_MAX)
	{
		const float flWheelZ = (Guard_ReadFloat(thisptr, WHEEL_REAR_LEFT_Z_OFFSET) + Guard_ReadFloat(thisptr, WHEEL_REAR_RIGHT_Z_OFFSET)) * 0.5f;
		flRearTravel = Guard_DeriveSuspensionTravel(pVehicleParams[PARAMS_REAR_RAYTRACE_Z], flWheelZ);

		Guard_WriteFloat(thisptr, REAR_TRAVEL_LEFT_OFFSET, flRearTravel);
		Guard_WriteFloat(thisptr, REAR_TRAVEL_RIGHT_OFFSET, flRearTravel);
		pVehicleParams[PARAMS_REAR_SUSPENSION_TRAVEL] = flRearTravel;
		bPatched = true;
	}

	static std::atomic<int> s_nBudget = SUSPENSION_WARNING_BUDGET;

	if (bPatched && s_nBudget.fetch_sub(1) > 0)
	{
		Warning(eDLL_T::SERVER, "R1Delta: vehicle patched collapsed suspension phys=%p front=%.3f rear=%.3f\n",
			thisptr, flFrontTravel, flRearTravel);
	}
	VehicleTuning_ApplyParams(pVehicleParams);

	return nResult;
}

DECLARE_HOOK(VServerCalcWheelData, "server_local.dll + 0x13AF40 : 48 8B C4 48 89 58 18 55 56 57 41 54 41 57 48 8D 68 A8", &CFourWheelVehiclePhysics__CalcWheelData, static_cast<decltype(CFourWheelVehiclePhysics__CalcWheelData)>(&CFourWheelVehiclePhysics::CalcWheelData));
