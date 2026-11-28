//=============================================================================//
//
// Purpose: Fix for the IVP manager's empty phase stack.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/vphysics/physics_manager.h"

// Command line switch that leaves the manager's constructor unpatched.
static const wchar_t* const VPHYSICS_NO_STACK_GUARD_SWITCH = L"-r1delta_vphysics_no_negative_stack_guard";

ON_DLL_LOAD("vphysics.dll", VPhysicsManagerBindings, [](CModule&)
{
	g_pPhaseStackIndexInit = Module_CheckedRVA(g_VPhysicsDll, 0xCF976, "C7 86 00 01 14 00 FF FF FF FF");

	LogVarAdr("g_pPhaseStackIndexInit", g_pPhaseStackIndexInit);
});

ON_DLL_LOAD_RELIESON("vphysics.dll", VPhysicsManagerPatches, VPhysicsManagerBindings, [](CModule&)
{
	if (!wcsstr(GetCommandLineW(), VPHYSICS_NO_STACK_GUARD_SWITCH))
	{
		// The IVP manager uses index -1 for an empty phase stack, but
		// several inlined readers and the flush-bit clears index the array
		// without checking for -1. That aliases stack[-1] with the high
		// dword of the adjacent heap pointer, which makes physics behavior
		// depend on address space layout (objects missing collision events,
		// or a crash).
		//
		// The constructor writes 0 instead, which reserves zeroed slot 0 as
		// the empty sentinel. Every push pre-increments the index and every
		// matching pop decrements it, so active phase entries move to slots
		// 1..31 while all empty-stack reads and writes stay inside the array.
		g_pPhaseStackIndexInit.Patch({ 0xC7, 0x86, 0x00, 0x01, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00 }); // mov dword ptr [rsi+140100h], 0
	}
});
