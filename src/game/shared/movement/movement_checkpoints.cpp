//=============================================================================//
//
// Purpose: Native checkpoints of the player movement (movement_checkpoints.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_checkpoints.h"
#include "game/shared/gamemovement.h"
#include "tier0/hooks.h"
#include "tier0/callbacks.h"

#include <xmmintrin.h>

//-----------------------------------------------------------------------------
// The CPU state a mid function checkpoint is called with: all 15 non RSP
// general registers, RFLAGS and XMM0..15. The gateway saves them and restores
// whatever the callback changed.
//-----------------------------------------------------------------------------
struct alignas(16) MovementCheckpointCpuFrame_t
{
	float xmm[16][4];
	uint64 rcx, rdx, rbx, rbp, rsi, rdi;
	uint64 r8, r9, r10, r11, r12, r13, r14, r15;
	uint64 rax, flags;
};
static_assert(sizeof(MovementCheckpointCpuFrame_t) == 384 && offsetof(MovementCheckpointCpuFrame_t, rax) == 368);
namespace
{
using CpuFrame_t = MovementCheckpointCpuFrame_t;
constexpr size_t DOMAIN_CLIENT = static_cast<size_t>(MovementDomain_t::CLIENT);
constexpr size_t DOMAIN_AUTHORITY = static_cast<size_t>(MovementDomain_t::AUTHORITY);

// The duck stand up transition is a native 200 ms (down is 400 ms); a custom
// down duration rescales only the down transition.
constexpr float MOVE_DUCK_DOWN_NATIVE_MILLISECONDS = 400.0f;
constexpr int MOVE_DUCK_STATE_DOWN = 1;

thread_local CMovementCheckpointScope* s_pCurrentScope = nullptr;


enum CpuRegister_t
{
	REG_RCX, REG_RDX, REG_RBX, REG_RBP, REG_RSI, REG_RDI, REG_R8
};

inline uint64& CpuRegister(CpuFrame_t& cpu, const CpuRegister_t reg)
{
	switch (reg)
	{
	case REG_RCX: return cpu.rcx;
	case REG_RDX: return cpu.rdx;
	case REG_RBX: return cpu.rbx;
	case REG_RBP: return cpu.rbp;
	case REG_RSI: return cpu.rsi;
	case REG_R8:  return cpu.r8;
	default:      return cpu.rdi;
	}
}

//-----------------------------------------------------------------------------
// Which register or XMM register holds what at each site, per module. The
// compiler chose them; docs/re/movement.md lists the instruction at each.
//-----------------------------------------------------------------------------
struct CheckpointRegisters_t
{
	CpuRegister_t movement[MOVE_POINT_COUNT]; // the movement object
	CpuRegister_t duckRequest;                // the duck request flag in the low byte
	CpuRegister_t duckDuration;               // the duck duration (milliseconds) in the low bits
	bool duckReverseUpIsRegister;             // the reverse up fraction is a register (else XMM0)
	CpuRegister_t duckReverseUp;
	unsigned jumpHeightXmm, accelerationXmm, decelerationXmm, gravityXmm;
};

constexpr CheckpointRegisters_t kAuthorityRegisters =
{
	{
		REG_RBX, // DUCK_REQUEST
		REG_RBX, // DUCK_DURATION
		REG_RBX, // DUCK_REVERSE_UP
		REG_RBX, // DUCK_REVERSE_DOWN
		REG_RBX, // JUMP_HEIGHT
		REG_RBX, // ACCELERATION
		REG_RBX, // DECELERATION
		REG_RBX, // GROUND_PUBLISH
		REG_RDI, // START_GRAVITY
		REG_RDX, // FINISH_GRAVITY
		REG_RBX  // DUCK_FRACTION
	},
	REG_RSI, REG_RSI, false, REG_RCX, 7, 2, 2, 5
};

// client.dll: the same source compiled with other registers (docs/re/movement_client.md section 5)
constexpr CheckpointRegisters_t kClientRegisters =
{
	{
		REG_RBX, // DUCK_REQUEST
		REG_RBX, // DUCK_DURATION
		REG_RBX, // DUCK_REVERSE_UP
		REG_RBX, // DUCK_REVERSE_DOWN
		REG_RBX, // JUMP_HEIGHT
		REG_RBX, // ACCELERATION
		REG_RBX, // DECELERATION
		REG_RBX, // GROUND_PUBLISH
		REG_R8,  // START_GRAVITY
		REG_RDX, // FINISH_GRAVITY
		REG_RBX  // DUCK_FRACTION
	},
	REG_RCX, REG_RDI, false, REG_RCX, 7, 2, 2, 5
};

inline const CheckpointRegisters_t& Registers(const size_t nDomain)
{
	Assert(nDomain == DOMAIN_CLIENT || nDomain == DOMAIN_AUTHORITY);
	return nDomain == DOMAIN_CLIENT ? kClientRegisters : kAuthorityRegisters;
}


bool ValidOverrides(const MovementCheckpointOverrides_t& v)
{
	return (!v.accelerationSet || (std::isfinite(v.acceleration) && v.acceleration >= 0.0f))
		&& (!v.decelerationSet || (std::isfinite(v.deceleration) && v.deceleration >= 0.0f))
		&& std::isfinite(v.frictionScale) && v.frictionScale >= 0.0f
		&& std::isfinite(v.moveScale) && v.moveScale >= 0.0f
		&& v.duckMilliseconds >= 0 && v.duckMilliseconds <= MOVEMENT_MAX_DUCK_MILLISECONDS;
}

typedef uintp(*FrictionFn_t)(uintp movement, const MoveVector_t* wish, float speed);
typedef uintp(*MovementFn_t)(uintp movement);
typedef bool(*JumpFn_t)(uintp movement);
typedef uintp(*GroundFn_t)(uintp movement, uintp trace);
typedef float(*PlayerScaleFn_t)(uintp player);
typedef bool(*CanSprintFn_t)(uintp player);

FrictionFn_t s_Friction[MOVEMENT_DOMAIN_COUNT];
MovementFn_t s_Duck[MOVEMENT_DOMAIN_COUNT], s_Walk[MOVEMENT_DOMAIN_COUNT];
JumpFn_t s_Jump[MOVEMENT_DOMAIN_COUNT];
GroundFn_t s_Ground[MOVEMENT_DOMAIN_COUNT];
PlayerScaleFn_t s_PlayerScale[MOVEMENT_DOMAIN_COUNT];
CanSprintFn_t s_CanSprint[MOVEMENT_DOMAIN_COUNT];

inline void* OriginalFunction(const size_t nDomain, const MovementCheckpointFunction_t fn)
{
	switch (fn)
	{
	case MOVE_FN_FRICTION: return reinterpret_cast<void*>(s_Friction[nDomain]);
	case MOVE_FN_DUCK: return reinterpret_cast<void*>(s_Duck[nDomain]);
	case MOVE_FN_JUMP: return reinterpret_cast<void*>(s_Jump[nDomain]);
	case MOVE_FN_GROUND: return reinterpret_cast<void*>(s_Ground[nDomain]);
	case MOVE_FN_WALK: return reinterpret_cast<void*>(s_Walk[nDomain]);
	case MOVE_FN_PLAYERSCALE: return reinterpret_cast<void*>(s_PlayerScale[nDomain]);
	case MOVE_FN_CANSPRINT: return reinterpret_cast<void*>(s_CanSprint[nDomain]);
	default: return nullptr;
	}
}
} // namespace

//-----------------------------------------------------------------------------
// The wrappers, one set per module (Side is MovementDomain_t)
//-----------------------------------------------------------------------------
struct MovementCheckpointDispatch_t
{
	static CMovementCheckpointScope* Active(const size_t nSide, const uintp movement)
	{
		CMovementCheckpointScope* const pScope = s_pCurrentScope;

		if (!pScope || !pScope->m_bActive || pScope->m_bFailed || pScope->m_bInCallback
			|| static_cast<size_t>(pScope->m_Domain) != nSide || pScope->m_pMovement != movement)
			return nullptr;

		if (reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player) != pScope->m_pPlayer
			|| reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->mv) != pScope->m_pMoveData
			|| !ValidOverrides(*pScope->m_pOverrides))
		{
			pScope->m_bFailed = true;
			return nullptr;
		}

		return pScope;
	}

	static bool ReadPlayer(const MovementDomain_t domain, const uintp player, MovementCheckpointPlayerContext_t& result)
	{
		const size_t nSide = static_cast<size_t>(domain);
		const MovementNative_t& native = Movement_Native(domain);

		if (!native.Ready() || !player || !g_MovementGroundGetter[nSide] || !OriginalFunction(nSide, MOVE_FN_PLAYERSCALE))
			return false;

		result.wallNormal = native.PlayerVector(player, MovementPlayerField_t::WALL_NORMAL);
		result.gravityUp = native.PlayerVector(player, MovementPlayerField_t::GRAVITY_UP);
		result.surfaceFriction = Movement_PlayerField<float>(native, player, MovementPlayerField_t::SURFACE_FRICTION);
		result.waterJumpTime = Movement_PlayerField<float>(native, player, MovementPlayerField_t::WATER_JUMP);
		result.duckState = Movement_PlayerField<int>(native, player, MovementPlayerField_t::DUCK_STATE);
		result.duckMillisecondsRemaining = Movement_PlayerField<int>(native, player, MovementPlayerField_t::DUCK_TIMER);
		result.stance = Movement_PlayerField<int>(native, player, MovementPlayerField_t::STANCE);
		result.crouchToggled = Movement_PlayerField<uint8>(native, player, MovementPlayerField_t::CROUCH_TOGGLE) != 0;
		result.worldUp = result.gravityUp.x == 0.0f && result.gravityUp.y == 0.0f && result.gravityUp.z == 1.0f;
		result.grounded = g_MovementGroundGetter[nSide](player) != 0;
		result.moveScale = reinterpret_cast<PlayerScaleFn_t>(OriginalFunction(nSide, MOVE_FN_PLAYERSCALE))(player);

		const CMovementCheckpointScope* const pScope = s_pCurrentScope;
		result.groundNormalKnown = pScope && pScope->m_bActive && pScope->m_Domain == domain && pScope->m_pPlayer == player
			&& pScope->m_bGroundNormalKnown;
		result.groundNormal = result.groundNormalKnown ? pScope->m_GroundNormal : MoveVector_t{};
		result.groundSurface = result.groundNormalKnown ? pScope->m_nGroundSurface : -1;

		return Movement_IsFinite(result.wallNormal) && Movement_IsFinite(result.gravityUp)
			&& std::isfinite(result.surfaceFriction) && std::isfinite(result.moveScale) && std::isfinite(result.waterJumpTime);
	}

	static bool Context(CMovementCheckpointScope& scope, const MovementCheckpointStage_t stage, MovementCheckpointContext_t& context)
	{
		if (!(scope.m_pOverrides->checkpointMask & (1u << static_cast<unsigned>(stage))))
			return false;

		if (!ReadPlayer(scope.m_Domain, scope.m_pPlayer, context))
		{
			scope.m_bFailed = true;
			return false;
		}

		context.domain = scope.m_Domain;
		context.stage = stage;
		context.player = scope.m_pPlayer;
		context.movement = scope.m_pMovement;
		context.moveData = scope.m_pMoveData;
		context.user = scope.m_pUser;
		context.overrides = scope.m_pOverrides;
		const CMoveData& moveData = *reinterpret_cast<CMoveData*>(scope.m_pMoveData);
		context.velocity = Movement_ReadVector(moveData.m_vecVelocity);
		context.outputWishVelocity = Movement_ReadVector(moveData.m_outWishVel);
		context.viewForward = Movement_ReadVector(moveData.m_vecViewForward);
		context.inputDirection = Movement_ReadVector(moveData.m_vecWishDirection);
		context.waterLevel = reinterpret_cast<CGameMovement*>(scope.m_pMovement)->m_nWaterLevel;
		context.duckRequested = (moveData.m_nButtons & MOVEMENT_BUTTON_DUCK) != 0 || context.crouchToggled;
		return true;
	}

	static bool Call(CMovementCheckpointScope& scope, MovementCheckpointContext_t& context)
	{
		scope.m_bInCallback = true;
		const bool bAccepted = scope.m_pfnCallback(context);
		scope.m_bInCallback = false;

		if (!ValidOverrides(*scope.m_pOverrides)
			|| (bAccepted && (!Movement_IsFinite(context.velocity) || !Movement_IsFinite(context.outputWishVelocity)
				|| (context.stage == MovementCheckpointStage_t::JUMP_HEIGHT
					&& (!std::isfinite(context.selectedJumpHeight) || context.selectedJumpHeight < 0.0f)))))
		{
			scope.m_bFailed = true;
			return false;
		}

		if (bAccepted)
		{
			CMoveData& moveData = *reinterpret_cast<CMoveData*>(scope.m_pMoveData);
			Movement_WriteVector(moveData.m_vecVelocity, context.velocity);
			Movement_WriteVector(moveData.m_outWishVel, context.outputWishVelocity);
		}

		return bAccepted;
	}

	template<size_t Side> static uintp Friction(const uintp movement, const MoveVector_t* const pWish, const float flSpeed)
	{
		const FrictionFn_t original = reinterpret_cast<FrictionFn_t>(OriginalFunction(Side, MOVE_FN_FRICTION));
		CMovementCheckpointScope* const pScope = Active(Side, movement);
		const MovementNative_t& native = Movement_Native(static_cast<MovementDomain_t>(Side));

		if (!pScope || Movement_PlayerField<float>(native, pScope->m_pPlayer, MovementPlayerField_t::WATER_JUMP) != 0.0f)
			return original(movement, pWish, flSpeed);

		MovementCheckpointContext_t context;

		if (Context(*pScope, MovementCheckpointStage_t::FRICTION, context))
		{
			context.wishDirection = *pWish;
			context.wishSpeed = flSpeed;
			context.wishKnown = true;
			// Read the real final scalar only when a friction callback requested it.
			context.nativeDeceleration = g_MovementDecelerationGetter[Side](movement);
			context.nativeDecelerationKnown = true;

			if (Call(*pScope, context))
				return pScope->m_pMoveData;
		}

		if (pScope->m_bFailed || pScope->m_pOverrides->frictionScale == 1.0f)
			return original(movement, pWish, flSpeed);

		const float flScale = pScope->m_pOverrides->frictionScale;
		CMoveData& moveData = *reinterpret_cast<CMoveData*>(pScope->m_pMoveData);
		const MoveVector_t before = Movement_ReadVector(moveData.m_vecVelocity);
		const MoveVector_t beforeOutput = Movement_ReadVector(moveData.m_outWishVel);
		const uintp result = original(movement, pWish, flSpeed);
		Vector& after = moveData.m_vecVelocity;
		Vector& afterOutput = moveData.m_outWishVel;

		for (unsigned nAxis = 0; nAxis != 3; ++nAxis)
		{
			after[nAxis] = before.Component(nAxis) + (after[nAxis] - before.Component(nAxis)) * flScale;
			afterOutput[nAxis] = beforeOutput.Component(nAxis) + (afterOutput[nAxis] - beforeOutput.Component(nAxis)) * flScale;
		}

		return result;
	}

	template<size_t Side> static uintp Duck(const uintp movement)
	{
		const MovementFn_t original = reinterpret_cast<MovementFn_t>(OriginalFunction(Side, MOVE_FN_DUCK));
		CMovementCheckpointScope* const pScope = Active(Side, movement);

		if (!pScope)
			return original(movement);

		const bool bPrevious = pScope->m_bDucking;
		pScope->m_bDucking = true;
		const uintp result = original(movement);
		pScope->m_bDucking = bPrevious;
		return result;
	}

	template<size_t Side> static bool Jump(const uintp movement)
	{
		const JumpFn_t original = reinterpret_cast<JumpFn_t>(OriginalFunction(Side, MOVE_FN_JUMP));
		CMovementCheckpointScope* const pScope = Active(Side, movement);

		if (!pScope)
			return original(movement);

		const MovementNative_t& native = Movement_Native(static_cast<MovementDomain_t>(Side));
		const bool bPreviousJumping = pScope->m_bJumping, bPreviousHeight = pScope->m_bJumpHeightReached;
		pScope->m_bJumping = true;
		pScope->m_bJumpHeightReached = false;

		uint8& toggle = Movement_PlayerField<uint8>(native, pScope->m_pPlayer, MovementPlayerField_t::CROUCH_TOGGLE);
		const uint8 savedToggle = toggle;
		const bool bHideToggle = pScope->m_pOverrides->allowToggleJump && savedToggle != 0;

		if (bHideToggle)
			toggle = 0;

		const bool bResult = original(movement);

		if (bHideToggle)
			toggle = savedToggle;

		if (!pScope->m_bFailed)
		{
			MovementCheckpointContext_t context;

			if (Context(*pScope, MovementCheckpointStage_t::JUMP_COMPLETE, context))
			{
				context.jumpSucceeded = bResult;
				context.jumpHeightReached = pScope->m_bJumpHeightReached;
				Call(*pScope, context);
			}
		}

		pScope->m_bJumping = bPreviousJumping;
		pScope->m_bJumpHeightReached = bPreviousHeight;
		return bResult;
	}

	template<size_t Side> static uintp Ground(const uintp movement, const uintp trace)
	{
		const GroundFn_t original = reinterpret_cast<GroundFn_t>(OriginalFunction(Side, MOVE_FN_GROUND));
		CMovementCheckpointScope* const pScope = Active(Side, movement);

		if (!pScope)
			return original(movement, trace);

		const uintp previous = pScope->m_pTrace;
		pScope->m_pTrace = trace;
		const uintp result = original(movement, trace);
		pScope->m_pTrace = previous;
		return result;
	}

	template<size_t Side> static uintp Walk(const uintp movement)
	{
		const MovementFn_t original = reinterpret_cast<MovementFn_t>(OriginalFunction(Side, MOVE_FN_WALK));

		if (CMovementCheckpointScope* const pScope = Active(Side, movement))
		{
			MovementCheckpointContext_t context;

			if (Context(*pScope, MovementCheckpointStage_t::WALK, context))
				Call(*pScope, context);
		}

		return original(movement);
	}

	template<size_t Side> static float PlayerScale(const uintp player)
	{
		const float flNative = reinterpret_cast<PlayerScaleFn_t>(OriginalFunction(Side, MOVE_FN_PLAYERSCALE))(player);
		CMovementCheckpointScope* const pScope = s_pCurrentScope && s_pCurrentScope->m_pPlayer == player ? Active(Side, s_pCurrentScope->m_pMovement) : nullptr;
		return pScope && pScope->m_pOverrides->moveScale != 1.0f ? flNative * pScope->m_pOverrides->moveScale : flNative;
	}

	template<size_t Side> static bool CanSprint(const uintp player)
	{
		const bool bNative = reinterpret_cast<CanSprintFn_t>(OriginalFunction(Side, MOVE_FN_CANSPRINT))(player);
		CMovementCheckpointScope* const pScope = s_pCurrentScope && s_pCurrentScope->m_pPlayer == player ? Active(Side, s_pCurrentScope->m_pMovement) : nullptr;
		return bNative && (!pScope || pScope->m_pOverrides->sprintAllowed);
	}

};
	//-------------------------------------------------------------------------
	// Mid function sites: the gateway calls this with the saved CPU state
	//-------------------------------------------------------------------------
extern "C" void MovementCheckpoint_PointDispatch(MovementCheckpointCpuFrame_t* const pSaved, const unsigned nId)
	{
		const size_t nSide = nId >> 8;
		const MovementCheckpointPoint_t point = static_cast<MovementCheckpointPoint_t>(nId & 255);
		CpuFrame_t& cpu = *pSaved;
		const CheckpointRegisters_t& regs = Registers(nSide);
		const uintp movement = static_cast<uintp>(CpuRegister(cpu, regs.movement[point]));
		CMovementCheckpointScope* const pScope = MovementCheckpointDispatch_t::Active(nSide, movement);

		if (!pScope)
			return;

		MovementCheckpointOverrides_t& controls = *pScope->m_pOverrides;
		const MovementNative_t& native = Movement_Native(pScope->m_Domain);
		const int nDuration = controls.duckMilliseconds;

		switch (point)
		{
		case MOVE_POINT_ACCELERATION:
			if (controls.accelerationSet)
				cpu.xmm[regs.accelerationXmm][0] = controls.acceleration;
			return;
		case MOVE_POINT_DECELERATION:
			if (controls.decelerationSet)
				cpu.xmm[regs.decelerationXmm][0] = controls.deceleration;
			return;
		case MOVE_POINT_DUCK_DURATION:
			if (pScope->m_bDucking && nDuration)
				CpuRegister(cpu, regs.duckDuration) = static_cast<uint64>(nDuration);
			return;
		case MOVE_POINT_DUCK_REVERSE_UP:
			if (pScope->m_bDucking && nDuration)
			{
				if (regs.duckReverseUpIsRegister)
					CpuRegister(cpu, regs.duckReverseUp) = static_cast<uint64>(nDuration);
				else
					cpu.xmm[0][0] = static_cast<float>(nDuration - Movement_PlayerField<int>(native, pScope->m_pPlayer, MovementPlayerField_t::DUCK_TIMER)) / nDuration;
			}
			return;
		case MOVE_POINT_DUCK_REVERSE_DOWN:
			if (pScope->m_bDucking && nDuration)
				cpu.xmm[0][0] *= static_cast<float>(nDuration) / MOVE_DUCK_DOWN_NATIVE_MILLISECONDS;
			return;
		case MOVE_POINT_DUCK_FRACTION:
			// Shared by the down state (progress = (400 - timer) / 400) and the up state (progress =
			// timer / 200, a native fixed 200 ms stand up). A custom duration only rescales the down
			// transition, so the up state keeps the native fraction (the reversal points rescale its timer).
			if (pScope->m_bDucking && nDuration && Movement_PlayerField<int>(native, pScope->m_pPlayer, MovementPlayerField_t::DUCK_STATE) == MOVE_DUCK_STATE_DOWN)
				cpu.xmm[0][0] = static_cast<float>(nDuration - Movement_PlayerField<int>(native, pScope->m_pPlayer, MovementPlayerField_t::DUCK_TIMER)) / nDuration;
			return;
		default:
			break;
		}

		MovementCheckpointContext_t context;

		if (point == MOVE_POINT_DUCK_REQUEST)
		{
			if (!pScope->m_bDucking)
				return;

			uint64& request = CpuRegister(cpu, regs.duckRequest);
			bool bAccepted = false;

			if (MovementCheckpointDispatch_t::Context(*pScope, MovementCheckpointStage_t::DUCK_REQUEST, context))
			{
				context.duckRequested = (request & 255) != 0;
				bAccepted = MovementCheckpointDispatch_t::Call(*pScope, context);
			}

			if (!pScope->m_bFailed && (bAccepted || controls.retainDuck))
				request = (request & ~uint64{255}) | ((bAccepted && context.duckRequested) || controls.retainDuck ? 1 : 0);
		}
		else if (point == MOVE_POINT_JUMP_HEIGHT)
		{
			if (!pScope->m_bJumping)
				return;

			pScope->m_bJumpHeightReached = true;

			if (!MovementCheckpointDispatch_t::Context(*pScope, MovementCheckpointStage_t::JUMP_HEIGHT, context))
				return;

			context.jumpHeightReached = true;
			context.selectedJumpHeight = cpu.xmm[regs.jumpHeightXmm][0];

			if (MovementCheckpointDispatch_t::Call(*pScope, context))
				cpu.xmm[regs.jumpHeightXmm][0] = context.selectedJumpHeight;
		}
		else if (point == MOVE_POINT_GROUND_PUBLISH)
		{
			// Keep a genuine observed plane available to other opted in stages,
			// even when the program did not request a ground callback itself.
			pScope->m_bGroundNormalKnown = cpu.rdi != 0 && pScope->m_pTrace != 0;
			pScope->m_GroundNormal = pScope->m_bGroundNormalKnown ? Movement_ReadVector(reinterpret_cast<CGameTrace*>(pScope->m_pTrace)->plane.normal) : MoveVector_t{};
			pScope->m_nGroundSurface = -1;

			if (pScope->m_bGroundNormalKnown)
			{
				const CGameTrace& trace = *reinterpret_cast<CGameTrace*>(pScope->m_pTrace);
				const unsigned nSelected = (trace.dispFlags >> 4) & 1u;
				pScope->m_nGroundSurface = trace.surface.surfaceProps[nSelected];
			}

			if (!MovementCheckpointDispatch_t::Context(*pScope, MovementCheckpointStage_t::GROUND_PUBLISH, context))
				return;

			context.groundCandidate = cpu.rdi != 0;
			MovementCheckpointDispatch_t::Call(*pScope, context);
		}
		else if (point == MOVE_POINT_START_GRAVITY || point == MOVE_POINT_FINISH_GRAVITY)
		{
			if (!MovementCheckpointDispatch_t::Context(*pScope, point == MOVE_POINT_START_GRAVITY ? MovementCheckpointStage_t::START_GRAVITY : MovementCheckpointStage_t::FINISH_GRAVITY, context))
				return;

			context.gravityContribution = cpu.xmm[regs.gravityXmm][0];
			MovementCheckpointDispatch_t::Call(*pScope, context);
		}
	}

// These addresses are consumed only by the assembly bridges. The void() type
// describes jump storage, not a C++ calling convention for an instruction site.
using MovementInstructionAddress_t = void(*)();
#define MOVEMENT_POINT_BRIDGE(name) \
	extern "C" { MovementInstructionAddress_t name##_Original = nullptr; void name##_Bridge(); }
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDuckRequest)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDuckDuration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDuckReverseUp)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDuckReverseDown)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientJumpHeight)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientAcceleration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDeceleration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientGroundPublish)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientStartGravity)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientFinishGravity)
MOVEMENT_POINT_BRIDGE(MovementCheckpointClientDuckFraction)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDuckRequest)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDuckDuration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDuckReverseUp)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDuckReverseDown)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityJumpHeight)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityAcceleration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDeceleration)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityGroundPublish)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityStartGravity)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityFinishGravity)
MOVEMENT_POINT_BRIDGE(MovementCheckpointAuthorityDuckFraction)
#undef MOVEMENT_POINT_BRIDGE

DECLARE_HOOK(MovementCheckpointClientDuckRequest, "client.dll + 0x3BE88B : 84 C9 0F 85 77 01 00 00 45 84 C9 0F 85 73 01 00", &MovementCheckpointClientDuckRequest_Original, &MovementCheckpointClientDuckRequest_Bridge);
DECLARE_HOOK(MovementCheckpointClientDuckDuration, "client.dll + 0x3BEA9B : 0F 57 F6 85 C9 75 32 C7 80 AC 2D 00 00 01 00 00", &MovementCheckpointClientDuckDuration_Original, &MovementCheckpointClientDuckDuration_Bridge);
DECLARE_HOOK(MovementCheckpointClientDuckReverseUp, "client.dll + 0x3BE96E : 0F 2F C2 73 05 0F 28 C2 EB 04 F3 0F 5D C7 F3 0F", &MovementCheckpointClientDuckReverseUp_Original, &MovementCheckpointClientDuckReverseUp_Bridge);
DECLARE_HOOK(MovementCheckpointClientDuckReverseDown, "client.dll + 0x3BEB17 : F3 0F 2C C0 89 82 E4 26 00 00 48 8B 43 08 83 B8", &MovementCheckpointClientDuckReverseDown_Original, &MovementCheckpointClientDuckReverseDown_Bridge);
DECLARE_HOOK(MovementCheckpointClientJumpHeight, "client.dll + 0x3B5636 : 48 85 C0 0F 84 96 00 00 00 41 8B 90 10 2B 00 00", &MovementCheckpointClientJumpHeight_Original, &MovementCheckpointClientJumpHeight_Bridge);
DECLARE_HOOK(MovementCheckpointClientAcceleration, "client.dll + 0x1CC962 : 48 8B 05 ?? ?? ?? ?? 48 8B 4B 08 F3 0F 10 48 10", &MovementCheckpointClientAcceleration_Original, &MovementCheckpointClientAcceleration_Bridge);
DECLARE_HOOK(MovementCheckpointClientDeceleration, "client.dll + 0x1CCA56 : 48 8B 05 ?? ?? ?? ?? 48 8B 4B 08 F3 0F 10 48 10", &MovementCheckpointClientDeceleration_Original, &MovementCheckpointClientDeceleration_Bridge);
DECLARE_HOOK(MovementCheckpointClientGroundPublish, "client.dll + 0x3B7459 : E8 ?? ?? ?? ?? 44 0F 28 5C 24 30 48 85 FF 48 8B", &MovementCheckpointClientGroundPublish_Original, &MovementCheckpointClientGroundPublish_Bridge);
DECLARE_HOOK(MovementCheckpointClientStartGravity, "client.dll + 0x3B8BAB : 0F 28 C5 0F 28 CD F3 41 0F 59 80 F4 03 00 00 F3", &MovementCheckpointClientStartGravity_Original, &MovementCheckpointClientStartGravity_Bridge);
DECLARE_HOOK(MovementCheckpointClientFinishGravity, "client.dll + 0x3B8F95 : 0F 28 C5 0F 28 CD F3 0F 59 82 F4 03 00 00 F3 0F", &MovementCheckpointClientFinishGravity_Original, &MovementCheckpointClientFinishGravity_Bridge);
DECLARE_HOOK(MovementCheckpointClientDuckFraction, "client.dll + 0x3BEB53 : 0F 2F C6 72 07 0F 28 F0 F3 0F 5D F7 F3 0F 10 0D", &MovementCheckpointClientDuckFraction_Original, &MovementCheckpointClientDuckFraction_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDuckRequest, "server_local.dll + 0x53A33E : 40 84 F6 0F 85 3F 02 00 00 40 84 ED 0F 85 3F 02", &MovementCheckpointAuthorityDuckRequest_Original, &MovementCheckpointAuthorityDuckRequest_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDuckDuration, "server_local.dll + 0x53A63C : 0F 57 F6 85 C0 75 74 83 F8 01 74 2F 38 47 70 74", &MovementCheckpointAuthorityDuckDuration_Original, &MovementCheckpointAuthorityDuckDuration_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDuckReverseUp, "server_local.dll + 0x53A4B7 : 0F 2F C6 73 05 0F 28 C6 EB 04 F3 0F 5D C7 F3 0F", &MovementCheckpointAuthorityDuckReverseUp_Original, &MovementCheckpointAuthorityDuckReverseUp_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDuckReverseDown, "server_local.dll + 0x53A729 : F3 0F 2C E8 39 AF 9C 0D 00 00 74 1A 48 8D 8F 78", &MovementCheckpointAuthorityDuckReverseDown_Original, &MovementCheckpointAuthorityDuckReverseDown_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityJumpHeight, "server_local.dll + 0x5306E6 : 48 85 C0 0F 84 00 01 00 00 41 8B 90 80 13 00 00", &MovementCheckpointAuthorityJumpHeight_Original, &MovementCheckpointAuthorityJumpHeight_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityAcceleration, "server_local.dll + 0x14CFB2 : 48 8B 5B 08 48 8B 05 03 41 AE 00 48 8B CB F3 0F", &MovementCheckpointAuthorityAcceleration_Original, &MovementCheckpointAuthorityAcceleration_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDeceleration, "server_local.dll + 0x14D096 : 48 8B 5B 08 48 8B 05 1F 40 AE 00 48 8B CB F3 0F", &MovementCheckpointAuthorityDeceleration_Original, &MovementCheckpointAuthorityDeceleration_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityGroundPublish, "server_local.dll + 0x5329FE : 48 8B 4B 08 48 8B D7 E8 D6 7E F7 FF 44 0F 28 44", &MovementCheckpointAuthorityGroundPublish_Original, &MovementCheckpointAuthorityGroundPublish_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityStartGravity, "server_local.dll + 0x5341C8 : 0F 28 C5 0F 28 CD F3 0F 59 87 F4 03 00 00 F3 0F", &MovementCheckpointAuthorityStartGravity_Original, &MovementCheckpointAuthorityStartGravity_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityFinishGravity, "server_local.dll + 0x5345E5 : 0F 28 C5 0F 28 CD F3 0F 59 82 F4 03 00 00 F3 0F", &MovementCheckpointAuthorityFinishGravity_Original, &MovementCheckpointAuthorityFinishGravity_Bridge);
DECLARE_HOOK(MovementCheckpointAuthorityDuckFraction, "server_local.dll + 0x53A781 : 0F 2F C6 72 07 0F 28 F0 F3 0F 5D F7 F3 0F 10 0D", &MovementCheckpointAuthorityDuckFraction_Original, &MovementCheckpointAuthorityDuckFraction_Bridge);


DECLARE_HOOK(MovementCheckpointClientFriction, "client.dll + 0x3B9FC0 : 48 8B C4 53 48 81 EC B0 00 00 00 48 8B D9 44 0F", &s_Friction[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::Friction<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientDuck, "client.dll + 0x3BE6D0 : 40 53 56 57 48 81 EC 20 01 00 00 48 8B 41 10 48", &s_Duck[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::Duck<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientJump, "client.dll + 0x3B4BD0 : 40 55 53 48 8D AC 24 38 FF FF FF 48 81 EC C8 01", &s_Jump[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::Jump<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientGround, "client.dll + 0x3B7180 : 48 8B C4 48 89 58 18 48 89 70 20 41 56 48 81 EC", &s_Ground[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::Ground<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientWalk, "client.dll + 0x3BAD70 : 48 8B C4 55 53 56 57 41 55 48 8D 6C 24 90 48 81", &s_Walk[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::Walk<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientPlayerScale, "client.dll + 0x3B2240 : 48 83 EC 38 48 8B 05 ?? ?? ?? ?? F3 0F 10 81 90", &s_PlayerScale[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::PlayerScale<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointClientCanSprint, "client.dll + 0xBE180 : 40 53 48 83 EC 50 80 B9 6B 2C 00 00 00 48 8B D9", &s_CanSprint[DOMAIN_CLIENT], &MovementCheckpointDispatch_t::CanSprint<DOMAIN_CLIENT>);
DECLARE_HOOK(MovementCheckpointAuthorityFriction, "server_local.dll + 0x5355E0 : 48 8B C4 53 48 81 EC B0 00 00 00 48 8B D9 44 0F", &s_Friction[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::Friction<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityDuck, "server_local.dll + 0x53A110 : 40 53 56 57 48 81 EC 30 01 00 00 48 8B 41 10 48", &s_Duck[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::Duck<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityJump, "server_local.dll + 0x52FE30 : 40 55 53 48 8D AC 24 28 FF FF FF 48 81 EC D8 01", &s_Jump[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::Jump<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityGround, "server_local.dll + 0x532660 : 48 8B C4 48 89 58 18 55 48 81 EC 90 00 00 00 48", &s_Ground[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::Ground<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityWalk, "server_local.dll + 0x5363A0 : 48 8B C4 48 89 58 18 48 89 70 20 55 57 41 54 48", &s_Walk[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::Walk<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityPlayerScale, "server_local.dll + 0x52D5F0 : 48 83 EC 38 48 8B 05 C5 3A 70 00 F3 0F 10 81 A0", &s_PlayerScale[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::PlayerScale<DOMAIN_AUTHORITY>);
DECLARE_HOOK(MovementCheckpointAuthorityCanSprint, "server_local.dll + 0x4DC3C0 : 40 53 48 83 EC 50 80 B9 83 14 00 00 00 48 8B D9", &s_CanSprint[DOMAIN_AUTHORITY], &MovementCheckpointDispatch_t::CanSprint<DOMAIN_AUTHORITY>);

//-----------------------------------------------------------------------------
// Purpose: the native player context of a checkpoint
//-----------------------------------------------------------------------------
bool MovementCheckpoints_ReadPlayerContext(const MovementDomain_t domain, const uintp player, MovementCheckpointPlayerContext_t& context)
{
	return MovementCheckpointDispatch_t::ReadPlayer(domain, player, context);
}

CMovementCheckpointScope::CMovementCheckpointScope(const MovementDomain_t domain, const uintp player,
	const uintp movement, const uintp moveData, MovementCheckpointOverrides_t& overrides,
	const MovementCheckpointCallback_t callback, void* const user)
	: m_pPrevious(s_pCurrentScope), m_Domain(domain), m_pPlayer(player), m_pMovement(movement), m_pMoveData(moveData),
	  m_pOverrides(&overrides), m_pfnCallback(callback), m_pUser(user)
{
	if (!Movement_Native(domain).Ready() || !player || !movement || !moveData || !callback
		|| reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player) != player
		|| reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->mv) != moveData
		|| !ValidOverrides(overrides))
	{
		m_bFailed = true;
		return;
	}

	m_bActive = true;
	s_pCurrentScope = this;
}

CMovementCheckpointScope::~CMovementCheckpointScope()
{
	if (!m_bActive)
		return;

	s_pCurrentScope = m_pPrevious;
}
