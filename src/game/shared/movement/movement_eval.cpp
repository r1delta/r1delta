//=============================================================================//
//
// Purpose: Running a movement program around one native movement solve
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_eval.h"
#include "game/shared/movement/movement_input.h"
#include "game/shared/gamemovement.h"
#include "public/bspflags.h"
#include "tier1/cvar.h"

namespace
{

constexpr float MOVE_MIN_WISH_LENGTH_SQUARED = 1.0f;
constexpr float MOVE_NORMALIZE_EPSILON = 1.1754944e-38f;

thread_local MovementEvaluation_t* s_pSolving = nullptr;

class CSolveScope
{
public:
	explicit CSolveScope(MovementEvaluation_t* const pSample) { s_pSolving = pSample; }
	~CSolveScope() { s_pSolving = nullptr; }
};

//-----------------------------------------------------------------------------
// Purpose: reads the movement's values the program may change
//-----------------------------------------------------------------------------
void ReadValues(MovementEvaluation_t& sample)
{
	const uintp move = sample.moveData;

	sample.values.origin = Movement_ReadVector(reinterpret_cast<CMoveData*>(move)->m_vecAbsOrigin);
	sample.values.velocity = Movement_ReadVector(reinterpret_cast<CMoveData*>(move)->m_vecVelocity);
	sample.values.angles = Movement_ReadVector(reinterpret_cast<CMoveData*>(move)->m_vecViewAngles);
	sample.values.buttons = reinterpret_cast<CMoveData*>(move)->m_nButtons;
	sample.values.oldButtons = reinterpret_cast<CMoveData*>(move)->m_nOldButtons;
	sample.values.forwardSpeed = reinterpret_cast<CMoveData*>(move)->m_flForwardMove;
	sample.values.sideSpeed = reinterpret_cast<CMoveData*>(move)->m_flSideMove;
	sample.values.upSpeed = reinterpret_cast<CMoveData*>(move)->m_flUpMove;
	sample.values.maxSpeed = reinterpret_cast<CMoveData*>(move)->m_flMaxSpeed;
	sample.values.clientMaxSpeed = reinterpret_cast<CMoveData*>(move)->m_flClientMaxSpeed;
	sample.values.remainingAirJumps = Movement_PlayerField<int>(Movement_Native(sample.domain), sample.player, MovementPlayerField_t::JUMP_COUNT);
	sample.values.jumpPower = Movement_PlayerField<float>(Movement_Native(sample.domain), sample.player, MovementPlayerField_t::JUMP_POWER);
}

//-----------------------------------------------------------------------------
// Purpose: writes the values back, keeping what derives from them coherent
//-----------------------------------------------------------------------------
void WriteValues(const MovementEvaluation_t& sample)
{
	const uintp move = sample.moveData;
	const MovementValues_t& value = sample.values;
	const bool bChangedWish = value.forwardSpeed != reinterpret_cast<CMoveData*>(move)->m_flForwardMove
		|| value.sideSpeed != reinterpret_cast<CMoveData*>(move)->m_flSideMove;

	Movement_WriteVector(reinterpret_cast<CMoveData*>(move)->m_vecAbsOrigin, value.origin);
	Movement_WriteVector(reinterpret_cast<CMoveData*>(move)->m_vecVelocity, value.velocity);
	reinterpret_cast<CMoveData*>(move)->m_nButtons = value.buttons;
	reinterpret_cast<CMoveData*>(move)->m_nOldButtons = value.oldButtons;
	reinterpret_cast<CMoveData*>(move)->m_flForwardMove = value.forwardSpeed;
	reinterpret_cast<CMoveData*>(move)->m_flSideMove = value.sideSpeed;
	reinterpret_cast<CMoveData*>(move)->m_flUpMove = value.upSpeed;

	if (bChangedWish)
	{
		// Keep the native planar wish direction coherent with edited inputs.
		const CMoveData& moveData = *reinterpret_cast<CMoveData*>(move);
		MoveVector_t wish;
		wish.x = value.forwardSpeed * moveData.m_vecViewForward.x + value.sideSpeed * moveData.m_vecViewRight.x;
		wish.y = value.forwardSpeed * moveData.m_vecViewForward.y + value.sideSpeed * moveData.m_vecViewRight.y;
		wish.z = 0.0f;

		const float flSquared = wish.x * wish.x + wish.y * wish.y;

		if (flSquared > MOVE_MIN_WISH_LENGTH_SQUARED)
		{
			const float flInverse = 1.0f / (std::sqrt(flSquared) + MOVE_NORMALIZE_EPSILON);
			wish.x *= flInverse;
			wish.y *= flInverse;
		}

		Movement_WriteVector(reinterpret_cast<CMoveData*>(move)->m_vecWishDirection, wish);
	}

	Movement_Native(sample.domain).SetJumpState(sample.player, value.remainingAirJumps, value.jumpPower);
}

//-----------------------------------------------------------------------------
// Purpose: reads the player facts the program can query
//-----------------------------------------------------------------------------
void ReadContext(MovementEvaluation_t& sample)
{
	const MovementNative_t& native = Movement_Native(sample.domain);

	sample.flags = native.Flags(sample.player);
	sample.moveType = native.MoveType(sample.player);
	sample.alive = native.IsAlive(sample.player);
	sample.titan = native.IsTitan(sample.player);
	sample.grounded = native.IsOnGround(sample.player);
	sample.wallRunning = native.IsWallRunning(sample.player);
	sample.traversing = sample.moveType == MOVEMENT_MOVETYPE_TRAVERSE;
	sample.ziplining = native.IsZiplining(sample.player);
	native.ReadHull(sample.movement, sample.player, sample.hullMin, sample.hullMax);

	MoveVector_t eye;
	native.ReadEyeOffset(sample.player, eye);
	sample.eyeOffset = eye;
}

//-----------------------------------------------------------------------------
// Purpose: sv_gravity, as the replicated value both peers share
//-----------------------------------------------------------------------------
bool ReadCommandGravity(float& flGravity)
{
	static const ConVar* s_pGravity = nullptr;

	if (!s_pGravity)
	{
		if (!g_pCVar)
			return false;

		s_pGravity = g_pCVar->FindVar("sv_gravity");

		if (!s_pGravity)
			return false;
	}

	flGravity = s_pGravity->GetFloat();
	return std::isfinite(flGravity);
}

bool Fill(MovementEvaluation_t& sample, const MovementDomain_t domain, const uintp movement, const uintp player,
	const uintp command, const MovementProgram_t& program, const MovementState_t& before)
{
	const MovementNative_t& native = Movement_Native(domain);

	sample.domain = domain;
	sample.program = &program;
	sample.movement = movement;
	sample.player = player;
	sample.playerHandle = Movement_NetworkHandle(Movement_NativeHandle(native, player));
	sample.moveData = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->mv);
	sample.command = MovementEval_CommandNumber(command);
	sample.tick = MoveField<uint32>(command, USERCMD_TICKCOUNT_OFFSET);
	MovementInput_Read(command, true, sample.customButtons);
	sample.state = before;

	if (!sample.moveData)
		return false;

	native.ReadTimes(sample.time, sample.frameTime);

	if (!ReadCommandGravity(sample.worldGravity))
	{
		Warning(native.domain == MovementDomain_t::CLIENT ? eDLL_T::CLIENT : eDLL_T::SERVER,
			"Movement: the replicated sv_gravity is unavailable or not finite\n");
		return false;
	}

	ReadValues(sample);
	ReadContext(sample);

	return std::isfinite(sample.time) && std::isfinite(sample.frameTime) && sample.frameTime >= 0.0f
		&& Movement_IsFinite(sample.values.origin) && Movement_IsFinite(sample.values.velocity)
		&& Movement_IsFinite(sample.values.angles) && Movement_IsFinite(sample.hullMin) && Movement_IsFinite(sample.hullMax)
		&& Movement_IsFinite(sample.eyeOffset);
}

bool FillCheckpointContext(MovementEvaluation_t& sample, MovementCheckpointContext_t& context)
{
	if (!MovementCheckpoints_ReadPlayerContext(sample.domain, sample.player, context))
		return false;

	context.domain = sample.domain;
	context.player = sample.player;
	context.movement = sample.movement;
	context.moveData = sample.moveData;
	context.overrides = sample.overrides;
	context.viewForward = Movement_ReadVector(reinterpret_cast<CMoveData*>(sample.moveData)->m_vecViewForward);
	context.inputDirection = Movement_ReadVector(reinterpret_cast<CMoveData*>(sample.moveData)->m_vecWishDirection);
	context.waterLevel = reinterpret_cast<CGameMovement*>(sample.movement)->m_nWaterLevel;
	context.duckRequested = (sample.values.buttons & MOVEMENT_BUTTON_DUCK) != 0 || context.crouchToggled;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: a native checkpoint the program asked for: runs the program in the
//          checkpoint's phase
// Output : true when the program replaced the friction routine
//-----------------------------------------------------------------------------
bool RunCheckpoint(MovementCheckpointContext_t& context)
{
	MovementEvaluation_t& sample = *static_cast<MovementEvaluation_t*>(context.user);

	if (sample.failed || !(sample.overrides->checkpointMask & (1u << static_cast<unsigned>(context.stage))))
		return false;

	ReadValues(sample);
	ReadContext(sample);
	sample.grounded = context.grounded;
	sample.values.velocity = context.velocity;

	MovementCheckpointContext_t* const pPrevious = sample.checkpoint;
	sample.checkpoint = &context;
	sample.phase = MOVE_PHASE_CHECKPOINT_FIRST + static_cast<int>(context.stage);
	sample.replaceFriction = false;
	const bool bOk = Movement_ExecuteSource(sample);
	sample.checkpoint = pPrevious;

	if (!bOk)
	{
		sample.failed = true;
		*sample.overrides = MovementCheckpointOverrides_t{};
		return false;
	}

	WriteValues(sample);
	context.velocity = sample.values.velocity;
	return context.stage != MovementCheckpointStage_t::FRICTION || sample.replaceFriction;
}
}

//-----------------------------------------------------------------------------
// Purpose: runs the program around the native solve
//-----------------------------------------------------------------------------
MovementOutcome_t MovementEval_Run(const MovementRunContext_t& context, MovementEvaluation_t& sample)
{
	MovementCheckpointOverrides_t overrides;
	MovementCheckpointContext_t commandContext;
	sample.overrides = &overrides;
	sample.checkpoint = &commandContext;

	struct Detach_t
	{
		MovementEvaluation_t& s;
		~Detach_t() { s.overrides = nullptr; s.checkpoint = nullptr; }
	} detach{ sample };

	if (!Fill(sample, context.domain, context.movement, context.player, context.command, *context.program, *context.before)
		|| !FillCheckpointContext(sample, commandContext) || !Movement_ExecuteSource(sample))
		return MovementOutcome_t::SETUP_FAILED;

	// Keep both pre solver phases transactional: neither writes native data until
	// both callbacks have completed. Only native owned evaluation data crosses phases.
	sample.phase = MOVE_PHASE_SIMULATE;

	if (!Movement_ExecuteSource(sample))
		return MovementOutcome_t::SIMULATE_FAILED;

	WriteValues(sample);
	overrides.frictionScale = sample.frictionScale;

	CMovementCheckpointScope checkpoints(context.domain, context.player, context.movement, sample.moveData, overrides, &RunCheckpoint, &sample);

	if (!checkpoints.Ready())
		return MovementOutcome_t::SCOPE_FAILED;

	{
		CSolveScope solving(&sample);
		context.solve(reinterpret_cast<CGameMovement*>(context.movement));
	}

	if (sample.failed || checkpoints.Failed())
		return MovementOutcome_t::CHECKPOINT_FAILED;

	if (!context.isCurrent(context.user))
		return MovementOutcome_t::STALE;

	ReadValues(sample);
	ReadContext(sample);
	FillCheckpointContext(sample, commandContext);
	sample.phase = MOVE_PHASE_FINISH;

	if (!Movement_ExecuteSource(sample))
		return MovementOutcome_t::FINISH_FAILED;

	WriteValues(sample);
	return MovementOutcome_t::COMPLETED;
}

MovementEvaluation_t* MovementEval_Current()
{
	return s_pSolving;
}

//-----------------------------------------------------------------------------
// Purpose: the game's dispatcher refreshes both speed caps after its early
//          preparation: keeps those fresh values unless the program used the
//          corresponding setter
//-----------------------------------------------------------------------------
void MovementEval_ApplyPreparedCaps(const uintp movement)
{
	MovementEvaluation_t* const pSample = s_pSolving;

	if (!pSample || pSample->movement != movement || pSample->capsApplied)
		return;

	pSample->capsApplied = true;
	float& flMaximum = reinterpret_cast<CMoveData*>(pSample->moveData)->m_flMaxSpeed;
	float& flClientMaximum = reinterpret_cast<CMoveData*>(pSample->moveData)->m_flClientMaxSpeed;

	if (pSample->maximumEdited || pSample->speedScale != 1.0f)
		flMaximum = (pSample->maximumEdited ? pSample->values.maxSpeed : flMaximum) * pSample->speedScale;

	if (pSample->clientMaximumEdited || pSample->speedScale != 1.0f)
		flClientMaximum = (pSample->clientMaximumEdited ? pSample->values.clientMaxSpeed : flClientMaximum) * pSample->speedScale;
}

//-----------------------------------------------------------------------------
// Purpose: services of the natives
//-----------------------------------------------------------------------------
bool Movement_TraceGeometry(MovementEvaluation_t& evaluation, const MoveVector_t& start, const MoveVector_t& end,
	const MoveVector_t& mins, const MoveVector_t& maxs, const uint32 nMask, const int nCollisionGroup, MovementRayResult_t& result)
{
	const MovementNative_t& native = Movement_Native(evaluation.domain);

	if (!native.Ready())
		return false;

	CGameTrace trace{};
	native.TraceHull(start, end, mins, maxs, nMask, evaluation.player, nCollisionGroup, &trace);

	result.end = Movement_ReadVector(trace.endpos);
	result.normal = Movement_ReadVector(trace.plane.normal);
	result.fraction = trace.fraction;
	result.allSolid = trace.allsolid;
	result.startSolid = trace.startsolid;
	result.hitSky = (trace.surface.flags & SURF_SKY) != 0;
	result.entity = Movement_NetworkHandle(Movement_NativeHandle(native, reinterpret_cast<uintp>(trace.m_pEnt)));

	const unsigned nSurface = (trace.dispFlags >> 4) & 1u;
	result.surface = result.fraction < 1.0f ? trace.surface.surfaceProps[nSurface] : -1;

	return Movement_IsFinite(result.end) && Movement_IsFinite(result.normal) && std::isfinite(result.fraction)
		&& result.fraction >= 0.0f && result.fraction <= 1.0f;
}

uintp Movement_ResolveEntity(const MovementEvaluation_t& evaluation, const uint32 nHandle)
{
	const MovementNative_t& native = Movement_Native(evaluation.domain);

	if (!native.Ready() || nHandle == MOVEMENT_INVALID_HANDLE || nHandle != Movement_NetworkHandle(nHandle))
		return 0;

	return native.ResolveEntity(nHandle);
}

bool Movement_ReadEntityOrigin(const MovementEvaluation_t& evaluation, const uint32 nHandle, MoveVector_t& origin)
{
	const uintp entity = Movement_ResolveEntity(evaluation, nHandle);

	if (!entity)
		return false;

	MoveVector_t value;

	if (!Movement_Native(evaluation.domain).ReadEntityOrigin(entity, value) || !Movement_IsFinite(value))
		return false;

	origin = value;
	return true;
}

bool Movement_SetWeaponLock(MovementEvaluation_t& evaluation, const bool bEnabled)
{
	return MovementWeaponLock_Apply(evaluation, bEnabled);
}

const char* Movement_ReadSurfaceName(const MovementDomain_t domain, const int nIndex)
{
	const MovementNative_t& native = Movement_Native(domain);
	return native.Ready() ? native.SurfaceName(nIndex) : nullptr;
}
