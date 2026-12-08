//=============================================================================//
//
// Purpose: A destroyed IVP_Mindist leaves the new-mindist list of its
//          IVP_Mindist_Manager, head included.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vphysics/physics_mindist_logic.h"

class IVP_Mindist;

// The constructor (+0xCBBF0) pushes every mindist at the head of the manager's
// new-mindist list; the next use of the manager's mindist array (+0x140068)
// moves the list into it (+0xCFD80). The destructor (+0xCBD00) relinks the
// neighbours of a mindist still in that list but leaves the head on it: the
// newest mindist, destroyed before the move, stays the head after its pool
// slot is freed. The move then adds the freed slot to the array, and the
// environment's destruction (+0xCF9D0, at every level shutdown) calls the
// virtual destructor of the slot, whose first qword is by then the mindist
// pool's free-list link: execution of a heap address.
DECLARE_HOOK(IVP_Mindist_Destruct, "vphysics.dll + 0xCBD00 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40",
	[](auto& hook, IVP_Mindist* const thisptr) -> void
{
	uint8* const pMindist = reinterpret_cast<uint8*>(thisptr);
	const uint8* const pEnvironment = Mindist_Read<uint8*>(pMindist, MINDIST_ENVIRONMENT_OFFSET);
	uint8* const pManager = Mindist_Read<uint8*>(pEnvironment, ENVIRONMENT_MINDIST_MANAGER_OFFSET);

	// The native unlink after this finds the mindist out of the list.
	MindistNew_Unlink(pMindist, *reinterpret_cast<uint8**>(pManager + MINDIST_MANAGER_NEW_HEAD_OFFSET));
	hook.Original(thisptr);
});
