#ifndef IN_MAIN_H
#define IN_MAIN_H

/* ==== CINPUT ========================================================================================================================================== */
// TFO tests CInput::m_fMouseInitialized (CInput+9, set only by
// CInput::Init_Mouse without '-nomouse') before it reads the keyboard
// movement buttons. Each site is 'cmp byte [this+9], 0' and the conditional
// jump over the button reads.

// CInput::ComputeSideMove: in_moveleft / in_moveright.
inline CMemory g_pComputeSideMoveMouseGate;
// CInput::ComputeForwardMove: in_forward / in_back.
inline CMemory g_pComputeForwardMoveMouseGate;
// CInput::GetButtonBits: IN_FORWARD (0x8), IN_BACK (0x10).
inline CMemory g_pGetButtonBitsForwardMouseGate;
// CInput::GetButtonBits: IN_LEFT (0x80), IN_RIGHT (0x100), IN_MOVELEFT
// (0x200), IN_MOVERIGHT (0x400).
inline CMemory g_pGetButtonBitsSideMouseGate;


#endif // IN_MAIN_H
