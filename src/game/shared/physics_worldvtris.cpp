//=============================================================================//
//
// Purpose: virtual tricoll registration limit of the world physics in the
//          game DLLs (see physics_worldvtris.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/physics_worldvtris.h"

// Offset of the imm32 in 'cmp edi, imm32' (81 FF imm32).
constexpr ptrdiff_t WORLDVTRIS_CMP_IMM_OFFSET = 2;

//-----------------------------------------------------------------------------
// Purpose: replaces the 8192 of 'cmp edi, 2000h' with PHYSICS_WORLD_MAX_VTRIS
//-----------------------------------------------------------------------------
static void PhysicsWorldVtris_PatchLoopBound(const CMemory& pCompare)
{
	// Same instruction length; the immediate carries no relocation. Indices
	// past the engine's collide count return NULL from IVModelInfo slot 42
	// and are skipped, so the walk costs one virtual call per extra index.
	pCompare.Offset(WORLDVTRIS_CMP_IMM_OFFSET).Patch({
		static_cast<uint8>(PHYSICS_WORLD_MAX_VTRIS),
		static_cast<uint8>(PHYSICS_WORLD_MAX_VTRIS >> 8),
		static_cast<uint8>(PHYSICS_WORLD_MAX_VTRIS >> 16),
		static_cast<uint8>(PHYSICS_WORLD_MAX_VTRIS >> 24) });
}

ON_DLL_LOAD("server_local.dll", PhysicsWorldVtrisServer, [](CModule& module)
{
	PhysicsWorldVtris_PatchLoopBound(Module_CheckedRVA(module, 0x4C76D1,
		"FF C7 81 FF 00 20 00 00 0F 8C B4 FE FF FF").Offset(2));
});

ON_DLL_LOAD("client.dll", PhysicsWorldVtrisClient, [](CModule& module)
{
	PhysicsWorldVtris_PatchLoopBound(Module_CheckedRVA(module, 0x2464C1,
		"FF C7 81 FF 00 20 00 00 0F 8C B4 FE FF FF").Offset(2));
});
