//=============================================================================//
//
// Purpose: Running a movement program around one native movement solve. The
//          authority and the client half each decide whether and with what
//          starting state a command runs the program; this runs it.
//
//=============================================================================//
#ifndef MOVEMENT_EVAL_H
#define MOVEMENT_EVAL_H
#include "tier0/platform.h"

#include "game/shared/movement/movement_runtime.h"
#include "game/shared/movement/movement_checkpoints.h"

class CGameMovement;

struct MovementRunContext_t
{
	MovementDomain_t domain = MovementDomain_t::AUTHORITY;
	uintp movement = 0, player = 0, command = 0;
	const MovementProgram_t* program = nullptr;
	const MovementState_t* before = nullptr;      // state after the previous command
	void (*solve)(CGameMovement* movement) = nullptr; // the game's movement solve
	// Native touch and think callbacks may change the opt in during the solve:
	// false once the session this run belongs to is gone.
	bool (*isCurrent)(const void* user) = nullptr;
	const void* user = nullptr;
};

enum class MovementOutcome_t
{
	COMPLETED,           // all phases ran; the state of the evaluation is the command's result
	STALE,               // the session ended during the solve; nothing to commit
	SETUP_FAILED,        // MOVE_SETUP failed, or the evaluation could not be filled: the solve did not run
	SIMULATE_FAILED,     // MOVE_SIMULATE failed: the solve did not run
	SCOPE_FAILED,        // the checkpoint scope was unavailable: the solve did not run
	CHECKPOINT_FAILED,   // a checkpoint failed: the solve ran
	FINISH_FAILED        // MOVE_FINISH failed: the solve ran
};

// Setup, simulate, the native void solve with its checkpoints, then finish.
MovementOutcome_t MovementEval_Run(const MovementRunContext_t& context, MovementEvaluation_t& sample);

// The evaluation whose native solve is running on this thread, if any.
MovementEvaluation_t* MovementEval_Current();

// After the game's move scale preparation: applies the program's speed caps.
void MovementEval_ApplyPreparedCaps(const uintp movement);

// The command number and tick of a usercmd.
inline uint32 MovementEval_CommandNumber(const uintp command) { return MoveField<uint32>(command, USERCMD_COMMANDNUMBER_OFFSET); }

// The native weapon lock (movement_weaponlock.cpp).
bool MovementWeaponLock_Apply(MovementEvaluation_t& sample, const bool bEnabled);
bool MovementWeaponLock_Release(const MovementNative_t& native, const uintp player, const uint32 nOwnedHandle, const bool bAllowSlowDeploy = true);
bool MovementWeaponLock_HasHandle(const uint32 nHandle);

#endif // MOVEMENT_EVAL_H
