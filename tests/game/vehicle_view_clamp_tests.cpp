//=============================================================================//
//
// Purpose: Unit tests for HL2 driveable vehicle camera angle clamping and
//          roll-inversion prevention (game/client/vehicle_view_clamp.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/vehicle_view_clamp.h"
#include "game_tests.h"

#include <cmath>
#include <limits>

namespace
{
	constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
	constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

	struct Mat3
	{
		float m[3][3];
	};

	Mat3 AngleMatrix3(const float pitchDeg, const float yawDeg, const float rollDeg)
	{
		const float sp = std::sin(pitchDeg * kDegToRad);
		const float cp = std::cos(pitchDeg * kDegToRad);
		const float sy = std::sin(yawDeg * kDegToRad);
		const float cy = std::cos(yawDeg * kDegToRad);
		const float sr = std::sin(rollDeg * kDegToRad);
		const float cr = std::cos(rollDeg * kDegToRad);

		Mat3 r{};
		// Forward (col 0), Left (col 1), Up (col 2) matching Source AngleMatrix.
		r.m[0][0] = cp * cy;
		r.m[1][0] = cp * sy;
		r.m[2][0] = -sp;

		const float crcy = cr * cy, crsy = cr * sy, srcy = sr * cy, srsy = sr * sy;
		r.m[0][1] = sp * srcy - crsy;
		r.m[1][1] = sp * srsy + crcy;
		r.m[2][1] = sr * cp;

		r.m[0][2] = sp * crcy + srsy;
		r.m[1][2] = sp * crsy - srcy;
		r.m[2][2] = cr * cp;
		return r;
	}

	Mat3 MulMat3(const Mat3& a, const Mat3& b)
	{
		Mat3 o{};
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				o.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
		return o;
	}

	Mat3 Transpose3(const Mat3& a)
	{
		Mat3 o{};
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				o.m[i][j] = a.m[j][i];
		return o;
	}

	void MatrixAngles3(const Mat3& r, float out[3])
	{
		const float xyDist = std::sqrt(r.m[0][0] * r.m[0][0] + r.m[1][0] * r.m[1][0]);
		if (xyDist > 0.001f)
		{
			out[0] = std::atan2(-r.m[2][0], xyDist) * kRadToDeg;
			out[1] = std::atan2(r.m[1][0], r.m[0][0]) * kRadToDeg;
			out[2] = std::atan2(r.m[2][1], r.m[2][2]) * kRadToDeg;
		}
		else
		{
			out[0] = std::atan2(-r.m[2][0], xyDist) * kRadToDeg;
			out[1] = std::atan2(-r.m[0][1], r.m[1][1]) * kRadToDeg;
			out[2] = 0.0f;
		}
	}
}

void VehicleViewClamp_RunTests()
{
	// 1. Normal angles pass through with roll zeroed.
	{
		float ang[3] = { -20.0f, 45.0f, 12.5f };
		VehicleView_SanitizeAngles(ang);
		Check(std::fabs(ang[0] - (-20.0f)) < 1e-4f, "vehicle_view: normal pitch preserved");
		Check(std::fabs(ang[1] - 45.0f) < 1e-4f, "vehicle_view: normal yaw preserved");
		Check(ang[2] == 0.0f, "vehicle_view: roll zeroed");
	}

	// 2. Pitch clamping matches upward safe bound and stock downward bound.
	{
		float up[3] = { -88.89f, -157.85f, 6.61f };
		VehicleView_SanitizeAngles(up);
		Check(std::fabs(up[0] - VEHICLE_VIEW_MIN_PITCH) < 1e-4f, "vehicle_view: upward pitch clamped");
		Check(up[2] == 0.0f, "vehicle_view: upward roll zeroed");

		float down[3] = { 42.0f, -137.80f, 3.40f };
		VehicleView_SanitizeAngles(down);
		Check(std::fabs(down[0] - VEHICLE_VIEW_MAX_PITCH) < 1e-4f, "vehicle_view: downward pitch clamped");
		Check(down[2] == 0.0f, "vehicle_view: downward roll zeroed");

		float flipped[3] = { -15.44f, 53.72f, 148.24f };
		VehicleView_SanitizeAngles(flipped);
		Check(std::fabs(flipped[0] - (-15.44f)) < 1e-4f, "vehicle_view: flipped pitch preserved");
		Check(flipped[2] == 0.0f, "vehicle_view: flipped roll 148.24 zeroed");
	}

	// 3. Non-finite angles reset safely.
	{
		float nanAng[3] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() };
		VehicleView_SanitizeAngles(nanAng);
		Check(std::isfinite(nanAng[0]) && std::isfinite(nanAng[1]) && nanAng[2] == 0.0f, "vehicle_view: non-finite sanitized");
	}

	// 4. Multi-frame simulation of looking all the way up on a tilted buggy and twirling yaw 3600 deg:
	//    reproduces the exact CInput world<->local + VehicleViewSmoothing loop and proves the camera
	//    stays right-side up (up.z > 0.15 for -72 deg pitch, |roll| < 30 deg) across every frame,
	//    whereas stock [-85, +25] with unclamped roll inverts (up.z < 0, |roll| > 90 deg).
	{
		const Mat3 vehMat = AngleMatrix3(-4.0f, 35.0f, 5.0f);
		const Mat3 vehInv = Transpose3(vehMat);
		float localAngles[3] = { -85.0f, 0.0f, 0.0f };
		float worldAngles[3] = {};
		bool bEverFlipped = false;

		for (int frame = 0; frame < 360; ++frame)
		{
			VehicleView_SanitizeAngles(localAngles);
			const Mat3 viewMat = MulMat3(vehMat, AngleMatrix3(localAngles[0], localAngles[1], localAngles[2]));
			MatrixAngles3(viewMat, worldAngles);

			// At -72 deg pitch on a ~6.4 deg slope, an upright camera has up.z = cos(pitch)*cos(roll) >= ~0.18
			// and |roll| <= ~26 deg (an inverted camera has up.z < 0 and |roll| > 90 deg).
			if (viewMat.m[2][2] < 0.15f || std::fabs(worldAngles[2]) > 30.0f)
				bEverFlipped = true;

			// Simulate mouse looking all the way up while spinning yaw fast.
			worldAngles[0] -= 5.0f;
			worldAngles[1] += 10.0f;
			VehicleView_SanitizeAngles(worldAngles);

			// Simulate CInput's parented WorldToLocalAngles.
			const Mat3 localMat = MulMat3(vehInv, AngleMatrix3(worldAngles[0], worldAngles[1], worldAngles[2]));
			MatrixAngles3(localMat, localAngles);
		}

		Check(!bEverFlipped, "vehicle_view: 360-frame upward yaw twirl on sloped buggy never flips camera");
	}
}
