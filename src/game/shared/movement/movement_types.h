//=============================================================================//
//
// Purpose: Types of the predicted script movement VM (API 3): one movement
//          program per player runs for every simulated usercmd, on the server
//          (authority) and, with the same program, on the predicting client.
//          docs/re/movement.md describes the engine sites it hooks.
//
//=============================================================================//
#ifndef MOVEMENT_TYPES_H
#define MOVEMENT_TYPES_H
#include "tier0/platform.h"
#include <array>

// The program runs in one of two script VMs; the numbers index per domain arrays.
enum class MovementDomain_t : unsigned
{
	CLIENT = 0,    // client.dll (prediction)
	AUTHORITY = 1  // server_local.dll (authority, also the listen server)
};
constexpr unsigned MOVEMENT_DOMAIN_COUNT = 2;

constexpr unsigned MOVEMENT_SLOTS = 64;                // script visible 32 bit state words
constexpr unsigned MOVEMENT_API_VERSION = 3;
// Native rollback state trails, and never consumes, the public script slots.
constexpr unsigned MOVEMENT_NATIVE_STATE_FIRST = MOVEMENT_SLOTS;
constexpr unsigned MOVEMENT_NATIVE_STATE_COUNT = 1;
constexpr unsigned MOVEMENT_WEAPON_LOCK_STATE_SLOT = MOVEMENT_NATIVE_STATE_FIRST;
constexpr unsigned MOVEMENT_STATE_WORDS = MOVEMENT_SLOTS + MOVEMENT_NATIVE_STATE_COUNT;
constexpr unsigned MOVEMENT_PROGRAMS = 16;             // programs per VM
constexpr unsigned MOVEMENT_EVENTS = 32;               // presentation event ids 0..31
constexpr unsigned MOVEMENT_COMMAND_WINDOW = 300;      // commands the client keeps predictions for
constexpr unsigned MOVEMENT_COMMAND_STORAGE = 512;     // power of two above the window
constexpr unsigned MOVEMENT_MAX_PLAYERS = 128;
constexpr size_t MOVEMENT_NAME_LENGTH = 32;
constexpr size_t MOVEMENT_SOURCE_LIMIT = 65536;
constexpr size_t MOVEMENT_PRESENTATION_LENGTH = 64;
constexpr size_t MOVEMENT_FINGERPRINT_LENGTH = 64;     // hex characters of the SHA-256
constexpr int MOVEMENT_EVENT_RESET = -1;               // presentation event: tear down

// The authority state of one entity frame as it travels in a snapshot: fixed
// header, name, fingerprint plus eight hexadecimal characters per state word.
constexpr size_t MOVEMENT_AUTHORITY_HEADER = 256;
constexpr size_t MOVEMENT_AUTHORITY_BYTES = MOVEMENT_AUTHORITY_HEADER + MOVEMENT_STATE_WORDS * 8;
// The string command that carries it.
constexpr char MOVEMENT_AUTHORITY_COMMAND[] = "_delta_movement_native2";

// MOVE_BUTTON_* values the program sees are the usercmd button bits.
constexpr unsigned MOVEMENT_BUTTON_DUCK = 4;

struct MoveVector_t
{
	float x = 0.0f, y = 0.0f, z = 0.0f;

	float& Component(const unsigned nAxis) { return nAxis == 0 ? x : nAxis == 1 ? y : z; }
	float Component(const unsigned nAxis) const { return nAxis == 0 ? x : nAxis == 1 ? y : z; }
};

typedef std::array<uint32, MOVEMENT_STATE_WORDS> MovementState_t;

struct MovementProgram_t
{
	char name[MOVEMENT_NAME_LENGTH + 1] = {};
	char fingerprint[MOVEMENT_FINGERPRINT_LENGTH + 1] = {};
	char presentation[MOVEMENT_PRESENTATION_LENGTH + 1] = {};
	char inputCallback[MOVEMENT_PRESENTATION_LENGTH + 1] = {};
	char registryKey[40] = {};                // root table slot of the compiled program
	unsigned slots = 0;
	bool registered = false;
	mutable bool presentationFailed = false;
};

// Values of the movement the program may read and change.
struct MovementValues_t
{
	MoveVector_t origin, velocity, angles;
	float forwardSpeed = 0.0f, sideSpeed = 0.0f, upSpeed = 0.0f, maxSpeed = 0.0f, clientMaxSpeed = 0.0f;
	int remainingAirJumps = 0;
	float jumpPower = 0.0f;
	uint32 buttons = 0, oldButtons = 0;
};

struct MovementRayResult_t
{
	MoveVector_t end, normal;
	float fraction = 1.0f;
	int surface = -1;
	uint32 entity = 0xFFFFFFFFu;
	bool startSolid = false, allSolid = false, hitSky = false;
};

struct MovementCheckpointOverrides_t;
struct MovementCheckpointContext_t;

// Phases a program is called in (Move_GetPhase).
enum MovementPhase_t : int
{
	MOVE_PHASE_SETUP = 0,
	MOVE_PHASE_SIMULATE = 1,
	MOVE_PHASE_FINISH = 2,
	// The native checkpoints, in the order of MovementCheckpointStage_t.
	MOVE_PHASE_FRICTION = 3,
	MOVE_PHASE_GROUND_PUBLISH = 4,
	MOVE_PHASE_JUMP_HEIGHT = 5,
	MOVE_PHASE_JUMP_COMPLETE = 6,
	MOVE_PHASE_START_GRAVITY = 7,
	MOVE_PHASE_FINISH_GRAVITY = 8,
	MOVE_PHASE_DUCK_REQUEST = 9,
	MOVE_PHASE_WALK = 10,
	MOVE_PHASE_CHECKPOINT_FIRST = MOVE_PHASE_FRICTION  // plus the MovementCheckpointStage_t
};

// One evaluation of the program: all of the movement it can see or change.
struct MovementEvaluation_t
{
	MovementDomain_t domain = MovementDomain_t::AUTHORITY;
	const MovementProgram_t* program = nullptr;
	uintp player = 0, movement = 0, moveData = 0;
	uint32 command = 0, tick = 0, flags = 0, playerHandle = 0;
	uint32 customButtons = 0;
	int moveType = 0, phase = 0;
	float time = 0.0f, frameTime = 0.0f, worldGravity = 0.0f, speedScale = 1.0f, frictionScale = 1.0f;
	bool alive = false, grounded = false, titan = false, wallRunning = false, traversing = false, ziplining = false;
	MoveVector_t hullMin, hullMax, eyeOffset;
	MovementValues_t values;
	MovementState_t state = {};
	MovementRayResult_t trace;
	MovementCheckpointOverrides_t* overrides = nullptr;
	MovementCheckpointContext_t* checkpoint = nullptr;
	bool replaceFriction = false;
	uint32 eventMask = 0;
	std::array<MoveVector_t, MOVEMENT_EVENTS> events = {};
	bool maximumEdited = false, clientMaximumEdited = false, capsApplied = false, failed = false;
};

#endif // MOVEMENT_TYPES_H
