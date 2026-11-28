//=============================================================================//
//
// Purpose: Networks the 9th to 12th pose parameter of an entity.
//
// SDK 2007 sends all 24 pose parameters (MAXSTUDIOPOSEPARAM). TFO's server
// sends 8 (its entity keeps 8 floats, and its client has 24), because no
// Titanfall model has more. The HL2 buggy has 12: the wheel spin parameters
// are 8..11, so the server computed them (CFourWheelVehiclePhysics::
// VPhysicsUpdate, the script's GetPoseParameter returns them) but they never
// reached the client, where they stayed 0 and the wheels did not roll.
// Steering (3) and suspension height (4..7) are inside the 8 and always worked.
//
//=============================================================================//
#include "core/stdafx.h"

ON_DLL_LOAD("server_local.dll", VehiclePoseParameters, [](CModule&)
{
	const CMemory pElementCount = Module_CheckedRVA(g_ServerDll, 0x84ADB,
		"C7 44 24 20 08 00 00 00 44 8D 4B 04 41 B8 3C 08 00 00");
	// 'mov dword ptr [rsp+20h], 8' is the element count of the SendPropArray3;
	// the count is its fifth byte. The elements read the entity at
	// 0x83C + 4 * index, which is where SetPoseParameter writes them, so
	// raising the count sends the values that are already there. The table
	// grows by four float props, the send table CRC changes: the client's
	// prebaked st_data.bin is made again (docs/re/limits_impl.md 1.6).
	constexpr ptrdiff_t ELEMENT_COUNT_OPERAND_OFFSET = 4;
	pElementCount.Offset(ELEMENT_COUNT_OPERAND_OFFSET).Patch({ uint8(12) });
});
