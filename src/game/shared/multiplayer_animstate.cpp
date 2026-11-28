//=============================================================================//
//
// Purpose: Checked call-only entries of the native client animation state.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/multiplayer_animstate.h"

namespace MultiPlayerAnimStateBindings
{
static bool (*CMultiPlayerAnimState__HandleLocalPlayerActivity)(CMultiPlayerAnimState*, int*);
static bool (*CMultiPlayerAnimState__HandleWallRunActivity)(CMultiPlayerAnimState*, int*);
static bool (*CMultiPlayerAnimState__HandleLanding)(CMultiPlayerAnimState*, int*);
static bool (*CMultiPlayerAnimState__IsGroundedForAnim)(CMultiPlayerAnimState*);
}

bool CMultiPlayerAnimState::HandleLocalPlayerActivity(int& idealActivity)
{
	return MultiPlayerAnimStateBindings::CMultiPlayerAnimState__HandleLocalPlayerActivity(this, &idealActivity);
}

bool CMultiPlayerAnimState::HandleWallRunActivity(int& idealActivity)
{
	// TFO moved this early-out from the helper into CalcMainActivity.
	return IsWallRunning() && MultiPlayerAnimStateBindings::CMultiPlayerAnimState__HandleWallRunActivity(this, &idealActivity);
}

bool CMultiPlayerAnimState::HandleLanding(int& idealActivity)
{
	return MultiPlayerAnimStateBindings::CMultiPlayerAnimState__HandleLanding(this, &idealActivity);
}

bool CMultiPlayerAnimState::IsGroundedForAnim()
{
	return MultiPlayerAnimStateBindings::CMultiPlayerAnimState__IsGroundedForAnim(this);
}

bool CMultiPlayerAnimState::HandleSwimmingActivity(int& idealActivity)
{
	// Native CalcMainActivity skips +120 for the exact base vftable, whose
	// HandleSwimming body (3ABC40) is xor al,al; ret. Named virtual dispatch
	// preserves its false/no-write behavior and every derived implementation
	// without a second vptr identity or raw-slot dispatch API. This is not the
	// zipline selector: native zipline selection is separate player-handle logic.
	return HandleSwimming(idealActivity);
}

bool CMultiPlayerAnimState::HasTitanActivitySuppression() const
{
	const C_BaseEntity* const titan = GetTitan();
	return titan && (*(reinterpret_cast<const byte*>(titan) + 18344) & 0x30) != 0;
}

ON_DLL_LOAD_CLIENT("client.dll", VMultiPlayerAnimStateBindings, [](CModule& module)
{
	using namespace MultiPlayerAnimStateBindings;
	Module_CheckedRVA(module, 0x3AB980, "48 89 7C 24 18 41 56 48 83 EC 20 48 8B 05 ?? ?? ?? ??").GetPtr(CMultiPlayerAnimState__HandleLocalPlayerActivity);
	Module_CheckedRVA(module, 0x3ABCF0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48").GetPtr(CMultiPlayerAnimState__HandleWallRunActivity);
	Module_CheckedRVA(module, 0x3AB820, "48 89 5C 24 18 41 56 48 83 EC 20 80 B9 82 01 00 00 00").GetPtr(CMultiPlayerAnimState__HandleLanding);
	Module_CheckedRVA(module, 0x3AB750, "48 89 5C 24 08 57 48 83 EC 20 48 8B 99 78 01 00 00").GetPtr(CMultiPlayerAnimState__IsGroundedForAnim);
	LogFunAdr("CMultiPlayerAnimState::HandleLocalPlayerActivity", CMultiPlayerAnimState__HandleLocalPlayerActivity);
	LogFunAdr("CMultiPlayerAnimState::HandleWallRunActivity", CMultiPlayerAnimState__HandleWallRunActivity);
	LogFunAdr("CMultiPlayerAnimState::HandleLanding", CMultiPlayerAnimState__HandleLanding);
	LogFunAdr("CMultiPlayerAnimState::IsGroundedForAnim", CMultiPlayerAnimState__IsGroundedForAnim);
});
