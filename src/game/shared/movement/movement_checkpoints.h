//=============================================================================//
//
// Purpose: Native checkpoints of the player movement. A movement program asks
//          (Move_SetCheckpointMask) to be called at real decision points of the
//          game's own movement code, inside the one native movement solve:
//          friction, ground publication, jump height, jump completion, the two
//          half gravity steps, the duck request and the walk. It can also
//          override a few scalars (acceleration, deceleration, move scale,
//          duck duration, sprint). The sites per module are listed in
//          docs/re/movement.md. Checked function hooks live with the wrappers;
//          instruction bridges register their checked sites directly.
//
//=============================================================================//
#ifndef MOVEMENT_CHECKPOINTS_H
#define MOVEMENT_CHECKPOINTS_H

#include "tier0/platform.h"
#include "game/shared/movement/movement_native.h"

struct MovementCheckpointCpuFrame_t;
extern "C" void MovementCheckpoint_PointDispatch(MovementCheckpointCpuFrame_t* frame, unsigned id);

enum class MovementCheckpointStage_t : unsigned
{
	FRICTION,
	GROUND_PUBLISH,
	JUMP_HEIGHT,
	JUMP_COMPLETE,
	START_GRAVITY,
	FINISH_GRAVITY,
	DUCK_REQUEST,
	WALK
};

// m_nDuckTransitionTimeMsecs has a native unsigned 10 bit SendProp.
constexpr int MOVEMENT_MAX_DUCK_MILLISECONDS = 1023;

// Command local controls, read by reference at each native checkpoint. The base
// acceleration/deceleration replaces the native selection, BEFORE damage grace
// and player acceleration modifiers. Surface friction remains a separate factor.
struct MovementCheckpointOverrides_t
{
	uint32 checkpointMask = 0;
	float acceleration = 0.0f, deceleration = 0.0f;
	float frictionScale = 1.0f, moveScale = 1.0f;
	int duckMilliseconds = 0;               // 0 = stock, else down duration 1..1023 ms
	bool accelerationSet = false, decelerationSet = false;
	bool retainDuck = false, allowToggleJump = false;
	bool sprintAllowed = true;
};

struct MovementCheckpointPlayerContext_t
{
	MoveVector_t wallNormal, gravityUp, groundNormal;
	// Raw native move scale: excludes the command's multiplier above.
	float surfaceFriction = 0.0f, moveScale = 0.0f, waterJumpTime = 0.0f;
	int duckState = 0, duckMillisecondsRemaining = 0, stance = 0, groundSurface = -1;
	bool grounded = false, crouchToggled = false, worldUp = false, groundNormalKnown = false;
};

struct MovementCheckpointContext_t : MovementCheckpointPlayerContext_t
{
	MovementDomain_t domain = MovementDomain_t::AUTHORITY;
	MovementCheckpointStage_t stage = MovementCheckpointStage_t::FRICTION;
	uintp player = 0, movement = 0, moveData = 0;
	void* user = nullptr;
	MovementCheckpointOverrides_t* overrides = nullptr;

	// Only these two vectors, selectedJumpHeight at JUMP_HEIGHT, and
	// duckRequested at DUCK_REQUEST are committed when the callback returns true.
	MoveVector_t velocity, outputWishVelocity;
	float selectedJumpHeight = 0.0f;
	bool duckRequested = false;

	MoveVector_t viewForward, inputDirection, wishDirection;
	float wishSpeed = 0.0f, nativeDeceleration = 0.0f, gravityContribution = 0.0f;
	int waterLevel = 0;
	bool wishKnown = false, nativeDecelerationKnown = false;
	bool groundCandidate = false, jumpSucceeded = false, jumpHeightReached = false;
};

// FRICTION: true replaces the ENTIRE routine (except native waterjump); false
// runs it unchanged apart from explicitly selected base scalars/frictionScale.
// Other stages: true commits the documented fields; native code ALWAYS resumes.
// WALK runs before the native walk routine, including its deceleration getter.
// GROUND_PUBLISH precedes SetGroundEntity: grounded is the previous state,
// groundCandidate is the new validated candidate, and velocity is the incoming
// native post clip velocity. A real trace plane is supplied only for a candidate.
// JUMP_HEIGHT is reached only after native jump validation. JUMP_COMPLETE reports
// the native bool, including paths which did not select a regular jump height.
// Gravity checkpoints precede native velocity loads. gravityContribution is
// entityGravity * sv_gravity * dt/2 * native wallrun modifier, positive for
// normal world up gravity, NOT a signed Z delta. Native applies its own direction next.
typedef bool (*MovementCheckpointCallback_t)(MovementCheckpointContext_t&);

// Native routines wrapped by checked hooks owned by movement_checkpoints.cpp.
enum MovementCheckpointFunction_t : unsigned
{
	MOVE_FN_FRICTION,
	MOVE_FN_DUCK,
	MOVE_FN_JUMP,
	MOVE_FN_GROUND,
	MOVE_FN_WALK,
	MOVE_FN_FRACTION,       // client only: duck transition fraction
	MOVE_FN_PLAYERSCALE,
	MOVE_FN_CANSPRINT,
	MOVE_FN_COUNT
};

enum MovementCheckpointPoint_t : unsigned
{
	MOVE_POINT_DUCK_REQUEST,
	MOVE_POINT_DUCK_DURATION,
	MOVE_POINT_DUCK_REVERSE_UP,
	MOVE_POINT_DUCK_REVERSE_DOWN,
	MOVE_POINT_JUMP_HEIGHT,
	MOVE_POINT_ACCELERATION,
	MOVE_POINT_DECELERATION,
	MOVE_POINT_GROUND_PUBLISH,
	MOVE_POINT_START_GRAVITY,
	MOVE_POINT_FINISH_GRAVITY,
	MOVE_POINT_DUCK_FRACTION,   // server only
	MOVE_POINT_COUNT
};

// Getters the checkpoint context calls (not hooked): the player's ground entity test and the native deceleration.
inline uintp(*g_MovementGroundGetter[MOVEMENT_DOMAIN_COUNT])(uintp player);
inline float(*g_MovementDecelerationGetter[MOVEMENT_DOMAIN_COUNT])(uintp movement);


// The caller supplies an already validated native player. No trace is invented:
// groundNormalKnown is true only after a valid publication in the active scope.
// Outside that scope the native gravity up vector is NOT exposed as a ground
// plane. Persist an observed plane in the movement program's predicted slots.
bool MovementCheckpoints_ReadPlayerContext(const MovementDomain_t domain, const uintp player, MovementCheckpointPlayerContext_t& context);

//-----------------------------------------------------------------------------
// Bind only around a current MovementEvaluation_t, with overrides owned by that
// evaluation. No scope means original native behavior. This object and overrides
// must outlive synchronous native movement; callbacks may update overrides.
// Native code still writes/marks the duck state and countdown; toggle jump
// only hides and restores the exact latch during CheckJumpButton.
// Native does not store custom down duration: programs must retain that duration
// in predicted slots through a partial down transition and its reversal.
//-----------------------------------------------------------------------------
class CMovementCheckpointScope
{
public:
	CMovementCheckpointScope(const MovementDomain_t domain, const uintp player,
		const uintp movement, const uintp moveData, MovementCheckpointOverrides_t& overrides,
		const MovementCheckpointCallback_t callback, void* const user = nullptr);
	~CMovementCheckpointScope();
	CMovementCheckpointScope(const CMovementCheckpointScope&) = delete;
	CMovementCheckpointScope& operator=(const CMovementCheckpointScope&) = delete;

	bool Ready() const { return m_bActive; }
	bool Failed() const { return m_bFailed; }

private:
	friend struct MovementCheckpointDispatch_t;
	friend void MovementCheckpoint_PointDispatch(MovementCheckpointCpuFrame_t* frame, unsigned id);

	CMovementCheckpointScope* m_pPrevious = nullptr;
	MovementDomain_t m_Domain;
	uintp m_pPlayer = 0, m_pMovement = 0, m_pMoveData = 0, m_pTrace = 0;
	MovementCheckpointOverrides_t* m_pOverrides = nullptr;
	MovementCheckpointCallback_t m_pfnCallback = nullptr;
	void* m_pUser = nullptr;
	MoveVector_t m_GroundNormal;
	int m_nGroundSurface = -1;
	bool m_bGroundNormalKnown = false, m_bDucking = false, m_bJumping = false, m_bJumpHeightReached = false;
	bool m_bActive = false, m_bFailed = false, m_bInCallback = false;
};

#endif // MOVEMENT_CHECKPOINTS_H
