//=============================================================================//
//
// Purpose: Command captured custom input of the movement VM: one 32 bit word
//          (the program's own button bits) travels in the six camera data words
//          of the usercmd, which the game sends only when the command has
//          camera data (headtracking). The command sizes do not change; the
//          game's delta coding, copy, seed, checksum and backup all stay.
//          docs/re/movement.md has the sites.
//
//=============================================================================//
#ifndef MOVEMENT_INPUT_H
#define MOVEMENT_INPUT_H
#include "tier0/platform.h"

#include "game/shared/movement/movement_native.h"

constexpr size_t MOVEMENT_USERCMD_SIZE = 0x134;
constexpr size_t MOVEMENT_VERIFIED_USERCMD_SIZE = 0x138;
constexpr ptrdiff_t MOVEMENT_INPUT_OFFSET = 0x7C;           // six camera words: buttons, then five reserved zeroes
constexpr ptrdiff_t MOVEMENT_INPUT_PRESENCE_OFFSET = 0x94;  // the 'has camera data' byte

// Six existing camera words; only the buttons are assigned in API 3. No
// usercmd member is inserted and no native button, angle or movement field is edited.
struct MovementCommandInput_t
{
	uint32 buttons = 0;
	uint32 reserved[5] = {};
};
static_assert(sizeof(MovementCommandInput_t) == 24);
static_assert(MOVEMENT_INPUT_OFFSET + sizeof(MovementCommandInput_t) == MOVEMENT_INPUT_PRESENCE_OFFSET);

//-----------------------------------------------------------------------------
// Purpose: reads the custom input of the usercmd that was received or stored,
//          never live input. False (with zero buttons) when the command has
//          no camera data, so a command without input cannot inherit another's.
// Input  : command - the usercmd
//          bEnabled - the domain, the session and the player's opt in are ready
// Output : nButtons - the program's button bits
//-----------------------------------------------------------------------------
inline bool MovementInput_Read(const uintp command, const bool bEnabled, uint32& nButtons)
{
	nButtons = 0;

	if (!bEnabled || !command || MoveField<uint8>(command, MOVEMENT_INPUT_PRESENCE_OFFSET) == 0)
		return false;

	nButtons = MoveField<uint32>(command, MOVEMENT_INPUT_OFFSET);
	return true;
}

#endif // MOVEMENT_INPUT_H
