//=============================================================================//
//
// Purpose: The script API of the movement VM (API 3): program registration, the
//          Movement_* management natives, the Move_* accessors a running
//          program calls, and running a program in its VM. Natives are added to
//          the SERVER and CLIENT VM of every level (Script_AddRegisterCallback).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/shared/movement/movement_fingerprint.h"
#include "game/shared/movement/movement_checkpoints.h"
#include "game/shared/movement/movement_recovery.h"
#include "game/server/vscript_server_util.h"
#include "engine/modelloader.h"
#include "vscript/vscript.h"
#include "vscript/languages/squirrel_re/include/sqstring.h"

namespace
{
constexpr size_t LAST_ERROR_LENGTH = 256;
constexpr float MOVE_MAX_COMPONENT = 100000.0f;
constexpr float MOVE_MAX_COORDINATE = 1048576.0f;
constexpr float MOVE_MAX_HULL = 4096.0f;
constexpr uint32 MOVE_MASK_PLAYERSOLID = 0x0201400B;
constexpr uint32 MOVE_MASK_SOLID = 0x0200400B;
constexpr int MOVE_COLLISION_GROUP_PLAYER_MOVEMENT = 8;
constexpr int MOVE_COLLISION_GROUP_MAX = 32;

// The VM of one domain and what the movement code keeps for it.
struct MovementVm_t
{
	CSquirrelVM* owner = nullptr;
	std::array<MovementProgram_t, MOVEMENT_PROGRAMS> programs = {};
	bool prepared = false;
	char lastError[LAST_ERROR_LENGTH] = {};
};

MovementVm_t s_Vm[MOVEMENT_DOMAIN_COUNT];

// The evaluation, or the client input callback, that is running on this thread.
thread_local MovementEvaluation_t* s_pEvaluating = nullptr;

struct InputEvaluation_t
{
	uint32 command = 0, buttons = 0;
	bool failed = false;
};
thread_local InputEvaluation_t* s_pInput = nullptr;

inline MovementVm_t& DomainVm(const MovementDomain_t domain)
{
	return s_Vm[static_cast<size_t>(domain)];
}

inline SQCONTEXT DomainContext(const MovementDomain_t domain)
{
	return domain == MovementDomain_t::CLIENT ? SQCONTEXT::CLIENT : SQCONTEXT::SERVER;
}

inline eDLL_T DomainLogContext(const MovementDomain_t domain)
{
	return domain == MovementDomain_t::CLIENT ? eDLL_T::CLIENT : eDLL_T::SERVER;
}

inline bool OnVMThread(const MovementDomain_t domain)
{
	return Script_IsOnVMThread(DomainContext(domain));
}

//-----------------------------------------------------------------------------
// Purpose: the movement VM a squirrel VM belongs to, null for any other VM
//          (the UI VM). Coroutines share the shared state of their owner.
//          Never dereferences a cached owner unless it still equals the live
//          VM handle from Script_GetScriptHandle, preventing UAF across map
//          teardown or disconnect -> listen-server transitions.
//-----------------------------------------------------------------------------
MovementVm_t* OwningVm(HSQUIRRELVM v)
{
	if (!v || !_ss(v))
		return nullptr;

	const std::array<const void*, MOVEMENT_DOMAIN_COUNT> cachedOwners = {
		s_Vm[static_cast<size_t>(MovementDomain_t::CLIENT)].owner,
		s_Vm[static_cast<size_t>(MovementDomain_t::AUTHORITY)].owner
	};

	const int nDomain = MovementResolveOwningDomain(
		_ss(v),
		cachedOwners,
		[](const MovementDomain_t domain) -> const void*
		{
			return Script_GetScriptHandle(DomainContext(domain));
		},
		[](const void* const pLiveOwner) -> const void*
		{
			const CSquirrelVM* const pVm = static_cast<const CSquirrelVM*>(pLiveOwner);
			HSQUIRRELVM const pMainVm = pVm ? pVm->GetVM() : nullptr;
			return pMainVm ? _ss(pMainVm) : nullptr;
		});

	return nDomain >= 0 ? &s_Vm[static_cast<size_t>(nDomain)] : nullptr;
}

inline MovementDomain_t VmDomain(const MovementVm_t& vm)
{
	return &vm == &s_Vm[static_cast<size_t>(MovementDomain_t::CLIENT)] ? MovementDomain_t::CLIENT : MovementDomain_t::AUTHORITY;
}

//-----------------------------------------------------------------------------
// Purpose: reports an error from a native: fails the running evaluation, keeps
//          the text for Movement_GetLastError and throws it into the script
//-----------------------------------------------------------------------------
SQInteger MovementError(HSQUIRRELVM v, const char* const pszReason)
{
	if (s_pEvaluating)
		s_pEvaluating->failed = true;

	if (s_pInput)
		s_pInput->failed = true;

	if (MovementVm_t* const pVm = OwningVm(v))
		snprintf(pVm->lastError, sizeof(pVm->lastError), "%s", pszReason);

	return sq_throwerror(v, pszReason);
}

//-----------------------------------------------------------------------------
// Argument readers: the script's number is an integer or a float, never both
//-----------------------------------------------------------------------------
bool ReadInteger(HSQUIRRELVM v, const SQInteger idx, SQInteger& nValue)
{
	return sq_gettype(v, idx) == OT_INTEGER && SQ_SUCCEEDED(sq_getinteger(v, idx, &nValue));
}

bool ReadNumber(HSQUIRRELVM v, const SQInteger idx, float& flValue)
{
	const SQObjectType type = sq_gettype(v, idx);

	if (type == OT_FLOAT)
	{
		if (SQ_FAILED(sq_getfloat(v, idx, &flValue)))
			return false;
	}
	else if (type == OT_INTEGER)
	{
		SQInteger nValue = 0;

		if (SQ_FAILED(sq_getinteger(v, idx, &nValue)))
			return false;

		flValue = static_cast<float>(nValue);
	}
	else
	{
		return false;
	}

	return std::isfinite(flValue);
}

bool ReadBool(HSQUIRRELVM v, const SQInteger idx, bool& bValue)
{
	SQBool nValue = SQFalse;

	if (sq_gettype(v, idx) != OT_BOOL || SQ_FAILED(sq_getbool(v, idx, &nValue)))
		return false;

	bValue = nValue != SQFalse;
	return true;
}

bool ReadVector(HSQUIRRELVM v, const SQInteger idx, MoveVector_t& value, const float flMaximum)
{
	return ReadNumber(v, idx, value.x) && ReadNumber(v, idx + 1, value.y) && ReadNumber(v, idx + 2, value.z)
		&& std::fabs(value.x) <= flMaximum && std::fabs(value.y) <= flMaximum && std::fabs(value.z) <= flMaximum;
}

//-----------------------------------------------------------------------------
// Result pushers
//-----------------------------------------------------------------------------
inline SQInteger PushInteger(HSQUIRRELVM v, const int32 nValue)
{
	sq_pushinteger(v, nValue);
	return 1;
}

inline SQInteger PushNumber(HSQUIRRELVM v, const float flValue)
{
	sq_pushfloat(v, flValue);
	return 1;
}

inline SQInteger PushBool(HSQUIRRELVM v, const bool bValue)
{
	sq_pushbool(v, bValue ? SQTrue : SQFalse);
	return 1;
}

//-----------------------------------------------------------------------------
// The evaluation a native runs inside: only valid synchronously, in the VM of
// the evaluation's domain
//-----------------------------------------------------------------------------
MovementEvaluation_t* CurrentEvaluation(HSQUIRRELVM v)
{
	if (!s_pEvaluating || !v)
		return nullptr;

	const MovementDomain_t domain = s_pEvaluating->domain;
	const MovementVm_t& vm = DomainVm(domain);
	CSquirrelVM* const pLive = Script_GetScriptHandle(DomainContext(domain));
	return pLive && vm.owner == pLive && pLive->GetVM() == v && OnVMThread(domain) ? s_pEvaluating : nullptr;
}

#define MOVE_CONTEXT() MovementEvaluation_t* const sample = CurrentEvaluation(v); \
	if (!sample) return MovementError(v, "Movement access is only valid in a synchronous movement evaluation")

#define MOVE_INT_GETTER(NAME, VALUE) static SQInteger NAME(HSQUIRRELVM v) { MOVE_CONTEXT(); return PushInteger(v, static_cast<int32>(VALUE)); }
#define MOVE_FLOAT_GETTER(NAME, VALUE) static SQInteger NAME(HSQUIRRELVM v) { MOVE_CONTEXT(); return PushNumber(v, (VALUE)); }
#define MOVE_BOOL_GETTER(NAME, VALUE) static SQInteger NAME(HSQUIRRELVM v) { MOVE_CONTEXT(); return PushBool(v, (VALUE)); }

// The checkpoint only exists as a whole from MOVE_SETUP on; these read the
// values the native code supplied at the checkpoint that is running.
MOVE_INT_GETTER(MoveScript_GetPhase, sample->phase)
MOVE_INT_GETTER(MoveScript_GetCommandNumber, sample->command)
MOVE_INT_GETTER(MoveScript_GetTick, sample->tick)
MOVE_INT_GETTER(MoveScript_GetPlayerHandle, sample->playerHandle)
MOVE_INT_GETTER(MoveScript_GetButtons, sample->values.buttons)
MOVE_INT_GETTER(MoveScript_GetOldButtons, sample->values.oldButtons)
MOVE_INT_GETTER(MoveScript_GetFlags, sample->flags)
MOVE_INT_GETTER(MoveScript_GetMoveType, sample->moveType)
MOVE_INT_GETTER(MoveScript_GetCustomButtons, sample->customButtons)
MOVE_INT_GETTER(MoveScript_GetRemainingAirJumps, sample->values.remainingAirJumps)
MOVE_INT_GETTER(MoveScript_GetTraceEntityHandle, sample->trace.entity)
MOVE_FLOAT_GETTER(MoveScript_GetTime, sample->time)
MOVE_FLOAT_GETTER(MoveScript_GetFrameTime, sample->frameTime)
MOVE_FLOAT_GETTER(MoveScript_GetWorldGravity, sample->worldGravity)
MOVE_FLOAT_GETTER(MoveScript_GetForwardSpeed, sample->values.forwardSpeed)
MOVE_FLOAT_GETTER(MoveScript_GetSideSpeed, sample->values.sideSpeed)
MOVE_FLOAT_GETTER(MoveScript_GetUpSpeed, sample->values.upSpeed)
MOVE_FLOAT_GETTER(MoveScript_GetMaxSpeed, sample->values.maxSpeed)
MOVE_FLOAT_GETTER(MoveScript_GetClientMaxSpeed, sample->values.clientMaxSpeed)
MOVE_FLOAT_GETTER(MoveScript_GetJumpPower, sample->values.jumpPower)
MOVE_FLOAT_GETTER(MoveScript_GetTraceFraction, sample->trace.fraction)
MOVE_BOOL_GETTER(MoveScript_IsOnGround, sample->grounded)
MOVE_FLOAT_GETTER(MoveScript_GetSurfaceFriction, sample->checkpoint->surfaceFriction)
MOVE_FLOAT_GETTER(MoveScript_GetMoveScale, sample->checkpoint->moveScale)
MOVE_BOOL_GETTER(MoveScript_IsWorldUp, sample->checkpoint->worldUp)
MOVE_BOOL_GETTER(MoveScript_IsWaterJumping, sample->checkpoint->waterJumpTime != 0.0f)
MOVE_BOOL_GETTER(MoveScript_HasGroundNormal, sample->checkpoint->groundNormalKnown && (sample->phase != MOVE_PHASE_GROUND_PUBLISH || sample->checkpoint->groundCandidate))
MOVE_BOOL_GETTER(MoveScript_DidJump, sample->phase == MOVE_PHASE_JUMP_COMPLETE && sample->checkpoint->jumpSucceeded)
MOVE_BOOL_GETTER(MoveScript_GetDuckRequested, sample->phase == MOVE_PHASE_DUCK_REQUEST ? sample->checkpoint->duckRequested
	: ((sample->values.buttons & MOVEMENT_BUTTON_DUCK) != 0 || sample->checkpoint->crouchToggled))
MOVE_INT_GETTER(MoveScript_GetDuckState, sample->checkpoint->duckState)
MOVE_INT_GETTER(MoveScript_GetStance, sample->checkpoint->stance)
MOVE_INT_GETTER(MoveScript_GetWaterLevel, sample->checkpoint->waterLevel)
MOVE_INT_GETTER(MoveScript_GetTraceSurface, sample->trace.surface)
MOVE_INT_GETTER(MoveScript_GetGroundSurface, sample->checkpoint->groundSurface)
MOVE_BOOL_GETTER(MoveScript_IsAlive, sample->alive)
MOVE_BOOL_GETTER(MoveScript_IsTitan, sample->titan)
MOVE_BOOL_GETTER(MoveScript_IsWallRunning, sample->wallRunning)
MOVE_BOOL_GETTER(MoveScript_IsMantling, sample->traversing)
MOVE_BOOL_GETTER(MoveScript_IsZiplining, sample->ziplining)
MOVE_BOOL_GETTER(MoveScript_TraceStartedSolid, sample->trace.startSolid)
MOVE_BOOL_GETTER(MoveScript_TraceAllSolid, sample->trace.allSolid)
MOVE_BOOL_GETTER(MoveScript_TraceHitSky, sample->trace.hitSky)
#undef MOVE_INT_GETTER
#undef MOVE_FLOAT_GETTER
#undef MOVE_BOOL_GETTER

#define MOVE_VECTOR_GETTER(NAME, VALUE) static SQInteger NAME(HSQUIRRELVM v) { MOVE_CONTEXT(); SQInteger nAxis = 0; \
	if (!ReadInteger(v, 2, nAxis) || nAxis < 0 || nAxis > 2) return MovementError(v, "Movement axis must be MOVE_X, MOVE_Y, or MOVE_Z"); \
	return PushNumber(v, (VALUE).Component(static_cast<unsigned>(nAxis))); }
MOVE_VECTOR_GETTER(MoveScript_GetOrigin, sample->values.origin)
MOVE_VECTOR_GETTER(MoveScript_GetVelocity, sample->values.velocity)
MOVE_VECTOR_GETTER(MoveScript_GetViewAngles, sample->values.angles)
MOVE_VECTOR_GETTER(MoveScript_GetHullMins, sample->hullMin)
MOVE_VECTOR_GETTER(MoveScript_GetHullMaxs, sample->hullMax)
MOVE_VECTOR_GETTER(MoveScript_GetEyeOffset, sample->eyeOffset)
MOVE_VECTOR_GETTER(MoveScript_GetTraceEnd, sample->trace.end)
MOVE_VECTOR_GETTER(MoveScript_GetTraceNormal, sample->trace.normal)
MOVE_VECTOR_GETTER(MoveScript_GetWallNormal, sample->checkpoint->wallNormal)
MOVE_VECTOR_GETTER(MoveScript_GetViewForward, sample->checkpoint->viewForward)
MOVE_VECTOR_GETTER(MoveScript_GetInputDirection, sample->checkpoint->inputDirection)
#undef MOVE_VECTOR_GETTER

static SQInteger MoveScript_GetGroundNormal(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nAxis = 0;

	if (!sample->checkpoint->groundNormalKnown || (sample->phase == MOVE_PHASE_GROUND_PUBLISH && !sample->checkpoint->groundCandidate)
		|| !ReadInteger(v, 2, nAxis) || nAxis < 0 || nAxis > 2)
		return MovementError(v, "Ground normal requires a published native ground plane and axis 0..2");

	return PushNumber(v, sample->checkpoint->groundNormal.Component(static_cast<unsigned>(nAxis)));
}

//-----------------------------------------------------------------------------
// The player entity of the evaluation, as the script instance the game caches
// in the entity. Never runs the allocating lazy creation during prediction.
//-----------------------------------------------------------------------------
static SQInteger MoveScript_GetPlayer(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	const MovementNative_t& native = Movement_Native(sample->domain);
	const SQObject* const pInstance = sample->player ? static_cast<const SQObject*>(native.ScriptInstance(sample->player)) : nullptr;

	if (!pInstance || pInstance->_type != OT_INSTANCE)
		return MovementError(v, "The evaluated player has no native script entity");

	sq_pushobject(v, *pInstance);
	return 1;
}

static SQInteger MoveScript_IsEntityValid(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nHandle = 0;

	if (!ReadInteger(v, 2, nHandle))
		return MovementError(v, "Entity handle must be an integer");

	return PushBool(v, Movement_ResolveEntity(*sample, static_cast<uint32>(nHandle)) != 0);
}

static SQInteger MoveScript_GetEntityOrigin(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nHandle = 0, nAxis = 0;
	MoveVector_t origin;

	if (!ReadInteger(v, 2, nHandle) || !ReadInteger(v, 3, nAxis) || nAxis < 0 || nAxis > 2
		|| !Movement_ReadEntityOrigin(*sample, static_cast<uint32>(nHandle), origin))
		return MovementError(v, "Entity origin requires a currently valid handle and MOVE_X, MOVE_Y, or MOVE_Z");

	return PushNumber(v, origin.Component(static_cast<unsigned>(nAxis)));
}

//-----------------------------------------------------------------------------
// Writers: what a program may change, and in which phase
//-----------------------------------------------------------------------------
static SQInteger MoveScript_SetButtons(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nValue = 0;

	if (sample->phase != MOVE_PHASE_SETUP || !ReadInteger(v, 2, nValue))
		return MovementError(v, "Buttons require an integer during MOVE_SETUP");

	sample->values.buttons = static_cast<uint32>(nValue);
	return 0;
}

static SQInteger MoveScript_SetOldButtons(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nValue = 0;

	if (sample->phase != MOVE_PHASE_SETUP || !ReadInteger(v, 2, nValue))
		return MovementError(v, "Old buttons require an integer during MOVE_SETUP");

	sample->values.oldButtons = static_cast<uint32>(nValue);
	return 0;
}

#define MOVE_NUMBER_SETTER(NAME, FIELD, LOW, HIGH, SETUP) static SQInteger NAME(HSQUIRRELVM v) { MOVE_CONTEXT(); float flValue = 0.0f; \
	if (((SETUP) && sample->phase != MOVE_PHASE_SETUP) || !ReadNumber(v, 2, flValue) || flValue < (LOW) || flValue > (HIGH)) \
		return MovementError(v, "Movement value is out of range or not writable in this phase"); \
	sample->FIELD = flValue; return 0; }
MOVE_NUMBER_SETTER(MoveScript_SetForwardSpeed, values.forwardSpeed, -MOVE_MAX_COMPONENT, MOVE_MAX_COMPONENT, true)
MOVE_NUMBER_SETTER(MoveScript_SetSideSpeed, values.sideSpeed, -MOVE_MAX_COMPONENT, MOVE_MAX_COMPONENT, true)
MOVE_NUMBER_SETTER(MoveScript_SetUpSpeed, values.upSpeed, -MOVE_MAX_COMPONENT, MOVE_MAX_COMPONENT, true)
MOVE_NUMBER_SETTER(MoveScript_SetSpeedScale, speedScale, 0.0f, 16.0f, true)
MOVE_NUMBER_SETTER(MoveScript_SetFrictionScale, frictionScale, 0.0f, 1.0f, true)
MOVE_NUMBER_SETTER(MoveScript_SetJumpPower, values.jumpPower, 0.0f, 100.0f, false)
#undef MOVE_NUMBER_SETTER

static SQInteger MoveScript_SetMaxSpeed(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	float flValue = 0.0f;

	if (sample->phase != MOVE_PHASE_SETUP || !ReadNumber(v, 2, flValue) || flValue < 0.0f || flValue > MOVE_MAX_COMPONENT)
		return MovementError(v, "Maximum speed requires MOVE_SETUP and a finite value in 0..100000");

	sample->values.maxSpeed = flValue;
	sample->maximumEdited = true;
	return 0;
}

static SQInteger MoveScript_SetClientMaxSpeed(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	float flValue = 0.0f;

	if (sample->phase != MOVE_PHASE_SETUP || !ReadNumber(v, 2, flValue) || flValue < 0.0f || flValue > MOVE_MAX_COMPONENT)
		return MovementError(v, "Client maximum speed requires MOVE_SETUP and a finite value in 0..100000");

	sample->values.clientMaxSpeed = flValue;
	sample->clientMaximumEdited = true;
	return 0;
}

static SQInteger MoveScript_SetRemainingAirJumps(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nValue = 0;

	if (!ReadInteger(v, 2, nValue) || nValue < 0 || nValue > 16)
		return MovementError(v, "Remaining air jumps must be an integer from 0 through 16");

	sample->values.remainingAirJumps = nValue;
	return 0;
}

static SQInteger MoveScript_SetVelocity(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	MoveVector_t value;

	if (!ReadVector(v, 2, value, MOVE_MAX_COMPONENT))
		return MovementError(v, "Velocity requires three finite components within +/-100000");

	sample->values.velocity = value;
	return 0;
}

static SQInteger MoveScript_SetOrigin(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	MoveVector_t value;
	MovementRayResult_t contact;

	if (!ReadVector(v, 2, value, MOVE_MAX_COORDINATE))
		return MovementError(v, "Origin requires three finite world coordinates");

	// MASK_PLAYERSOLID: the existing movement collision class remains native.
	if (!Movement_TraceGeometry(*sample, sample->values.origin, value, sample->hullMin, sample->hullMax,
		MOVE_MASK_PLAYERSOLID, MOVE_COLLISION_GROUP_PLAYER_MOVEMENT, contact))
		return MovementError(v, "Movement origin sweep failed");

	sample->trace = contact;

	if (!contact.startSolid && !contact.allSolid)
		sample->values.origin = contact.end;

	return PushBool(v, !contact.startSolid && !contact.allSolid && contact.fraction == 1.0f);
}

static SQInteger MoveScript_TraceHull(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	MoveVector_t start, end, mins, maxs;
	SQInteger nMask = 0, nGroup = 0;
	const SQInteger nCount = sq_gettop(v);

	if (nCount < 14 || nCount > 15 || (nCount == 15 && (!ReadInteger(v, 15, nGroup) || nGroup < 0 || nGroup > MOVE_COLLISION_GROUP_MAX)))
		return MovementError(v, "TraceHull accepts thirteen values and an optional collision group in 0..32");

	if (!ReadVector(v, 2, start, MOVE_MAX_COORDINATE) || !ReadVector(v, 5, end, MOVE_MAX_COORDINATE)
		|| !ReadVector(v, 8, mins, MOVE_MAX_HULL) || !ReadVector(v, 11, maxs, MOVE_MAX_HULL)
		|| !ReadInteger(v, 14, nMask)
		|| mins.x > maxs.x || mins.y > maxs.y || mins.z > maxs.z || mins.x != mins.y || maxs.x != maxs.y)
		return MovementError(v, "TraceHull requires finite endpoints, ordered square XY hull bounds, and an integer mask");

	if (!Movement_TraceGeometry(*sample, start, end, mins, maxs, static_cast<uint32>(nMask), static_cast<int>(nGroup), sample->trace))
		return MovementError(v, "Movement trace failed");

	return 0;
}

//-----------------------------------------------------------------------------
// Checkpoint values and controls
//-----------------------------------------------------------------------------
enum CheckpointValue_t { VALUE_WISH_SPEED, VALUE_NATIVE_DECELERATION, VALUE_JUMP_HEIGHT, VALUE_GRAVITY };

static SQInteger ReadCheckpointValue(HSQUIRRELVM v, const CheckpointValue_t kind)
{
	MOVE_CONTEXT();
	const MovementCheckpointContext_t& context = *sample->checkpoint;

	if (kind == VALUE_WISH_SPEED && (sample->phase != MOVE_PHASE_FRICTION || !context.wishKnown))
		return MovementError(v, "Wish speed requires MOVE_FRICTION");

	if (kind == VALUE_NATIVE_DECELERATION && (sample->phase != MOVE_PHASE_FRICTION || !context.nativeDecelerationKnown))
		return MovementError(v, "Native deceleration requires MOVE_FRICTION");

	if (kind == VALUE_JUMP_HEIGHT && sample->phase != MOVE_PHASE_JUMP_HEIGHT)
		return MovementError(v, "Selected jump height requires MOVE_JUMP");

	if (kind == VALUE_GRAVITY && sample->phase != MOVE_PHASE_START_GRAVITY && sample->phase != MOVE_PHASE_FINISH_GRAVITY)
		return MovementError(v, "Gravity contribution requires a native gravity checkpoint");

	return PushNumber(v, kind == VALUE_WISH_SPEED ? context.wishSpeed : kind == VALUE_NATIVE_DECELERATION ? context.nativeDeceleration
		: kind == VALUE_JUMP_HEIGHT ? context.selectedJumpHeight : context.gravityContribution);
}

static SQInteger MoveScript_GetWishSpeed(HSQUIRRELVM v) { return ReadCheckpointValue(v, VALUE_WISH_SPEED); }
static SQInteger MoveScript_GetNativeDeceleration(HSQUIRRELVM v) { return ReadCheckpointValue(v, VALUE_NATIVE_DECELERATION); }
static SQInteger MoveScript_GetSelectedJumpHeight(HSQUIRRELVM v) { return ReadCheckpointValue(v, VALUE_JUMP_HEIGHT); }
static SQInteger MoveScript_GetGravityContribution(HSQUIRRELVM v) { return ReadCheckpointValue(v, VALUE_GRAVITY); }

static SQInteger ReadFrictionVector(HSQUIRRELVM v, const bool bOutput)
{
	MOVE_CONTEXT();
	SQInteger nAxis = 0;

	if (sample->phase != MOVE_PHASE_FRICTION || !sample->checkpoint->wishKnown || !ReadInteger(v, 2, nAxis) || nAxis < 0 || nAxis > 2)
		return MovementError(v, "Friction vectors require MOVE_FRICTION and axis 0..2");

	return PushNumber(v, (bOutput ? sample->checkpoint->outputWishVelocity : sample->checkpoint->wishDirection).Component(static_cast<unsigned>(nAxis)));
}

static SQInteger MoveScript_GetWishDirection(HSQUIRRELVM v) { return ReadFrictionVector(v, false); }
static SQInteger MoveScript_GetOutputWishVelocity(HSQUIRRELVM v) { return ReadFrictionVector(v, true); }

static SQInteger MoveScript_SetOutputWishVelocity(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	MoveVector_t value;

	if (sample->phase != MOVE_PHASE_FRICTION || !ReadVector(v, 2, value, MOVE_MAX_COMPONENT))
		return MovementError(v, "Output wish velocity requires MOVE_FRICTION and three finite components within +/-100000");

	sample->checkpoint->outputWishVelocity = value;
	return 0;
}

enum NativeScalar_t { SCALAR_ACCELERATION, SCALAR_DECELERATION, SCALAR_MOVE_SCALE, SCALAR_JUMP_HEIGHT };

static SQInteger WriteNativeScalar(HSQUIRRELVM v, const NativeScalar_t kind)
{
	MOVE_CONTEXT();
	float flValue = 0.0f;

	if (!ReadNumber(v, 2, flValue) || flValue < 0.0f || flValue > (kind == SCALAR_MOVE_SCALE ? 16.0f : MOVE_MAX_COMPONENT))
		return MovementError(v, "Native movement scalar is outside its finite range");

	if (kind == SCALAR_ACCELERATION)
	{
		sample->overrides->acceleration = flValue;
		sample->overrides->accelerationSet = true;
	}
	else if (kind == SCALAR_DECELERATION)
	{
		sample->overrides->deceleration = flValue;
		sample->overrides->decelerationSet = true;
	}
	else if (kind == SCALAR_MOVE_SCALE)
	{
		sample->overrides->moveScale = flValue;
	}
	else
	{
		if (sample->phase != MOVE_PHASE_JUMP_HEIGHT)
			return MovementError(v, "Jump height is writable only during MOVE_JUMP");

		sample->checkpoint->selectedJumpHeight = flValue;
	}

	return 0;
}

static SQInteger MoveScript_SetAcceleration(HSQUIRRELVM v) { return WriteNativeScalar(v, SCALAR_ACCELERATION); }
static SQInteger MoveScript_SetDeceleration(HSQUIRRELVM v) { return WriteNativeScalar(v, SCALAR_DECELERATION); }
static SQInteger MoveScript_SetMoveScale(HSQUIRRELVM v) { return WriteNativeScalar(v, SCALAR_MOVE_SCALE); }
static SQInteger MoveScript_SetSelectedJumpHeight(HSQUIRRELVM v) { return WriteNativeScalar(v, SCALAR_JUMP_HEIGHT); }
static SQInteger MoveScript_ClearAcceleration(HSQUIRRELVM v) { MOVE_CONTEXT(); sample->overrides->accelerationSet = false; return 0; }
static SQInteger MoveScript_ClearDeceleration(HSQUIRRELVM v) { MOVE_CONTEXT(); sample->overrides->decelerationSet = false; return 0; }

static SQInteger MoveScript_SetDuckDuration(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nDuration = 0;

	if (!ReadInteger(v, 2, nDuration) || nDuration < 1 || nDuration > MOVEMENT_MAX_DUCK_MILLISECONDS)
		return MovementError(v, "Duck duration must be an integer in 1..1023 milliseconds");

	sample->overrides->duckMilliseconds = nDuration;
	return 0;
}

enum NativeSwitch_t { SWITCH_REPLACE_FRICTION, SWITCH_DUCK_RETENTION, SWITCH_CROUCH_JUMP, SWITCH_SPRINT_ALLOWED };

static SQInteger WriteNativeSwitch(HSQUIRRELVM v, const NativeSwitch_t kind)
{
	MOVE_CONTEXT();
	bool bValue = false;

	if (!ReadBool(v, 2, bValue))
		return MovementError(v, "Native movement switch requires a bool");

	if (kind == SWITCH_REPLACE_FRICTION)
	{
		if (sample->phase != MOVE_PHASE_FRICTION)
			return MovementError(v, "Friction replacement requires MOVE_FRICTION");

		sample->replaceFriction = bValue;
	}
	else if (kind == SWITCH_DUCK_RETENTION)
	{
		sample->overrides->retainDuck = bValue;
	}
	else if (kind == SWITCH_CROUCH_JUMP)
	{
		sample->overrides->allowToggleJump = bValue;
	}
	else
	{
		sample->overrides->sprintAllowed = bValue;
	}

	return 0;
}

static SQInteger MoveScript_ReplaceFriction(HSQUIRRELVM v) { return WriteNativeSwitch(v, SWITCH_REPLACE_FRICTION); }
static SQInteger MoveScript_SetDuckRetention(HSQUIRRELVM v) { return WriteNativeSwitch(v, SWITCH_DUCK_RETENTION); }
static SQInteger MoveScript_SetCrouchJumpEnabled(HSQUIRRELVM v) { return WriteNativeSwitch(v, SWITCH_CROUCH_JUMP); }
static SQInteger MoveScript_SetSprintAllowed(HSQUIRRELVM v) { return WriteNativeSwitch(v, SWITCH_SPRINT_ALLOWED); }

static SQInteger MoveScript_SetCheckpointMask(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nMask = 0;

	if (sample->phase != MOVE_PHASE_SETUP || !ReadInteger(v, 2, nMask) || nMask < 0 || nMask > 255)
		return MovementError(v, "Checkpoint mask requires MOVE_SETUP and integer bits 0..255");

	sample->overrides->checkpointMask = static_cast<uint32>(nMask);
	return 0;
}

static SQInteger MoveScript_SetWeaponLock(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	bool bEnabled = false;

	if (sample->phase != MOVE_PHASE_SIMULATE || !ReadBool(v, 2, bEnabled))
		return MovementError(v, "Move_SetWeaponLock requires MOVE_SIMULATE and a bool");

	return PushBool(v, Movement_SetWeaponLock(*sample, bEnabled));
}

//-----------------------------------------------------------------------------
// The program's state slots, and the math that must give the same result on
// both peers
//-----------------------------------------------------------------------------
inline bool ValidStateSlot(const MovementEvaluation_t& sample, const SQInteger nSlot)
{
	return nSlot >= 0 && static_cast<unsigned>(nSlot) < sample.program->slots;
}

static SQInteger MoveScript_GetFloatState(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nSlot = 0;

	if (!ReadInteger(v, 2, nSlot) || !ValidStateSlot(*sample, nSlot))
		return MovementError(v, "Movement state slot is outside the registered script range");

	float flValue;
	memcpy(&flValue, &sample->state[nSlot], sizeof(flValue));

	if (!std::isfinite(flValue))
		return MovementError(v, "This state slot does not contain a finite float");

	return PushNumber(v, flValue);
}

static SQInteger MoveScript_GetIntState(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nSlot = 0;

	if (!ReadInteger(v, 2, nSlot) || !ValidStateSlot(*sample, nSlot))
		return MovementError(v, "Movement state slot is outside the registered script range");

	return PushInteger(v, static_cast<int32>(sample->state[nSlot]));
}

static SQInteger MoveScript_SetFloatState(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nSlot = 0;
	float flValue = 0.0f;

	if (!ReadInteger(v, 2, nSlot) || !ValidStateSlot(*sample, nSlot) || !ReadNumber(v, 3, flValue))
		return MovementError(v, "Float state requires a registered slot and finite number");

	memcpy(&sample->state[nSlot], &flValue, sizeof(flValue));
	return 0;
}

static SQInteger MoveScript_SetIntState(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nSlot = 0, nValue = 0;

	if (!ReadInteger(v, 2, nSlot) || !ValidStateSlot(*sample, nSlot) || !ReadInteger(v, 3, nValue))
		return MovementError(v, "Integer state requires a registered slot and integer");

	sample->state[nSlot] = static_cast<uint32>(nValue);
	return 0;
}

enum MoveMath_t { MATH_SQRT, MATH_SIN, MATH_COS, MATH_ATAN2, MATH_POW, MATH_ABS, MATH_MIN, MATH_MAX };

static SQInteger MoveScript_Math(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nOperation = 0;
	float flA = 0.0f, flB = 0.0f, flValue = 0.0f;

	if (!ReadInteger(v, 2, nOperation) || !ReadNumber(v, 3, flA) || !ReadNumber(v, 4, flB))
		return MovementError(v, "Movement math requires an operation and two finite numbers");

	switch (nOperation)
	{
	case MATH_SQRT: flValue = std::sqrt(flA); break;
	case MATH_SIN: flValue = std::sin(flA); break;
	case MATH_COS: flValue = std::cos(flA); break;
	case MATH_ATAN2: flValue = std::atan2(flA, flB); break;
	case MATH_POW: flValue = std::pow(flA, flB); break;
	case MATH_ABS: flValue = std::fabs(flA); break;
	case MATH_MIN: flValue = (std::min)(flA, flB); break;
	case MATH_MAX: flValue = (std::max)(flA, flB); break;
	default: return MovementError(v, "Unknown movement math operation");
	}

	if (!std::isfinite(flValue))
		return MovementError(v, "Movement math produced a non-finite result");

	return PushNumber(v, flValue);
}

static SQInteger MoveScript_EmitEvent(HSQUIRRELVM v)
{
	MOVE_CONTEXT();
	SQInteger nEvent = 0;
	MoveVector_t value;

	if (!ReadInteger(v, 2, nEvent) || nEvent < 0 || nEvent >= static_cast<SQInteger>(MOVEMENT_EVENTS) || !ReadVector(v, 3, value, MOVE_MAX_COORDINATE))
		return MovementError(v, "Movement events require ID 0..31 and three finite payload values");

	sample->eventMask |= 1u << nEvent;
	sample->events[nEvent] = value;
	return 0;
}
#undef MOVE_CONTEXT

//-----------------------------------------------------------------------------
// Programs
//-----------------------------------------------------------------------------
bool ValidProgramName(const char* const pszName)
{
	const size_t nLength = pszName ? strlen(pszName) : 0;

	if (!nLength || nLength > MOVEMENT_NAME_LENGTH)
		return false;

	for (const char* p = pszName; *p; ++p)
	{
		const char c = *p;

		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-'))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: native movement cannot suspend: refuses source that yields, starts
//          threads or waits. Ordinary globals and helpers stay available, but
//          their side effects and mutable state are not restored during replay.
//-----------------------------------------------------------------------------
bool SynchronousSource(const char* pszSource)
{
	static constexpr std::string_view s_Prohibited[] = { "yield", "thread", "wait", "waitthread", "waittill" };

	const auto isIdentifier = [](const char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
	};

	for (const char* p = pszSource; *p;)
	{
		if (p[0] == '/' && p[1] == '/')
		{
			while (*p && *p != '\n')
				++p;

			continue;
		}

		if (p[0] == '/' && p[1] == '*')
		{
			p += 2;

			while (*p && !(p[0] == '*' && p[1] == '/'))
				++p;

			if (*p)
				p += 2;

			continue;
		}

		if (*p == '"' || *p == '\'')
		{
			const char quote = *p++;

			while (*p && *p != quote)
			{
				if (*p == '\\' && p[1])
					++p;

				++p;
			}

			if (*p)
				++p;

			continue;
		}

		if (isIdentifier(*p))
		{
			const char* const pBegin = p++;

			while (isIdentifier(*p))
				++p;

			const std::string_view token(pBegin, p - pBegin);

			for (const std::string_view& denied : s_Prohibited)
			{
				if (token == denied)
					return false;
			}
		}
		else
		{
			++p;
		}
	}

	return true;
}

// The text of the error the VM keeps for the last failed call or compile.
const char* VmLastError(HSQUIRRELVM v)
{
	const SQObjectPtr& error = v->_lasterror;
	return error._type == OT_STRING && error._unVal.pString ? _stringval(error) : "script execution failed";
}

void LogVmFailure(MovementVm_t& vm, const MovementDomain_t domain, const char* const pszOperation, const char* const pszName, HSQUIRRELVM v)
{
	snprintf(vm.lastError, sizeof(vm.lastError), "%s", VmLastError(v));
	Warning(DomainLogContext(domain), "Movement: %s '%s': %.200s\n", pszOperation, pszName, vm.lastError);
}

// Compiles the program and stores it in the root table under its registry key.
bool PutProgramChunk(HSQUIRRELVM v, const char* const pszKey, const char* const pszSource)
{
	const SQInteger nTop = sq_gettop(v);

	sq_pushroottable(v);
	sq_pushstring(v, pszKey, -1);

	bool bOk = SQ_SUCCEEDED(sq_compilebuffer(v, pszSource, static_cast<SQInteger>(strlen(pszSource)), pszKey, SQFalse));

	if (bOk)
		bOk = SQ_SUCCEEDED(sq_newslot(v, -3, SQFalse));

	sq_settop(v, nTop);
	return bOk;
}

// Pushes a root table function by name; false when it does not exist.
bool PushRootValue(HSQUIRRELVM v, const char* const pszKey)
{
	sq_pushroottable(v);
	sq_pushstring(v, pszKey, -1);
	return SQ_SUCCEEDED(sq_get(v, -2));
}

//-----------------------------------------------------------------------------
// Movement_Register( name, source, slots, presentationName )
//-----------------------------------------------------------------------------
static SQInteger Script_MovementRegister(HSQUIRRELVM v)
{
	MovementVm_t* const pVm = OwningVm(v);

	if (!pVm || !pVm->prepared || s_pEvaluating || !OnVMThread(VmDomain(*pVm)))
		return MovementError(v, "Movement registration requires the live owning VM thread outside prediction");

	const MovementDomain_t domain = VmDomain(*pVm);
	const char *pszName = nullptr, *pszSource = nullptr, *pszPresentation = nullptr;
	SQInteger nSlots = 0;

	if (SQ_FAILED(sq_getstring(v, 2, &pszName)) || !ValidProgramName(pszName)
		|| static_cast<size_t>(sq_getsize(v, 2)) != strlen(pszName)
		|| SQ_FAILED(sq_getstring(v, 3, &pszSource)) || !pszSource || !*pszSource || strlen(pszSource) > MOVEMENT_SOURCE_LIMIT
		|| static_cast<size_t>(sq_getsize(v, 3)) != strlen(pszSource)
		|| !ReadInteger(v, 4, nSlots) || nSlots < 0 || nSlots > static_cast<SQInteger>(MOVEMENT_SLOTS)
		|| SQ_FAILED(sq_getstring(v, 5, &pszPresentation)) || !pszPresentation || strlen(pszPresentation) > MOVEMENT_PRESENTATION_LENGTH
		|| static_cast<size_t>(sq_getsize(v, 5)) != strlen(pszPresentation))
		return MovementError(v, "Movement_Register(name[1..32], source[1..65536], slots[0..64], presentationName[0..64])");

	// CRLF and LF checkouts of one program must be one program: normalize before validating, fingerprinting and compiling.
	const std::string normalized = Movement_NormalizeSource(pszSource);

	if (!SynchronousSource(normalized.c_str()))
		return MovementError(v, "Movement source must be synchronous; yielding, threads and waits are not supported");

	MovementProgram_t candidate;

	if (!Movement_FingerprintSource(pszName, normalized.c_str(), static_cast<unsigned>(nSlots), candidate.fingerprint))
		return MovementError(v, "Cannot fingerprint movement source");

	for (const MovementProgram_t& existing : pVm->programs)
	{
		if (existing.registered && strcmp(existing.name, pszName) == 0)
		{
			if (strcmp(existing.fingerprint, candidate.fingerprint) || strcmp(existing.presentation, pszPresentation))
				return MovementError(v, "A movement program cannot be replaced during a VM lifetime");

			return 0;
		}
	}

	unsigned nIndex = 0;

	while (nIndex < pVm->programs.size() && pVm->programs[nIndex].registered)
		++nIndex;

	if (nIndex == pVm->programs.size())
		return MovementError(v, "Movement program capacity (16) exhausted");

	snprintf(candidate.registryKey, sizeof(candidate.registryKey), "__delta_movement_program_%u", nIndex);
	strcpy_s(candidate.name, pszName);
	strcpy_s(candidate.presentation, pszPresentation);
	candidate.slots = static_cast<unsigned>(nSlots);

	if (!PutProgramChunk(v, candidate.registryKey, normalized.c_str()))
	{
		LogVmFailure(*pVm, domain, "compilation failed", pszName, v);
		return sq_throwerror(v, pVm->lastError);
	}

	candidate.registered = true;
	pVm->programs[nIndex] = candidate;
	return 0;
}

//-----------------------------------------------------------------------------
// Management natives (SERVER)
//-----------------------------------------------------------------------------
static bool OwningAuthorityVm(HSQUIRRELVM v, MovementVm_t*& pVm)
{
	pVm = OwningVm(v);
	return pVm && VmDomain(*pVm) == MovementDomain_t::AUTHORITY && !s_pEvaluating && OnVMThread(MovementDomain_t::AUTHORITY);
}

static SQInteger Script_MovementEnable(HSQUIRRELVM v)
{
	MovementVm_t* pVm = nullptr;
	const char* pszName = nullptr;

	if (!OwningAuthorityVm(v, pVm) || SQ_FAILED(sq_getstring(v, 3, &pszName)))
		return MovementError(v, "Movement_Enable requires SERVER VM, player, and registered program name");

	const MovementProgram_t* const pProgram = Movement_FindProgram(MovementDomain_t::AUTHORITY, pszName);
	const uintp player = reinterpret_cast<uintp>(Script_GetServerEntity(v, 2));

	if (!pProgram)
		return MovementError(v, "Movement_Enable: program is not registered in SERVER");

	if (!Movement_DomainReady(MovementDomain_t::AUTHORITY))
		return MovementError(v, "Movement_Enable: native movement hooks are unavailable");

	if (!player)
		return MovementError(v, "Movement_Enable: argument is not a native player entity");

	if (!Movement_EnableForPlayer(player, *pProgram))
		return MovementError(v, "Movement_Enable: snapshot transport, player identity, or session allocation unavailable");

	pVm->lastError[0] = '\0';
	return 0;
}

static SQInteger Script_MovementDisable(HSQUIRRELVM v)
{
	MovementVm_t* pVm = nullptr;

	if (!OwningAuthorityVm(v, pVm))
		return MovementError(v, "Movement_Disable requires the owning SERVER VM outside prediction");

	const uintp player = reinterpret_cast<uintp>(Script_GetServerEntity(v, 2));

	if (!player || !Movement_DisableForPlayer(player))
		return MovementError(v, "Movement_Disable requires a native player");

	return 0;
}

static SQInteger Script_MovementGetApiVersion(HSQUIRRELVM v)
{
	return PushInteger(v, MOVEMENT_API_VERSION);
}

static SQInteger Script_MovementIsAvailable(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	return PushBool(v, pVm && pVm->prepared && Movement_DomainReady(VmDomain(*pVm)));
}

static SQInteger Script_MovementGetLastError(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	sq_pushstring(v, pVm ? pVm->lastError : "", -1);
	return 1;
}

static SQInteger Script_MovementIsEnabled(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	const char* pszName = nullptr;

	if (!pVm || VmDomain(*pVm) != MovementDomain_t::AUTHORITY || SQ_FAILED(sq_getstring(v, 3, &pszName)))
		return MovementError(v, "Movement_IsEnabled requires SERVER, player, and program name");

	return PushBool(v, Movement_IsEnabledForPlayer(reinterpret_cast<uintp>(Script_GetServerEntity(v, 2)), pszName));
}

// True when the map is one of the converted Titanfall 2 or Apex maps.
static SQInteger Script_MovementIsR2PortMap(HSQUIRRELVM v)
{
	const char* pszName = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszName)) || !pszName)
		return MovementError(v, "Movement_IsR2PortMap requires a map name");

	return PushBool(v, CModelLoader::IsConvertedMap(pszName));
}

enum AuthorityValue_t { AUTHORITY_AVAILABLE, AUTHORITY_INT, AUTHORITY_FLOAT, AUTHORITY_COMMAND, AUTHORITY_SESSION, AUTHORITY_TIME };

static SQInteger ReadAuthorityValue(HSQUIRRELVM v, const AuthorityValue_t kind)
{
	MovementVm_t* pVm = nullptr;
	const char* pszName = nullptr;
	SQInteger nIndex = -1;

	if (!OwningAuthorityVm(v, pVm) || s_pInput || SQ_FAILED(sq_getstring(v, 3, &pszName))
		|| ((kind == AUTHORITY_INT || kind == AUTHORITY_FLOAT) && !ReadInteger(v, 4, nIndex)))
		return MovementError(v, "Authority state requires SERVER outside prediction, player, program name, and a valid slot");

	uint32 nWord = 0, nCommand = 0, nSession = 0;
	float flTime = 0.0f;
	const bool bAvailable = Movement_ReadAuthorityState(reinterpret_cast<uintp>(Script_GetServerEntity(v, 2)), pszName, nIndex, nWord, nCommand, nSession, flTime);

	if (kind == AUTHORITY_AVAILABLE)
		return PushBool(v, bAvailable);

	if (!bAvailable)
		return MovementError(v, "No published authoritative movement state for this player/program/slot");

	if (kind == AUTHORITY_INT)
		return PushInteger(v, static_cast<int32>(nWord));

	if (kind == AUTHORITY_COMMAND)
		return PushInteger(v, nCommand);

	if (kind == AUTHORITY_SESSION)
		return PushInteger(v, nSession);

	if (kind == AUTHORITY_TIME)
		return PushNumber(v, flTime);

	float flValue;
	memcpy(&flValue, &nWord, sizeof(flValue));

	if (!std::isfinite(flValue))
		return MovementError(v, "Authority state slot is not a finite float");

	return PushNumber(v, flValue);
}

static SQInteger Script_MovementHasPlayerState(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_AVAILABLE); }
static SQInteger Script_MovementGetPlayerStateInt(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_INT); }
static SQInteger Script_MovementGetPlayerStateFloat(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_FLOAT); }
static SQInteger Script_MovementGetPlayerStateCommand(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_COMMAND); }
static SQInteger Script_MovementGetPlayerStateSession(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_SESSION); }
static SQInteger Script_MovementGetPlayerStateTime(HSQUIRRELVM v) { return ReadAuthorityValue(v, AUTHORITY_TIME); }

static SQInteger Script_MovementGetSurfaceName(HSQUIRRELVM v)
{
	MovementVm_t* const pVm = OwningVm(v);
	SQInteger nIndex = 0;

	if (!pVm || s_pEvaluating || s_pInput || !OnVMThread(VmDomain(*pVm)) || !ReadInteger(v, 2, nIndex))
		return MovementError(v, "Movement_GetSurfaceName requires an owning VM outside movement/input callbacks and an int index");

	const char* const pszName = Movement_ReadSurfaceName(VmDomain(*pVm), static_cast<int>(nIndex));

	if (!pszName)
		return MovementError(v, "Movement surface registry or index unavailable");

	sq_pushstring(v, pszName, -1);
	return 1;
}

//-----------------------------------------------------------------------------
// Client presentation natives: the committed state of a program, the view and
// the animation overrides, and the command input callback
//-----------------------------------------------------------------------------
static const MovementPresentation_t* PresentationForVm(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	const char* pszName = nullptr;

	if (!pVm || VmDomain(*pVm) != MovementDomain_t::CLIENT || s_pEvaluating || s_pInput
		|| !OnVMThread(MovementDomain_t::CLIENT) || SQ_FAILED(sq_getstring(v, 2, &pszName)))
		return nullptr;

	const MovementPresentation_t* const pSnapshot = Movement_ReadPresentation();
	return pSnapshot && strcmp(pSnapshot->program->name, pszName) == 0 ? pSnapshot : nullptr;
}

static SQInteger Script_MovementHasPresentation(HSQUIRRELVM v)
{
	return PushBool(v, PresentationForVm(v) != nullptr);
}

static SQInteger ReadPresentationState(HSQUIRRELVM v, const bool bAsFloat)
{
	const MovementPresentation_t* const pSnapshot = PresentationForVm(v);
	SQInteger nIndex = 0;

	if (!pSnapshot)
		return MovementError(v, "No committed client presentation for this movement program");

	if (!ReadInteger(v, 3, nIndex) || nIndex < 0 || nIndex >= static_cast<SQInteger>(pSnapshot->program->slots))
		return MovementError(v, "Presentation state slot is outside this program's declared slots");

	const uint32 nWord = pSnapshot->state[static_cast<unsigned>(nIndex)];

	if (!bAsFloat)
		return PushInteger(v, static_cast<int32>(nWord));

	float flValue;
	memcpy(&flValue, &nWord, sizeof(flValue));

	if (!std::isfinite(flValue))
		return MovementError(v, "Presentation slot is not a finite float");

	return PushNumber(v, flValue);
}

static SQInteger Script_MovementGetPresentationInt(HSQUIRRELVM v) { return ReadPresentationState(v, false); }
static SQInteger Script_MovementGetPresentationFloat(HSQUIRRELVM v) { return ReadPresentationState(v, true); }

static SQInteger Script_MovementGetPresentationCommand(HSQUIRRELVM v)
{
	const MovementPresentation_t* const pSnapshot = PresentationForVm(v);

	if (!pSnapshot)
		return MovementError(v, "No committed client presentation for this movement program");

	return PushInteger(v, pSnapshot->command);
}

static SQInteger Script_MovementGetPresentationSession(HSQUIRRELVM v)
{
	const MovementPresentation_t* const pSnapshot = PresentationForVm(v);

	if (!pSnapshot)
		return MovementError(v, "No committed client presentation for this movement program");

	return PushInteger(v, pSnapshot->session);
}

static SQInteger Script_MovementGetPresentationTime(HSQUIRRELVM v)
{
	const MovementPresentation_t* const pSnapshot = PresentationForVm(v);

	if (!pSnapshot)
		return MovementError(v, "No committed client presentation for this movement program");

	return PushNumber(v, pSnapshot->time);
}

static SQInteger Script_MovementSetView(HSQUIRRELVM v)
{
	const MovementPresentation_t* const pSnapshot = PresentationForVm(v);

	if (!pSnapshot)
		return MovementError(v, "Movement_SetView requires committed CLIENT state outside prediction");

	float flFov = 0.0f, transform[6] = {};

	if (!ReadNumber(v, 3, flFov) || flFov < 0.1f || flFov > 4.0f)
		return MovementError(v, "View FOV scale must be finite in 0.1..4");

	for (unsigned i = 0; i != 6; ++i)
	{
		if (!ReadNumber(v, 4 + i, transform[i]) || std::fabs(transform[i]) > 360.0f)
			return MovementError(v, "Viewmodel local offsets/angles must be finite within +/-360");
	}

	if (!MovementPresentation_SetView(pSnapshot->player, pSnapshot->session, flFov, transform))
	{
		MovementPresentation_ClearView(pSnapshot->player, pSnapshot->session);
		return MovementError(v, "Client movement view hooks or per-player presentation capacity unavailable");
	}

	return 0;
}

static SQInteger Script_MovementClearView(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);

	if (!pVm || VmDomain(*pVm) != MovementDomain_t::CLIENT || s_pEvaluating || s_pInput || !OnVMThread(MovementDomain_t::CLIENT))
		return MovementError(v, "Movement_ClearView requires CLIENT outside prediction");

	if (const MovementPresentation_t* const pSnapshot = PresentationForVm(v))
		MovementPresentation_ClearView(pSnapshot->player, pSnapshot->session);

	return 0;
}

static SQInteger ChangeMovementActivity(HSQUIRRELVM v, const bool bClear)
{
	const MovementVm_t* const pVm = OwningVm(v);
	SQInteger nSession = 0, nActivity = 0;

	if (!pVm || VmDomain(*pVm) != MovementDomain_t::CLIENT || s_pEvaluating || s_pInput || !OnVMThread(MovementDomain_t::CLIENT)
		|| !ReadInteger(v, 3, nSession) || !nSession || (!bClear && (!ReadInteger(v, 4, nActivity) || nActivity < 0)))
		return MovementError(v, "Movement activity requires CLIENT outside prediction, player, nonzero session, and valid activity");

	const uintp player = reinterpret_cast<uintp>(Script_GetNativeInstance(v, 2, "C_BaseEntity"));

	if (!player)
		return MovementError(v, "Movement activity requires a valid player entity");

	if (bClear)
	{
		MovementPresentation_ClearMainActivity(player, static_cast<uint32>(nSession));
		return 0;
	}

	return PushBool(v, MovementPresentation_SetMainActivity(player, static_cast<uint32>(nSession), static_cast<int>(nActivity)));
}

static SQInteger Script_MovementSetActivity(HSQUIRRELVM v) { return ChangeMovementActivity(v, false); }
static SQInteger Script_MovementClearActivity(HSQUIRRELVM v) { return ChangeMovementActivity(v, true); }

static SQInteger Script_MovementSetSlideActivity(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	SQInteger nSession = 0;
	bool bActive = false;

	if (!pVm || s_pEvaluating || s_pInput || !OnVMThread(VmDomain(*pVm)) || !ReadInteger(v, 3, nSession) || !ReadBool(v, 4, bActive))
		return MovementError(v, "Movement_SetSlideActivity requires an owning VM outside movement/input callbacks, player, int session, and bool");

	const MovementDomain_t domain = VmDomain(*pVm);
	const uintp player = domain == MovementDomain_t::CLIENT
		? reinterpret_cast<uintp>(Script_GetNativeInstance(v, 2, "C_BaseEntity"))
		: reinterpret_cast<uintp>(Script_GetServerEntity(v, 2));

	if (!player)
		return MovementError(v, "Movement_SetSlideActivity requires a valid player entity");

	return PushBool(v, MovementPresentation_SetSlideActivity(domain, player, static_cast<int>(nSession), bActive));
}

static SQInteger Script_MovementSetInputCallback(HSQUIRRELVM v)
{
	MovementVm_t* const pVm = OwningVm(v);
	const char *pszName = nullptr, *pszCallback = nullptr;

	if (!pVm || VmDomain(*pVm) != MovementDomain_t::CLIENT || s_pEvaluating || s_pInput || !OnVMThread(MovementDomain_t::CLIENT)
		|| SQ_FAILED(sq_getstring(v, 2, &pszName)) || SQ_FAILED(sq_getstring(v, 3, &pszCallback))
		|| !pszCallback || strlen(pszCallback) > MOVEMENT_PRESENTATION_LENGTH)
		return MovementError(v, "Movement_SetInputCallback requires CLIENT, program name, synchronous callback name[0..64]");

	MovementProgram_t* const pProgram = const_cast<MovementProgram_t*>(Movement_FindProgram(MovementDomain_t::CLIENT, pszName));

	if (!pProgram)
		return MovementError(v, "Movement input program is not registered");

	strcpy_s(pProgram->inputCallback, pszCallback);
	return 0;
}

static bool InputCallbackContext(HSQUIRRELVM v)
{
	const MovementVm_t* const pVm = OwningVm(v);
	return s_pInput && pVm && VmDomain(*pVm) == MovementDomain_t::CLIENT;
}

static SQInteger Script_MoveInputGetButtons(HSQUIRRELVM v)
{
	if (!InputCallbackContext(v))
		return MovementError(v, "Move_InputGetButtons requires the client command input callback");

	return PushInteger(v, s_pInput->buttons);
}

static SQInteger Script_MoveInputGetCommandNumber(HSQUIRRELVM v)
{
	if (!InputCallbackContext(v))
		return MovementError(v, "Move_InputGetCommandNumber requires the client command input callback");

	return PushInteger(v, s_pInput->command);
}

static SQInteger Script_MoveInputSetButtons(HSQUIRRELVM v)
{
	SQInteger nButtons = 0;

	if (!InputCallbackContext(v) || !ReadInteger(v, 2, nButtons))
		return MovementError(v, "Move_InputSetButtons requires the client command input callback and integer buttons");

	s_pInput->buttons = static_cast<uint32>(nButtons);
	return 0;
}

//-----------------------------------------------------------------------------
// The binding table: every native of the API, the same in both VMs
//-----------------------------------------------------------------------------
struct MovementBinding_t
{
	const char* name;
	SQFUNCTION function;
	const char* mask;
	int arguments;
	const char* result;
	const char* parameters;
};

#define MREAD(NAME, FN, TYPE) { NAME, FN, ".", 1, TYPE, "()" }
#define MAXIS(NAME, FN) { NAME, FN, ".i", 2, "float", "( int axis )" }
#define MWRITE(NAME, FN) { NAME, FN, ".n", 2, "void", "( float value )" }

const MovementBinding_t s_Bindings[] =
{
	{ "Movement_Register", Script_MovementRegister, ".ssis", 5, "void", "( string name, string source, int slots, string presentationName )" },
	{ "Movement_Enable", Script_MovementEnable, ".Is", 3, "void", "( entity player, string name )" },
	{ "Movement_Disable", Script_MovementDisable, ".I", 2, "void", "( entity player )" },
	MREAD("Movement_GetApiVersion", Script_MovementGetApiVersion, "int"),
	MREAD("Movement_IsAvailable", Script_MovementIsAvailable, "bool"),
	MREAD("Movement_GetLastError", Script_MovementGetLastError, "string"),
	{ "Movement_IsEnabled", Script_MovementIsEnabled, ".Is", 3, "bool", "( entity player, string name )" },
	{ "Movement_IsR2PortMap", Script_MovementIsR2PortMap, ".s", 2, "bool", "( string mapName )" },
	{ "Movement_HasPresentation", Script_MovementHasPresentation, ".s", 2, "bool", "( string name )" },
	{ "Movement_GetPresentationInt", Script_MovementGetPresentationInt, ".si", 3, "int", "( string name, int slot )" },
	{ "Movement_GetPresentationFloat", Script_MovementGetPresentationFloat, ".si", 3, "float", "( string name, int slot )" },
	{ "Movement_GetPresentationCommand", Script_MovementGetPresentationCommand, ".s", 2, "int", "( string name )" },
	{ "Movement_GetPresentationSession", Script_MovementGetPresentationSession, ".s", 2, "int", "( string name )" },
	{ "Movement_GetPresentationTime", Script_MovementGetPresentationTime, ".s", 2, "float", "( string name )" },
	{ "Movement_GetSurfaceName", Script_MovementGetSurfaceName, ".i", 2, "string", "( int surface )" },
	{ "Movement_SetView", Script_MovementSetView, ".snnnnnnn", 9, "void", "( string name, float fov, float x, float y, float z, float pitch, float yaw, float roll )" },
	{ "Movement_ClearView", Script_MovementClearView, ".s", 2, "void", "( string name )" },
	{ "Movement_SetActivity", Script_MovementSetActivity, ".Iii", 4, "bool", "( entity player, int session, int activity )" },
	{ "Movement_ClearActivity", Script_MovementClearActivity, ".Ii", 3, "void", "( entity player, int session )" },
	{ "Movement_SetSlideActivity", Script_MovementSetSlideActivity, ".Iib", 4, "bool", "( entity player, int session, bool active )" },
	{ "Movement_HasPlayerState", Script_MovementHasPlayerState, ".Is", 3, "bool", "( entity player, string name )" },
	{ "Movement_GetPlayerStateInt", Script_MovementGetPlayerStateInt, ".Isi", 4, "int", "( entity player, string name, int slot )" },
	{ "Movement_GetPlayerStateFloat", Script_MovementGetPlayerStateFloat, ".Isi", 4, "float", "( entity player, string name, int slot )" },
	{ "Movement_GetPlayerStateCommand", Script_MovementGetPlayerStateCommand, ".Is", 3, "int", "( entity player, string name )" },
	{ "Movement_GetPlayerStateSession", Script_MovementGetPlayerStateSession, ".Is", 3, "int", "( entity player, string name )" },
	{ "Movement_GetPlayerStateTime", Script_MovementGetPlayerStateTime, ".Is", 3, "float", "( entity player, string name )" },
	{ "Movement_SetInputCallback", Script_MovementSetInputCallback, ".ss", 3, "void", "( string name, string callback )" },
	MREAD("Move_InputGetButtons", Script_MoveInputGetButtons, "int"),
	MREAD("Move_InputGetCommandNumber", Script_MoveInputGetCommandNumber, "int"),
	{ "Move_InputSetButtons", Script_MoveInputSetButtons, ".i", 2, "void", "( int buttons )" },
	MREAD("Move_GetCustomButtons", MoveScript_GetCustomButtons, "int"),
	MREAD("Move_IsWorldUp", MoveScript_IsWorldUp, "bool"),
	MREAD("Move_IsWaterJumping", MoveScript_IsWaterJumping, "bool"),
	MREAD("Move_GetWaterLevel", MoveScript_GetWaterLevel, "int"),
	MREAD("Move_GetDuckState", MoveScript_GetDuckState, "int"),
	MREAD("Move_GetStance", MoveScript_GetStance, "int"),
	MREAD("Move_GetDuckRequested", MoveScript_GetDuckRequested, "bool"),
	MREAD("Move_GetMoveScale", MoveScript_GetMoveScale, "float"),
	MREAD("Move_GetSurfaceFriction", MoveScript_GetSurfaceFriction, "float"),
	MREAD("Move_HasGroundNormal", MoveScript_HasGroundNormal, "bool"),
	MAXIS("Move_GetGroundNormal", MoveScript_GetGroundNormal),
	MAXIS("Move_GetWallNormal", MoveScript_GetWallNormal),
	MAXIS("Move_GetViewForward", MoveScript_GetViewForward),
	MAXIS("Move_GetInputDirection", MoveScript_GetInputDirection),
	MREAD("Move_GetWishSpeed", MoveScript_GetWishSpeed, "float"),
	MREAD("Move_GetNativeDeceleration", MoveScript_GetNativeDeceleration, "float"),
	MREAD("Move_GetSelectedJumpHeight", MoveScript_GetSelectedJumpHeight, "float"),
	MREAD("Move_GetGravityContribution", MoveScript_GetGravityContribution, "float"),
	MREAD("Move_DidJump", MoveScript_DidJump, "bool"),
	MAXIS("Move_GetWishDirection", MoveScript_GetWishDirection),
	MAXIS("Move_GetOutputWishVelocity", MoveScript_GetOutputWishVelocity),
	{ "Move_SetOutputWishVelocity", MoveScript_SetOutputWishVelocity, ".nnn", 4, "void", "( float x, float y, float z )" },
	MWRITE("Move_SetAcceleration", MoveScript_SetAcceleration),
	MWRITE("Move_SetDeceleration", MoveScript_SetDeceleration),
	MWRITE("Move_SetMoveScale", MoveScript_SetMoveScale),
	MWRITE("Move_SetSelectedJumpHeight", MoveScript_SetSelectedJumpHeight),
	MREAD("Move_ClearAcceleration", MoveScript_ClearAcceleration, "void"),
	MREAD("Move_ClearDeceleration", MoveScript_ClearDeceleration, "void"),
	{ "Move_SetDuckDuration", MoveScript_SetDuckDuration, ".i", 2, "void", "( int milliseconds )" },
	{ "Move_ReplaceFriction", MoveScript_ReplaceFriction, ".b", 2, "void", "( bool replace )" },
	{ "Move_SetDuckRetention", MoveScript_SetDuckRetention, ".b", 2, "void", "( bool retain )" },
	{ "Move_SetCrouchJumpEnabled", MoveScript_SetCrouchJumpEnabled, ".b", 2, "void", "( bool enabled )" },
	{ "Move_SetSprintAllowed", MoveScript_SetSprintAllowed, ".b", 2, "void", "( bool allowed )" },
	MREAD("Move_GetTraceSurface", MoveScript_GetTraceSurface, "int"),
	MREAD("Move_GetGroundSurface", MoveScript_GetGroundSurface, "int"),
	{ "Move_SetCheckpointMask", MoveScript_SetCheckpointMask, ".i", 2, "void", "( int mask )" },
	MREAD("Move_GetPhase", MoveScript_GetPhase, "int"),
	MREAD("Move_GetCommandNumber", MoveScript_GetCommandNumber, "int"),
	MREAD("Move_GetTick", MoveScript_GetTick, "int"),
	MREAD("Move_GetWorldGravity", MoveScript_GetWorldGravity, "float"),
	MREAD("Move_GetTime", MoveScript_GetTime, "float"),
	MREAD("Move_GetFrameTime", MoveScript_GetFrameTime, "float"),
	MREAD("Move_GetButtons", MoveScript_GetButtons, "int"),
	MREAD("Move_GetOldButtons", MoveScript_GetOldButtons, "int"),
	MREAD("Move_GetFlags", MoveScript_GetFlags, "int"),
	MREAD("Move_GetMoveType", MoveScript_GetMoveType, "int"),
	MREAD("Move_IsOnGround", MoveScript_IsOnGround, "bool"),
	MREAD("Move_IsAlive", MoveScript_IsAlive, "bool"),
	MREAD("Move_IsTitan", MoveScript_IsTitan, "bool"),
	MREAD("Move_IsWallRunning", MoveScript_IsWallRunning, "bool"),
	MREAD("Move_IsMantling", MoveScript_IsMantling, "bool"),
	MREAD("Move_IsZiplining", MoveScript_IsZiplining, "bool"),
	MAXIS("Move_GetOrigin", MoveScript_GetOrigin),
	MAXIS("Move_GetVelocity", MoveScript_GetVelocity),
	MAXIS("Move_GetViewAngles", MoveScript_GetViewAngles),
	MAXIS("Move_GetHullMins", MoveScript_GetHullMins),
	MAXIS("Move_GetHullMaxs", MoveScript_GetHullMaxs),
	MAXIS("Move_GetEyeOffset", MoveScript_GetEyeOffset),
	MREAD("Move_GetPlayerHandle", MoveScript_GetPlayerHandle, "int"),
	MREAD("Move_GetPlayer", MoveScript_GetPlayer, "entity"),
	{ "Move_SetWeaponLock", MoveScript_SetWeaponLock, ".b", 2, "bool", "( bool locked )" },
	{ "Move_IsEntityValid", MoveScript_IsEntityValid, ".i", 2, "bool", "( int handle )" },
	{ "Move_GetEntityOrigin", MoveScript_GetEntityOrigin, ".ii", 3, "float", "( int handle, int axis )" },
	{ "Move_SetOrigin", MoveScript_SetOrigin, ".nnn", 4, "bool", "( float x, float y, float z )" },
	{ "Move_SetVelocity", MoveScript_SetVelocity, ".nnn", 4, "void", "( float x, float y, float z )" },
	{ "Move_SetButtons", MoveScript_SetButtons, ".i", 2, "void", "( int buttons )" },
	{ "Move_SetOldButtons", MoveScript_SetOldButtons, ".i", 2, "void", "( int buttons )" },
	MREAD("Move_GetForwardSpeed", MoveScript_GetForwardSpeed, "float"),
	MREAD("Move_GetSideSpeed", MoveScript_GetSideSpeed, "float"),
	MREAD("Move_GetUpSpeed", MoveScript_GetUpSpeed, "float"),
	MREAD("Move_GetMaxSpeed", MoveScript_GetMaxSpeed, "float"),
	MREAD("Move_GetClientMaxSpeed", MoveScript_GetClientMaxSpeed, "float"),
	MWRITE("Move_SetForwardSpeed", MoveScript_SetForwardSpeed),
	MWRITE("Move_SetSideSpeed", MoveScript_SetSideSpeed),
	MWRITE("Move_SetUpSpeed", MoveScript_SetUpSpeed),
	MWRITE("Move_SetMaxSpeed", MoveScript_SetMaxSpeed),
	MWRITE("Move_SetClientMaxSpeed", MoveScript_SetClientMaxSpeed),
	MWRITE("Move_SetSpeedScale", MoveScript_SetSpeedScale),
	MWRITE("Move_SetFrictionScale", MoveScript_SetFrictionScale),
	MREAD("Move_GetRemainingAirJumps", MoveScript_GetRemainingAirJumps, "int"),
	{ "Move_SetRemainingAirJumps", MoveScript_SetRemainingAirJumps, ".i", 2, "void", "( int count )" },
	MREAD("Move_GetJumpPower", MoveScript_GetJumpPower, "float"),
	MWRITE("Move_SetJumpPower", MoveScript_SetJumpPower),
	{ "Move_GetFloatState", MoveScript_GetFloatState, ".i", 2, "float", "( int slot )" },
	{ "Move_GetIntState", MoveScript_GetIntState, ".i", 2, "int", "( int slot )" },
	{ "Move_SetFloatState", MoveScript_SetFloatState, ".in", 3, "void", "( int slot, float value )" },
	{ "Move_SetIntState", MoveScript_SetIntState, ".ii", 3, "void", "( int slot, int value )" },
	{ "Move_TraceHull", MoveScript_TraceHull, ".nnnnnnnnnnnni", -14, "void", "( float sx, float sy, float sz, float ex, float ey, float ez, float minx, float miny, float minz, float maxx, float maxy, float maxz, int mask, int group = 0 )" },
	MREAD("Move_GetTraceFraction", MoveScript_GetTraceFraction, "float"),
	MAXIS("Move_GetTraceEnd", MoveScript_GetTraceEnd),
	MAXIS("Move_GetTraceNormal", MoveScript_GetTraceNormal),
	MREAD("Move_TraceStartedSolid", MoveScript_TraceStartedSolid, "bool"),
	MREAD("Move_TraceAllSolid", MoveScript_TraceAllSolid, "bool"),
	MREAD("Move_TraceHitSky", MoveScript_TraceHitSky, "bool"),
	MREAD("Move_GetTraceEntityHandle", MoveScript_GetTraceEntityHandle, "int"),
	{ "Move_Math", MoveScript_Math, ".inn", 4, "float", "( int operation, float a, float b )" },
	{ "Move_EmitEvent", MoveScript_EmitEvent, ".innn", 5, "void", "( int event, float x, float y, float z )" }
};
#undef MREAD
#undef MAXIS
#undef MWRITE

struct MovementConstant_t
{
	const char* name;
	int value;
};

const MovementConstant_t s_Constants[] =
{
	{ "MOVE_FRICTION", MOVE_PHASE_FRICTION }, { "MOVE_GROUND_CONTACT", MOVE_PHASE_GROUND_PUBLISH }, { "MOVE_JUMP", MOVE_PHASE_JUMP_HEIGHT },
	{ "MOVE_JUMP_FINISH", MOVE_PHASE_JUMP_COMPLETE }, { "MOVE_START_GRAVITY", MOVE_PHASE_START_GRAVITY },
	{ "MOVE_FINISH_GRAVITY", MOVE_PHASE_FINISH_GRAVITY }, { "MOVE_DUCK", MOVE_PHASE_DUCK_REQUEST }, { "MOVE_WALK", MOVE_PHASE_WALK },
	{ "MOVE_CHECKPOINT_FRICTION", 1 }, { "MOVE_CHECKPOINT_GROUND_CONTACT", 2 },
	{ "MOVE_CHECKPOINT_JUMP", 4 }, { "MOVE_CHECKPOINT_JUMP_FINISH", 8 },
	{ "MOVE_CHECKPOINT_START_GRAVITY", 16 }, { "MOVE_CHECKPOINT_FINISH_GRAVITY", 32 },
	{ "MOVE_CHECKPOINT_DUCK", 64 }, { "MOVE_CHECKPOINT_WALK", 128 }, { "MOVE_CHECKPOINT_ALL", 255 },
	{ "MOVE_SETUP", MOVE_PHASE_SETUP }, { "MOVE_SIMULATE", MOVE_PHASE_SIMULATE }, { "MOVE_FINISH", MOVE_PHASE_FINISH },
	{ "MOVE_X", 0 }, { "MOVE_Y", 1 }, { "MOVE_Z", 2 },
	{ "MOVE_MATH_SQRT", MATH_SQRT }, { "MOVE_MATH_SIN", MATH_SIN }, { "MOVE_MATH_COS", MATH_COS }, { "MOVE_MATH_ATAN2", MATH_ATAN2 },
	{ "MOVE_MATH_POW", MATH_POW }, { "MOVE_MATH_ABS", MATH_ABS }, { "MOVE_MATH_MIN", MATH_MIN }, { "MOVE_MATH_MAX", MATH_MAX },
	{ "MOVE_MASK_PLAYERSOLID", static_cast<int>(MOVE_MASK_PLAYERSOLID) }, { "MOVE_MASK_SOLID", static_cast<int>(MOVE_MASK_SOLID) },
	{ "MOVE_COLLISION_GROUP_NONE", 0 }, { "MOVE_COLLISION_GROUP_PLAYER_MOVEMENT", MOVE_COLLISION_GROUP_PLAYER_MOVEMENT },
	{ "MOVE_MAX_STATE_SLOTS", MOVEMENT_SLOTS }, { "MOVE_MAX_EVENTS", MOVEMENT_EVENTS },
	{ "MOVE_BUTTON_ATTACK", 1 }, { "MOVE_BUTTON_JUMP", 2 }, { "MOVE_BUTTON_DUCK", MOVEMENT_BUTTON_DUCK },
	{ "MOVE_BUTTON_FORWARD", 8 }, { "MOVE_BUTTON_BACK", 16 }, { "MOVE_BUTTON_USE", 32 },
	{ "MOVE_BUTTON_LEFT", 128 }, { "MOVE_BUTTON_RIGHT", 256 }, { "MOVE_BUTTON_MOVELEFT", 512 },
	{ "MOVE_BUTTON_MOVERIGHT", 1024 }, { "MOVE_BUTTON_ATTACK2", 2048 }, { "MOVE_BUTTON_RELOAD", 8192 },
	{ "MOVE_EVENT_RESET", MOVEMENT_EVENT_RESET }
};

//-----------------------------------------------------------------------------
// Purpose: a new VM of a context is a new level: forgets the programs of the
//          one before and adds the natives and constants to the new one
//-----------------------------------------------------------------------------
void Movement_RegisterNatives(CSquirrelVM* const s, const MovementDomain_t domain)
{
	// The programs of the VM before are gone; the sessions that ran them are too.
	if (domain == MovementDomain_t::AUTHORITY)
		Movement_ResetAuthorityLevel();
	else
		Movement_ResetConnection();

	MovementVm_t& vm = DomainVm(domain);
	vm = MovementVm_t();
	vm.owner = s;

	for (const MovementBinding_t& binding : s_Bindings)
	{
		Script_RegisterFunction(s, binding.name, binding.name, "Opt-in command movement API; movement accessors require a synchronous evaluation.",
			binding.result, binding.parameters, binding.mask, binding.arguments, binding.function);
	}

	for (const MovementConstant_t& constant : s_Constants)
		Script_RegisterConstant(s, constant.name, constant.value);

	vm.prepared = true;
}

void Movement_RegisterServerNatives(CSquirrelVM* const s) { Movement_RegisterNatives(s, MovementDomain_t::AUTHORITY); }
void Movement_RegisterClientNatives(CSquirrelVM* const s) { Movement_RegisterNatives(s, MovementDomain_t::CLIENT); }

//-----------------------------------------------------------------------------
// Purpose: clears cached VM state and active sessions immediately when a
//          SERVER or CLIENT VM is destroyed so s_Vm never retains a dangling
//          CSquirrelVM* across disconnect or map reload
//-----------------------------------------------------------------------------
void Movement_OnVMDestroyed(CSquirrelVM* const s, const MovementDomain_t domain)
{
	MovementVm_t& vm = DomainVm(domain);

	if (vm.owner != s)
		return;

	vm = MovementVm_t();

	if (domain == MovementDomain_t::AUTHORITY)
		Movement_ResetAuthorityLevel();
	else
		Movement_ResetConnection();
}

void Movement_DestroyServerNatives(CSquirrelVM* const s) { Movement_OnVMDestroyed(s, MovementDomain_t::AUTHORITY); }
void Movement_DestroyClientNatives(CSquirrelVM* const s) { Movement_OnVMDestroyed(s, MovementDomain_t::CLIENT); }
}

//-----------------------------------------------------------------------------
// Purpose: adds the natives to the SERVER and CLIENT VM of every level
//-----------------------------------------------------------------------------
void Movement_AddScriptRegistration()
{
	static bool s_bAdded = false;

	if (s_bAdded)
		return;

	s_bAdded = true;
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &Movement_RegisterServerNatives);
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &Movement_RegisterClientNatives);
	Script_AddDestroyCallback(SQCONTEXT::SERVER, &Movement_DestroyServerNatives);
	Script_AddDestroyCallback(SQCONTEXT::CLIENT, &Movement_DestroyClientNatives);
}

//-----------------------------------------------------------------------------
// Purpose: the registered program of a domain
//-----------------------------------------------------------------------------
const MovementProgram_t* Movement_FindProgram(const MovementDomain_t domain, const char* const pszName)
{
	if (!pszName)
		return nullptr;

	const MovementVm_t& vm = DomainVm(domain);

	if (!vm.prepared || !Script_GetScriptHandle(DomainContext(domain)) || Script_GetScriptHandle(DomainContext(domain)) != vm.owner)
		return nullptr;

	for (const MovementProgram_t& program : vm.programs)
	{
		if (program.registered && strcmp(program.name, pszName) == 0)
			return &program;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: runs one phase of the program of an evaluation in its VM
// Output : false when the program failed or the VM was not safe to enter
//-----------------------------------------------------------------------------
bool Movement_ExecuteSource(MovementEvaluation_t& evaluation)
{
	MovementVm_t& vm = DomainVm(evaluation.domain);
	CSquirrelVM* const pOwner = Script_GetScriptHandle(DomainContext(evaluation.domain));

	if (!vm.prepared || !evaluation.program || !pOwner || pOwner != vm.owner || s_pEvaluating || !OnVMThread(evaluation.domain))
	{
		Warning(DomainLogContext(evaluation.domain), "Movement: rejected VM thread, reentrancy or lifetime violation\n");
		return false;
	}

	HSQUIRRELVM v = pOwner->GetVM();

	if (!v)
		return false;

	const SQInteger nTop = sq_gettop(v);
	bool bOk = PushRootValue(v, evaluation.program->registryKey);

	if (bOk)
	{
		sq_pushroottable(v);
		s_pEvaluating = &evaluation;
		bOk = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQFalse)) && !evaluation.failed;
		s_pEvaluating = nullptr;
	}

	if (!bOk)
		LogVmFailure(vm, evaluation.domain, "evaluation failed", evaluation.program->name, v);

	sq_settop(v, nTop);
	return bOk;
}

//-----------------------------------------------------------------------------
// Purpose: calls the presentation function of a program with an event
//-----------------------------------------------------------------------------
void Movement_DeliverPresentation(const MovementProgram_t& program, const uint32 nCommand, const int nEvent, const MoveVector_t& value)
{
	MovementVm_t& vm = DomainVm(MovementDomain_t::CLIENT);
	CSquirrelVM* const pOwner = Script_GetScriptHandle(SQCONTEXT::CLIENT);

	if (!vm.prepared || !pOwner || pOwner != vm.owner || !*program.presentation || (program.presentationFailed && nEvent != MOVEMENT_EVENT_RESET))
		return;

	if (s_pEvaluating || !OnVMThread(MovementDomain_t::CLIENT))
	{
		Warning(eDLL_T::CLIENT, "Movement: presentation called outside the owning VM thread\n");
		return;
	}

	HSQUIRRELVM v = pOwner->GetVM();

	if (!v)
		return;

	const SQInteger nTop = sq_gettop(v);
	bool bOk = PushRootValue(v, program.presentation);

	if (bOk)
	{
		sq_pushroottable(v);
		sq_pushinteger(v, static_cast<SQInteger>(nCommand));
		sq_pushinteger(v, nEvent);
		sq_pushfloat(v, value.x);
		sq_pushfloat(v, value.y);
		sq_pushfloat(v, value.z);
		bOk = SQ_SUCCEEDED(sq_call(v, 6, SQFalse, SQFalse));
	}

	if (!bOk)
	{
		LogVmFailure(vm, MovementDomain_t::CLIENT, "presentation disabled", program.presentation, v);
		program.presentationFailed = true;
	}

	sq_settop(v, nTop);
}

//-----------------------------------------------------------------------------
// Purpose: runs the program's input callback for a newly built command
// Input  : nCommand - the number of the command (zero while it is unknown)
// Output : nButtons - the custom buttons the callback set
//-----------------------------------------------------------------------------
bool Movement_DispatchInput(const MovementProgram_t& program, const uint32 nCommand, uint32& nButtons)
{
	MovementVm_t& vm = DomainVm(MovementDomain_t::CLIENT);
	CSquirrelVM* const pOwner = Script_GetScriptHandle(SQCONTEXT::CLIENT);

	if (!program.inputCallback[0] || !vm.prepared || !pOwner || pOwner != vm.owner
		|| s_pEvaluating || s_pInput || !OnVMThread(MovementDomain_t::CLIENT))
		return false;

	HSQUIRRELVM v = pOwner->GetVM();

	if (!v)
		return false;

	const SQInteger nTop = sq_gettop(v);
	bool bOk = PushRootValue(v, program.inputCallback);
	InputEvaluation_t input;
	input.command = nCommand;

	if (bOk)
	{
		sq_pushroottable(v);
		s_pInput = &input;
		bOk = SQ_SUCCEEDED(sq_call(v, 1, SQFalse, SQFalse)) && !input.failed;
		s_pInput = nullptr;
	}

	if (!bOk)
		LogVmFailure(vm, MovementDomain_t::CLIENT, "input callback failed", program.inputCallback, v);

	sq_settop(v, nTop);

	if (bOk)
		nButtons = input.buttons;

	return bOk;
}
