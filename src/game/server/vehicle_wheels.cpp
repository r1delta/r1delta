//=============================================================================//
// Purpose: Move vehicle wheels with teleports and recover wheels sunk in terrain.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/vehicle_wheels.h"
#include "game/server/vehicle_base.h"
#include "game/server/util_server.h"
#include "vphysics/physics_object.h"
#include "gametrace.h"
#include "mathlib/mathlib.h"

#include <algorithm>
#include <atomic>

constexpr uint WHEEL_TRACE_MASK = 0x400B;
constexpr float FLOOR_MIN_NORMAL_Z = 0.7f;
constexpr float PROBE_HEIGHT_RADII = 2.0f;
constexpr float SUNK_WHEEL_TOLERANCE = 2.0f;
constexpr float LIFTED_WHEEL_GAP = 1.0f;
constexpr int LIFT_WARNING_BUDGET = 32;

static IPhysicsObject* VehicleWheels_GetBody(const CPropVehicle* const pVehicle)
{
	return *reinterpret_cast<IPhysicsObject* const*>(reinterpret_cast<const byte*>(pVehicle) + 0x258);
}

static int VehicleWheels_GetCount(CPropVehicle* const pVehicle)
{
	CFourWheelVehiclePhysics* const pPhysics = pVehicle->GetPhysics();
	const int nWheels = pPhysics->GetWheelCount();
	if (nWheels < 0 || nWheels > 4)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "Vehicle %p has %d wheels; this build supports at most 4\n", pVehicle, nWheels);
	for (int i = 0; i < nWheels; ++i)
	{
		if (!pPhysics->GetWheel(i))
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "Vehicle %p wheel %d of %d has no physics object\n", pVehicle, i, nWheels);
	}
	return nWheels;
}

// CPropVehicle inherits CBaseAnimating's native Teleport implementation. Detour
// that body, discriminate its actual native receiver, and leave every other
// animating entity unchanged; no shared vtable or return-only leaf is modified.
DECLARE_HOOK(VehicleWheelsTeleport,
	"server_local.dll + 0x089B70 : 40 53 48 83 EC 30 0F B6 44 24 68 48 8B D9 88 44 24 28 0F B6 44 24 60",
	[](auto& hook, CBaseAnimating* pEntity, const Vector* pPosition, const QAngle* pAngles,
		const Vector* pVelocity, bool bHighAccuracyContacts, bool bNoInterpolation) -> void
{
	const uintp nVTable = pEntity ? *reinterpret_cast<const uintp*>(pEntity) : 0;
	const bool bVehicle = nVTable == g_ServerDll.Offset(0x8852D0).GetPtr()
		|| nVTable == g_ServerDll.Offset(0x885D50).GetPtr();
	CPropVehicle* const pVehicle = bVehicle ? static_cast<CPropVehicle*>(pEntity) : nullptr;
	IPhysicsObject* const pBody = pVehicle ? VehicleWheels_GetBody(pVehicle) : nullptr;
	if (!pBody)
	{
		hook.Original(pEntity, pPosition, pAngles, pVelocity, bHighAccuracyContacts, bNoInterpolation);
		return;
	}

	matrix3x4_t before;
	pBody->GetPositionMatrix(&before);
	hook.Original(pEntity, pPosition, pAngles, pVelocity, bHighAccuracyContacts, bNoInterpolation);
	matrix3x4_t after, inverse, relative;
	pBody->GetPositionMatrix(&after);
	MatrixInvert(before, inverse);
	ConcatTransforms(after, inverse, relative);

	const int nWheels = VehicleWheels_GetCount(pVehicle);
	for (int i = 0; i < nWheels; ++i)
	{
		IPhysicsObject* const pWheel = pVehicle->GetPhysics()->GetWheel(i);
		matrix3x4_t wheel, moved;
		pWheel->GetPositionMatrix(&wheel);
		ConcatTransforms(relative, wheel, moved);
		pWheel->SetPositionMatrix(moved, true);
	}
	pBody->Wake();
});

void VehicleWheels_LiftSunkWheels(CPropVehicle* const pVehicle)
{
	IPhysicsObject* const pBody = VehicleWheels_GetBody(pVehicle);
	if (!pBody)
		return;

	const int nWheels = VehicleWheels_GetCount(pVehicle);
	for (int i = 0; i < nWheels; ++i)
	{
		IPhysicsObject* const pWheel = pVehicle->GetPhysics()->GetWheel(i);
		const float flRadius = pWheel->GetSphereRadius();
		if (flRadius <= 0.0f)
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "Vehicle %p wheel %d is not a sphere\n", pVehicle, i);

		Vector center, bodyCenter;
		QAngle angles;
		pWheel->GetPosition(&center, &angles);
		pBody->GetPosition(&bodyCenter, nullptr);
		const float flBottom = center.z - flRadius;
		const Vector probeStart(center.x, center.y, (std::max)(center.z + flRadius * PROBE_HEIGHT_RADII, bodyCenter.z));
		const Vector probeEnd(center.x, center.y, flBottom);
		trace_t surface;
		UTIL_TraceLine(probeStart, probeEnd, WHEEL_TRACE_MASK, pVehicle, 0, 0, &surface);
		if (surface.fraction >= 1.0f || surface.startsolid || surface.allsolid
			|| surface.plane.normal.z < FLOOR_MIN_NORMAL_Z || surface.endpos.z - flBottom <= SUNK_WHEEL_TOLERANCE)
			continue;

		const Vector lifted = surface.endpos + surface.plane.normal * (flRadius + LIFTED_WHEEL_GAP);
		pWheel->SetPosition(lifted, angles, true);
		Vector bodyVelocity;
		pBody->GetVelocity(&bodyVelocity, nullptr);
		pWheel->SetVelocity(&bodyVelocity, nullptr);
		pBody->Wake();

		static std::atomic<int> s_nBudget = LIFT_WARNING_BUDGET;
		if (s_nBudget.fetch_sub(1) > 0)
			Warning(eDLL_T::SERVER, "R1Delta: vehicle %p wheel %d was %.1f into the world surface; put back on top\n",
				pVehicle, i, surface.endpos.z - flBottom);
	}
}
