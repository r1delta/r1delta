//=============================================================================//
//
// Purpose: HL2 driveable buggy usability tuning (hill-climbing power, AWD
//          torque split, crisp steering, anti-flip stability) and the
//          buggy_unstuck self-right/hop command.
//
// Layout of vehicleparams_t (168 floats) verified against SDK 2007/2013
// vphysics/vehicles.h and server_local.dll+0x13ADD0..0x13C4A5:
//   [0]      axleCount (int)
//   [1]      wheelsPerAxle (int)
//   [2..4]   body.massCenterOverride (Vector)       (+0x08..+0x10)
//   [5]      body.massOverride                      (+0x14)
//   [10]     body.keepUprightTorque                 (+0x28)
//   [12..40] axles[0] (front, stride 29 floats):
//            +17 wheels.frictionScale  -> [29]
//            +27 torqueFactor          -> [39]
//   [41..69] axles[1] (rear, stride 29 floats):
//            +17 wheels.frictionScale  -> [58]
//            +27 torqueFactor          -> [68]
//   [128]    engine.horsepower                      (+0x200)
//   [129]    engine.maxSpeed                        (+0x204)
//   [130]    engine.maxRevSpeed                     (+0x208)
//   [132]    engine.axleRatio                       (+0x210)
//   [133]    engine.throttleTime                    (+0x214)
//   [143]    engine.boostForce                      (+0x23C)
//   [146]    engine.boostMaxSpeed                   (+0x248)
//   [150]    steering.degreesSlow                   (+0x258)
//   [151]    steering.degreesFast                   (+0x25C)
//   [152]    steering.degreesBoost                  (+0x260)
//   [153]    steering.steeringRateSlow              (+0x264)
//   [154]    steering.steeringRateFast              (+0x268)
//   [155]    steering.steeringRestRateSlow          (+0x26C)
//   [156]    steering.steeringRestRateFast          (+0x270)
//   [159]    steering.turnThrottleReduceSlow        (+0x27C)
//   [160]    steering.turnThrottleReduceFast        (+0x280)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/player.h"
#include "game/server/vehicle_base.h"
#include "game/server/util_server.h"
#include "vphysics/physics_object.h"
#include "gametrace.h"
#include "game/server/vehicle_tuning.h"
#include "game/server/vehicle_wheels.h"
#include "tier1/convar.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// vehicleparams_t float indices (verified against server_local.dll+0x13ADD0 & 0x13C3D0).
constexpr int VP_BODY_MASS_CENTER_X = 2;
constexpr int VP_BODY_MASS_CENTER_Y = 3;
constexpr int VP_BODY_MASS_CENTER_Z = 4;
constexpr int VP_BODY_KEEP_UPRIGHT_TORQUE = 10;

constexpr int VP_AXLE0_BASE = 12;
constexpr int VP_AXLE_STRIDE = 29;
constexpr int VP_AXLE_WHEEL_FRICTION_OFFSET = 17;
constexpr int VP_AXLE_TORQUE_FACTOR_OFFSET = 27;

constexpr int VP_ENGINE_HORSEPOWER = 128;
constexpr int VP_ENGINE_MAX_SPEED = 129;
constexpr int VP_ENGINE_MAX_REV_SPEED = 130;
constexpr int VP_ENGINE_AXLE_RATIO = 132;
constexpr int VP_ENGINE_THROTTLE_TIME = 133;
constexpr int VP_ENGINE_BOOST_FORCE = 143;
constexpr int VP_ENGINE_BOOST_MAX_SPEED = 146;

constexpr int VP_STEER_DEGREES_SLOW = 150;
constexpr int VP_STEER_DEGREES_FAST = 151;
constexpr int VP_STEER_DEGREES_BOOST = 152;
constexpr int VP_STEER_RATE_SLOW = 153;
constexpr int VP_STEER_RATE_FAST = 154;
constexpr int VP_STEER_REST_RATE_SLOW = 155;
constexpr int VP_STEER_REST_RATE_FAST = 156;
constexpr int VP_STEER_TURN_THROTTLE_REDUCE_SLOW = 159;
constexpr int VP_STEER_TURN_THROTTLE_REDUCE_FAST = 160;

constexpr unsigned int VT_TRACE_MASK_SOLID_BRUSHONLY = 0x400Bu;
constexpr int VT_TRACE_COLLISION_GROUP_NONE = 0;
constexpr int VT_TRACE_KIND_LINE = 0;

constexpr float VT_DEG_TO_RAD = 0.017453292519943295f;
constexpr float VT_BODY_ROOF_CLEARANCE = 76.0f;

// Live-tweakable HL2 buggy convars (for Friday Night Fights tuning on Kings Canyon).
static ConVar buggy_tune_enable("buggy_tune_enable", "1", FCVAR_NONE,
	"Enable Kings Canyon HL2 buggy hill-climbing, steering, and anti-roll tuning.");
static ConVar buggy_horsepower_scale("buggy_horsepower_scale", "1.65", FCVAR_NONE,
	"Multiplier on HL2 buggy engine horsepower (stock 350 hp; 1.65 -> ~578 hp for Kings Canyon ridges).");
static ConVar buggy_axle_ratio_scale("buggy_axle_ratio_scale", "1.20", FCVAR_NONE,
	"Multiplier on final drive axle ratio for stronger low-end hill torque.");
static ConVar buggy_max_speed("buggy_max_speed", "48", FCVAR_NONE,
	"Override max forward speed in mph (stock 35; <= 0 keeps script value).");
static ConVar buggy_boost_speed("buggy_boost_speed", "65", FCVAR_NONE,
	"Override max turbo boost speed in mph (stock 46; <= 0 keeps script value).");
static ConVar buggy_front_torque_ratio("buggy_front_torque_ratio", "0.45", FCVAR_NONE,
	"Front/rear AWD torque split (0.0..1.0; stock 0.30 front / 0.70 rear; 0.45/0.55 climbs steep slopes cleanly).");
static ConVar buggy_friction_scale("buggy_friction_scale", "1.25", FCVAR_NONE,
	"Tire friction multiplier applied to front and rear wheels.");
static ConVar buggy_steer_slow_deg("buggy_steer_slow_deg", "52", FCVAR_NONE,
	"Max steering angle in degrees at low speed (stock 50; <= 0 keeps script value).");
static ConVar buggy_steer_fast_deg("buggy_steer_fast_deg", "28", FCVAR_NONE,
	"Max steering angle in degrees at high speed (stock 18; <= 0 keeps script value).");
static ConVar buggy_steer_rate_scale("buggy_steer_rate_scale", "1.45", FCVAR_NONE,
	"Multiplier on steering turn-in and return rates.");
static ConVar buggy_turn_throttle_reduce("buggy_turn_throttle_reduce", "0.35", FCVAR_NONE,
	"High-speed turn throttle reduction (stock 2.0 chokes power in turns; < 0 keeps script value).");
static ConVar buggy_center_of_mass_z("buggy_center_of_mass_z", "-6.0", FCVAR_NONE,
	"Vertical center-of-mass override in inches (stock +12.0; lower values reduce rollovers).");
static ConVar buggy_upright_torque("buggy_upright_torque", "3200.0", FCVAR_NONE,
	"Self-stabilizing upright torque (keepUprightTorque, stock 0; < 0 keeps script value).");

static ConVar buggy_unstuck_cooldown("buggy_unstuck_cooldown", "3.0", FCVAR_NONE,
	"Cooldown in seconds between buggy_unstuck self-right/hop uses per player.");
static ConVar buggy_unstuck_lift("buggy_unstuck_lift", "48.0", FCVAR_NONE,
	"Upward lift in inches applied by buggy_unstuck (clamped by overhead geometry).");
static ConVar buggy_unstuck_hop_z("buggy_unstuck_hop_z", "240.0", FCVAR_NONE,
	"Upward velocity impulse applied by buggy_unstuck.");
static ConVar buggy_unstuck_forward("buggy_unstuck_forward", "180.0", FCVAR_NONE,
	"Forward velocity nudge along buggy yaw applied by buggy_unstuck.");


static std::unordered_map<CBasePlayer*, uint64> s_mapUnstuckCooldownMs;

void VehicleTuning_OnLevelShutdown()
{
	s_mapUnstuckCooldownMs.clear();
}

void VehicleTuning_ApplyParams(float* const pVehicleParams)
{
	if (!pVehicleParams || !buggy_tune_enable.GetBool())
		return;

	const int nAxleCount = *reinterpret_cast<const int*>(&pVehicleParams[0]);
	const float flStockHp = pVehicleParams[VP_ENGINE_HORSEPOWER];
	const float flStockMaxSpd = pVehicleParams[VP_ENGINE_MAX_SPEED];
	const float flStockSteerSlow = pVehicleParams[VP_STEER_DEGREES_SLOW];

	// Layout self-check so we never corrupt an unexpected vehicleparams_t.
	if (nAxleCount < 2 || nAxleCount > 4 ||
		!std::isfinite(flStockHp) || flStockHp < 20.0f || flStockHp > 10000.0f ||
		!std::isfinite(flStockMaxSpd) || flStockMaxSpd < 5.0f || flStockMaxSpd > 500.0f ||
		!std::isfinite(flStockSteerSlow) || flStockSteerSlow < 5.0f || flStockSteerSlow > 90.0f)
	{
		Warning(eDLL_T::SERVER, "VehicleTuning: unexpected vehicleparams_t layout (axles=%d hp=%.1f spd=%.1f steer=%.1f); skipping tune.\n",
			nAxleCount, flStockHp, flStockMaxSpd, flStockSteerSlow);
		return;
	}

	// Powertrain: stronger hill climbing & brisker throttle response.
	const float flHpScale = (std::max)(buggy_horsepower_scale.GetFloat(), 0.25f);
	const float flAxleScale = (std::max)(buggy_axle_ratio_scale.GetFloat(), 0.25f);
	pVehicleParams[VP_ENGINE_HORSEPOWER] = flStockHp * flHpScale;
	pVehicleParams[VP_ENGINE_AXLE_RATIO] *= flAxleScale;
	if (pVehicleParams[VP_ENGINE_THROTTLE_TIME] > 0.35f)
		pVehicleParams[VP_ENGINE_THROTTLE_TIME] = 0.35f;

	const float flMaxSpd = buggy_max_speed.GetFloat();
	if (flMaxSpd > 0.0f)
	{
		pVehicleParams[VP_ENGINE_MAX_SPEED] = flMaxSpd;
		pVehicleParams[VP_ENGINE_MAX_REV_SPEED] = (std::max)(pVehicleParams[VP_ENGINE_MAX_REV_SPEED], flMaxSpd * 0.42f);
	}

	const float flBoostSpd = buggy_boost_speed.GetFloat();
	if (flBoostSpd > 0.0f)
	{
		pVehicleParams[VP_ENGINE_BOOST_MAX_SPEED] = flBoostSpd;
		pVehicleParams[VP_ENGINE_BOOST_FORCE] = (std::max)(pVehicleParams[VP_ENGINE_BOOST_FORCE], 1.5f);
	}

	// AWD torque split + tire grip across front & rear axles.
	const float flFrontRatio = std::clamp(buggy_front_torque_ratio.GetFloat(), 0.0f, 1.0f);
	const float flFricScale = (std::max)(buggy_friction_scale.GetFloat(), 0.25f);

	const int nFrontFriction = VP_AXLE0_BASE + VP_AXLE_WHEEL_FRICTION_OFFSET;
	const int nRearFriction = VP_AXLE0_BASE + VP_AXLE_STRIDE + VP_AXLE_WHEEL_FRICTION_OFFSET;
	const int nFrontTorque = VP_AXLE0_BASE + VP_AXLE_TORQUE_FACTOR_OFFSET;
	const int nRearTorque = VP_AXLE0_BASE + VP_AXLE_STRIDE + VP_AXLE_TORQUE_FACTOR_OFFSET;

	pVehicleParams[nFrontFriction] *= flFricScale;
	pVehicleParams[nRearFriction] *= flFricScale;
	pVehicleParams[nFrontTorque] = flFrontRatio;
	pVehicleParams[nRearTorque] = 1.0f - flFrontRatio;

	// Steering: wider high-speed lock, snappier response, less corner throttle choke.
	const float flSteerSlow = buggy_steer_slow_deg.GetFloat();
	const float flSteerFast = buggy_steer_fast_deg.GetFloat();
	if (flSteerSlow > 0.0f)
		pVehicleParams[VP_STEER_DEGREES_SLOW] = flSteerSlow;
	if (flSteerFast > 0.0f)
	{
		pVehicleParams[VP_STEER_DEGREES_FAST] = flSteerFast;
		pVehicleParams[VP_STEER_DEGREES_BOOST] = (std::max)(pVehicleParams[VP_STEER_DEGREES_BOOST], flSteerFast * 0.65f);
	}

	const float flSteerRate = (std::max)(buggy_steer_rate_scale.GetFloat(), 0.25f);
	pVehicleParams[VP_STEER_RATE_SLOW] *= flSteerRate;
	pVehicleParams[VP_STEER_RATE_FAST] *= flSteerRate;
	pVehicleParams[VP_STEER_REST_RATE_SLOW] *= flSteerRate;
	pVehicleParams[VP_STEER_REST_RATE_FAST] *= flSteerRate;

	const float flTurnReduce = buggy_turn_throttle_reduce.GetFloat();
	if (flTurnReduce >= 0.0f)
	{
		pVehicleParams[VP_STEER_TURN_THROTTLE_REDUCE_FAST] = flTurnReduce;
		pVehicleParams[VP_STEER_TURN_THROTTLE_REDUCE_SLOW] = (std::min)(pVehicleParams[VP_STEER_TURN_THROTTLE_REDUCE_SLOW], flTurnReduce);
	}

	// Stability: lower center of mass & upright stabilizing torque to resist rolling on rough terrain.
	pVehicleParams[VP_BODY_MASS_CENTER_Z] = buggy_center_of_mass_z.GetFloat();
	const float flUpright = buggy_upright_torque.GetFloat();
	if (flUpright >= 0.0f)
		pVehicleParams[VP_BODY_KEEP_UPRIGHT_TORQUE] = flUpright;

	static bool s_bLoggedFirstTune = false;
	if (!s_bLoggedFirstTune)
	{
		s_bLoggedFirstTune = true;
		Msg(eDLL_T::SERVER, "VehicleTuning: tuned buggy hp %.0f->%.0f maxSpd=%.0f boost=%.0f AWD=%.2f/%.2f fric*=%.2f steer=%.0f/%.0f deg comZ=%.1f upright=%.0f\n",
			flStockHp, pVehicleParams[VP_ENGINE_HORSEPOWER],
			pVehicleParams[VP_ENGINE_MAX_SPEED], pVehicleParams[VP_ENGINE_BOOST_MAX_SPEED],
			pVehicleParams[nFrontTorque], pVehicleParams[nRearTorque], flFricScale,
			pVehicleParams[VP_STEER_DEGREES_SLOW], pVehicleParams[VP_STEER_DEGREES_FAST],
			pVehicleParams[VP_BODY_MASS_CENTER_Z], pVehicleParams[VP_BODY_KEEP_UPRIGHT_TORQUE]);
	}
}

bool VehicleTuning_HandleUnstuck(CBasePlayer* const pPlayer)
{
	if (!pPlayer)
		return false;

	CBaseEntity* const pEntity = pPlayer->GetVehicleEntity();
	if (!pEntity || pEntity == pPlayer || !CPropVehicleDriveable::IsFourWheelVehicle(pEntity->GetServerVehicle()))
	{
		Msg(eDLL_T::SERVER, "buggy_unstuck: player is not in a driveable buggy.\n");
		return true;
	}

	CPropVehicleDriveable* const pVehicle = static_cast<CPropVehicleDriveable*>(pEntity);
	IPhysicsObject* const pBody = *reinterpret_cast<IPhysicsObject* const*>(
		reinterpret_cast<const byte*>(pVehicle) + 0x258);
	const int nWheels = pVehicle->GetPhysics()->GetWheelCount();

	if (!pBody || nWheels <= 0 || nWheels > 4)
	{
		Msg(eDLL_T::SERVER, "buggy_unstuck: current vehicle is not a 4-wheel physics buggy.\n");
		return true;
	}

	const uint64 nNowMs = GetTickCount64();
	const uint64 nCooldownMs = static_cast<uint64>((std::max)(buggy_unstuck_cooldown.GetFloat(), 0.0f) * 1000.0f);
	const auto it = s_mapUnstuckCooldownMs.find(pPlayer);
	if (it != s_mapUnstuckCooldownMs.end() && nNowMs < it->second + nCooldownMs)
	{
		const float flRemain = static_cast<float>((it->second + nCooldownMs) - nNowMs) * 0.001f;
		DevMsg(eDLL_T::SERVER, "buggy_unstuck: cooldown %.1fs remaining\n", flRemain);
		return true;
	}
	s_mapUnstuckCooldownMs[pPlayer] = nNowMs;

	Vector pos;
	QAngle ang;
	pBody->GetPosition(&pos, &ang);

	// Trace upward so unstuck never shoves the buggy through a bunker/tunnel ceiling.
	const float flRequestedLift = (std::max)(buggy_unstuck_lift.GetFloat(), 8.0f);
	float flSafeLift = flRequestedLift;
	const Vector traceStart(pos.x, pos.y, pos.z + 16.0f);
	const Vector traceEnd(pos.x, pos.y, pos.z + flRequestedLift + VT_BODY_ROOF_CLEARANCE);
	trace_t tr{};
	UTIL_TraceLine(traceStart, traceEnd, VT_TRACE_MASK_SOLID_BRUSHONLY,
		pVehicle, VT_TRACE_COLLISION_GROUP_NONE, VT_TRACE_KIND_LINE, &tr);
	if (tr.fraction < 1.0f && !tr.startsolid && !tr.allsolid)
	{
		const float flHeadroom = (tr.endpos.z - pos.z) - VT_BODY_ROOF_CLEARANCE;
		flSafeLift = std::clamp(flHeadroom, 4.0f, flRequestedLift);
	}

	const float flYawRad = ang.y * VT_DEG_TO_RAD;
	const float flFwd = buggy_unstuck_forward.GetFloat();
	const float flHopZ = buggy_unstuck_hop_z.GetFloat();

	const Vector newPos(pos.x, pos.y, pos.z + flSafeLift);
	const QAngle levelAng(0.0f, ang.y, 0.0f);
	const Vector hopVel(std::cos(flYawRad) * flFwd, std::sin(flYawRad) * flFwd, flHopZ);
	const AngularImpulse zeroAngVel(0.0f, 0.0f, 0.0f);

	// The native animating teleport boundary also transforms the sphere wheels.
	pVehicle->Teleport(&newPos, &levelAng, &hopVel, true, true);
	pBody->SetVelocity(&hopVel, &zeroAngVel);
	pBody->Wake();
	for (int i = 0; i < nWheels; ++i)
	{
		if (IPhysicsObject* const pWheel = pVehicle->GetPhysics()->GetWheel(i))
		{
			pWheel->SetVelocity(&hopVel, &zeroAngVel);
			pWheel->Wake();
		}
	}

	Msg(eDLL_T::SERVER, "buggy_unstuck: self-righted vehicle %p (lift=+%.1fu, yaw=%.0f, hop=%.0f)\n",
		pVehicle, flSafeLift, ang.y, flHopZ);
	return true;
}
