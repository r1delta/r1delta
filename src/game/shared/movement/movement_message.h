//=============================================================================//
//
// Purpose: The authority message: the server's movement state of one entity
//          frame as a string command ("_delta_movement_native2 <enabled>
//          <session> <handle> <command> <frame> <jumps> <power> <time> [<name>
//          <fingerprint> <state words>]", every number eight hex digits). The
//          engine transport appends it to the entity snapshot of a player that
//          has a movement program; the client uses it to restore its
//          prediction to the server's state.
//
//=============================================================================//
#ifndef MOVEMENT_MESSAGE_H
#define MOVEMENT_MESSAGE_H
#include "tier0/platform.h"

#include "game/shared/movement/movement_types.h"

// The native jump resources: they are restored with the custom state for replay.
struct MovementJumpState_t
{
	int remaining = 0;
	float power = 0.0f;

	bool operator==(const MovementJumpState_t& other) const { return remaining == other.remaining && power == other.power; }
};

struct MovementAuthorityMessage_t
{
	MovementState_t state = {};
	MovementJumpState_t jump;
	char name[MOVEMENT_NAME_LENGTH + 1] = {};
	char fingerprint[MOVEMENT_FINGERPRINT_LENGTH + 1] = {};
	uint32 generation = 0, handle = 0, command = 0, frame = 0;
	float time = 0.0f;
	unsigned slots = 0;
	bool enabled = false, valid = false;
};

// Parses and validates a command; false when it is malformed in any way.
bool MovementMessage_Parse(const char* const pszCommand, MovementAuthorityMessage_t& parsed);

// Formats the command of a frame into 'szOut' (MOVEMENT_AUTHORITY_BYTES); returns its length, 0 on failure.
size_t MovementMessage_Format(char (&szOut)[MOVEMENT_AUTHORITY_BYTES], const MovementProgram_t* const pProgram, const MovementState_t& state,
	const MovementJumpState_t& jump, const uint32 nSession, const uint32 nHandle, const uint32 nCommand, const uint32 nFrame, const float flTime);

#endif // MOVEMENT_MESSAGE_H
