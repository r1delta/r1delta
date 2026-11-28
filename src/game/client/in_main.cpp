//=============================================================================//
//
// Purpose: Keyboard movement without an initialized mouse.
//
// -----------------------------------------------------------------------------
// With '-nomouse' (always given in background mode) TFO's CInput never sets
// m_fMouseInitialized, and its movement code then ignores +forward, +back,
// +moveleft, +moveright, +left and +right: neither the move vector nor the
// button bits of the user command get them. The 2015 engine has no such gate.
// The gates are removed; with a mouse the flag is always set, so nothing
// changes for a normal launch. See docs/re/background_mode.md 4.4.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/in_main.h"

// Offset of the conditional jump after 'cmp byte [rbx+9], 0' (4 bytes) and
// after 'cmp byte [r15+9], 0' (5 bytes).
constexpr ptrdiff_t MOUSE_GATE_JCC_OFFSET_RBX = 4;
constexpr ptrdiff_t MOUSE_GATE_JCC_OFFSET_R15 = 5;

ON_DLL_LOAD_CLIENT("client.dll", VInputMainBindings, [](CModule&)
{
	g_pComputeSideMoveMouseGate = Module_CheckedRVA(g_ClientDll, 0x1FA9FE, "80 7B 09 00 74 38");
	g_pComputeForwardMoveMouseGate = Module_CheckedRVA(g_ClientDll, 0x1FACD9, "80 7B 09 00 74 63");
	g_pGetButtonBitsForwardMouseGate = Module_CheckedRVA(g_ClientDll, 0x1FC4CA, "41 80 7F 09 00 0F 84 96 00 00 00");
	g_pGetButtonBitsSideMouseGate = Module_CheckedRVA(g_ClientDll, 0x1FC5B6, "41 80 7F 09 00 0F 84 38 01 00 00");
	LogVarAdr("CInput::ComputeSideMove (mouse gate)", g_pComputeSideMoveMouseGate);
	LogVarAdr("CInput::ComputeForwardMove (mouse gate)", g_pComputeForwardMoveMouseGate);
	LogVarAdr("CInput::GetButtonBits (forward mouse gate)", g_pGetButtonBitsForwardMouseGate);
	LogVarAdr("CInput::GetButtonBits (side mouse gate)", g_pGetButtonBitsSideMouseGate);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VInputMainPatches, VInputMainBindings, [](CModule&)
{
	// 'jz short' over the button reads (74 38 / 74 63) -> two NOPs.
	g_pComputeSideMoveMouseGate.Offset(MOUSE_GATE_JCC_OFFSET_RBX).Patch({ 0x90, 0x90 });
	g_pComputeForwardMoveMouseGate.Offset(MOUSE_GATE_JCC_OFFSET_RBX).Patch({ 0x90, 0x90 });

	// 'jz near' over the button bits (0F 84 rel32) -> a six byte NOP.
	g_pGetButtonBitsForwardMouseGate.Offset(MOUSE_GATE_JCC_OFFSET_R15).Patch({ 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00 });
	g_pGetButtonBitsSideMouseGate.Offset(MOUSE_GATE_JCC_OFFSET_R15).Patch({ 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00 });
});
