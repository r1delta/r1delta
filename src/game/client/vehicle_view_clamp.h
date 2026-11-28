//=============================================================================//
//
// Purpose: Engine-free view angle sanitization for seated driveable vehicles.
//
// Stock TFO C_PropVehicleDriveable::UpdateViewAngles (client.dll+0x52A3B0)
// clamps pitch to [-85, +25] and leaves roll unclamped. On a sloped surface,
// -85 + vehicle pitch reaches ~-89 deg (gimbal pole); CInput's world<->local
// conversion (client.dll+0x1F60FC) preserves non-zero roll while parented, so
// rotating yaw near the pole twists roll up to ~150+ deg and permanently flips
// the camera upside down. Clamping pitch away from the pole and zeroing view
// roll keeps the camera upright while preserving the vehicle's physical tilt
// from VehicleViewSmoothing's eye attachment matrix.
//
//=============================================================================//
#ifndef GAME_CLIENT_VEHICLE_VIEW_CLAMP_H
#define GAME_CLIENT_VEHICLE_VIEW_CLAMP_H

#include <algorithm>
#include <cmath>

constexpr float VEHICLE_VIEW_MIN_PITCH = -72.0f;
constexpr float VEHICLE_VIEW_MAX_PITCH = 25.0f;

//-----------------------------------------------------------------------------
// Purpose: normalizes a single Euler angle into [-180, 180], replacing
//          non-finite inputs with 0
//-----------------------------------------------------------------------------
inline float VehicleView_NormalizeAngle(const float flAngle) noexcept
{
	if (!std::isfinite(flAngle))
		return 0.0f;

	float flNorm = std::remainderf(flAngle, 360.0f);
	if (flNorm == -180.0f)
		flNorm = 180.0f;
	return flNorm;
}

//-----------------------------------------------------------------------------
// Purpose: clamps pitch away from the gimbal pole and zeroes accumulated roll
//          in a seated vehicle's viewangles (QAngle[3]: pitch, yaw, roll)
//-----------------------------------------------------------------------------
inline void VehicleView_SanitizeAngles(float* const pAngles) noexcept
{
	if (!pAngles)
		return;

	const float flPitch = VehicleView_NormalizeAngle(pAngles[0]);
	pAngles[0] = std::clamp(flPitch, VEHICLE_VIEW_MIN_PITCH, VEHICLE_VIEW_MAX_PITCH);
	pAngles[1] = VehicleView_NormalizeAngle(pAngles[1]);
	pAngles[2] = 0.0f;
}

#endif // GAME_CLIENT_VEHICLE_VIEW_CLAMP_H
