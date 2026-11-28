//=============================================================================//
//
// Purpose: The predicted script movement VM: what the script natives
//          (movement_script.cpp), the authority half (movement_authority.cpp),
//          the shared evaluation (movement_eval.cpp) and the engine transport
//          (movement_transport.cpp) share.
//
//          Movement is opt in per player. The same program (name, source,
//          slot count) is registered in the SERVER and CLIENT VM with
//          Movement_Register; the server then enables it for a player with
//          Movement_Enable. It runs for every simulated usercmd, and on the
//          client for every prediction replay, around the one native movement
//          solve: MOVE_SETUP edits the command's inputs, MOVE_SIMULATE runs
//          before the solve, the native checkpoints inside it, MOVE_FINISH
//          after it. Persistent state is only the program's state slots.
//
//          A client whose program is missing or differs from the server's
//          stays connected and predicts with the native movement; the
//          server's state is authoritative (the original's mismatch fallback).
//
//=============================================================================//
#ifndef MOVEMENT_RUNTIME_H
#define MOVEMENT_RUNTIME_H
#include "tier0/platform.h"

#include "game/shared/movement/movement_types.h"
#include "game/shared/movement/movement_native.h"

class CSquirrelVM;

//-----------------------------------------------------------------------------
// Programs and the VM they run in (movement_script.cpp)
//-----------------------------------------------------------------------------
// Adds the natives and constants to the SERVER and CLIENT VM of every level; a
// new VM of a context forgets the programs of the one before.
void Movement_AddScriptRegistration();

// True once the module's hooks attached and its VM accepted the natives.
bool Movement_DomainReady(const MovementDomain_t domain);

// True when third-person slide body retargeting is enabled (delta_pilot_slide_body).
bool Movement_IsSlideBodyEnabled();

const MovementProgram_t* Movement_FindProgram(const MovementDomain_t domain, const char* const pszName);

// Runs the program (one phase, MovementEvaluation_t::phase) in the domain's VM.
bool Movement_ExecuteSource(MovementEvaluation_t& evaluation);

// Calls the program's presentation function with an event (client).
void Movement_DeliverPresentation(const MovementProgram_t& program, const uint32 nCommand, const int nEvent, const MoveVector_t& value);

// The program's input callback, run once for a newly built usercmd (client).
bool Movement_DispatchInput(const MovementProgram_t& program, const uint32 nCommand, uint32& nButtons);

//-----------------------------------------------------------------------------
// Client presentation (movement_presentation.cpp)
//-----------------------------------------------------------------------------
// The committed state of a program, as the presentation script reads it.
struct MovementPresentation_t
{
	const MovementProgram_t* program = nullptr;
	uintp player = 0;
	uint32 session = 0, command = 0;
	float time = 0.0f;
	MovementState_t state = {};
	bool valid = false;
};

// Null while prediction runs or nothing is committed.
const MovementPresentation_t* Movement_ReadPresentation();

// View model offsets (forward, right, up, pitch, yaw, roll) and a field of view
// scale for a player's session; false when the view hooks are unavailable.
bool MovementPresentation_SetView(const uintp player, const uint32 nSession, const float flFov, const float (&transform)[6]);
void MovementPresentation_ClearView(const uintp player, const uint32 nSession);
bool MovementPresentation_SetMainActivity(const uintp player, const uint32 nSession, const int nActivity);
void MovementPresentation_ClearMainActivity(const uintp player, const uint32 nSession);
bool MovementPresentation_SetSlideActivity(const MovementDomain_t domain, const uintp player, const int nSession, const bool bActive);

// Removes every view and animation override (a new connection) or those of one session.
void MovementPresentation_Reset();
void MovementPresentation_ResetSession(const uint32 nSession);

//-----------------------------------------------------------------------------
// The client half (client/movement_client.cpp)
//-----------------------------------------------------------------------------
// Forgets the connection's session: a new signon, or a new CLIENT VM.
void Movement_ResetConnection();

// The program the local player predicts with, null when it has none (or the client half failed).
const MovementProgram_t* MovementClient_ActiveProgram(const uintp player);
// The session of the local player's presentation overrides, zero when there is none.
uint32 MovementClient_ViewSession(const uintp player);

//-----------------------------------------------------------------------------
// The authority half (movement_authority.cpp)
//-----------------------------------------------------------------------------
bool Movement_EnableForPlayer(const uintp player, const MovementProgram_t& program);
bool Movement_DisableForPlayer(const uintp player);
bool Movement_IsEnabledForPlayer(const uintp player, const char* const pszName);

// The published authoritative state of a program for a player. Index -1 asks only whether there is one.
bool Movement_ReadAuthorityState(const uintp player, const char* const pszName, const int nIndex,
	uint32& nWord, uint32& nCommand, uint32& nSession, float& flTime);

// Level shutdown or disabling: forgets every authority session.
void Movement_ResetAuthorityLevel();

// A usercmd batch of a player finished (CBasePlayer::PhysicsSimulate returned):
// publishes the state of its final command to the snapshot transport.
void Movement_FlushAuthorityForPlayer(const uintp player);

//-----------------------------------------------------------------------------
// Snapshot transport (movement_transport.cpp, movement_authority.cpp)
//-----------------------------------------------------------------------------
bool Movement_IsSnapshotTransportReady();

// Called at the engine's per client entity frame capture, before asynchronous
// encoding. Freezes the custom state under that frame tick.
void Movement_CaptureAuthorityForSnapshot(const int nPlayerSlot, const uint32 nFrameTick);

// Writes the frozen state of an entity frame as a string command into the same
// assembled snapshot. 0: this identity has no opt in; SIZE_MAX: the state of
// the frame is missing, so the snapshot must not be sent without it.
size_t Movement_CopyAuthorityCommand(const int nPlayerSlot, const uint32 nFrameTick, char* const pszOutput, const size_t nCapacity);

// The client's side of the transport: a server's string command carrying the
// authority state. True when the command was one (and is consumed).
bool Movement_ConsumeAuthorityCommand(const char* const pszCommand);

//-----------------------------------------------------------------------------
// Services of the common evaluation to the natives
//-----------------------------------------------------------------------------
bool Movement_TraceGeometry(MovementEvaluation_t& evaluation, const MoveVector_t& start, const MoveVector_t& end,
	const MoveVector_t& mins, const MoveVector_t& maxs, const uint32 nMask, const int nCollisionGroup, MovementRayResult_t& result);
uintp Movement_ResolveEntity(const MovementEvaluation_t& evaluation, const uint32 nHandle);
bool Movement_ReadEntityOrigin(const MovementEvaluation_t& evaluation, const uint32 nHandle, MoveVector_t& origin);
// Call only in MOVE_SIMULATE; hidden native state word 64 tracks weapon lock ownership.
bool Movement_SetWeaponLock(MovementEvaluation_t& evaluation, const bool bEnabled);
// The game's name of a surface index, null when unavailable.
const char* Movement_ReadSurfaceName(const MovementDomain_t domain, const int nIndex);

#endif // MOVEMENT_RUNTIME_H
