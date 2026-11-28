#ifndef PHYSICS_MANAGER_H
#define PHYSICS_MANAGER_H
#include "tier0/memaddr.h"

/* ==== VPHYSICS ======================================================================================================================================================== */
// 'mov dword ptr [rsi+140100h], -1' in the IVP manager's constructor: the
// initial index of its phase stack.
inline CMemory g_pPhaseStackIndexInit;

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

#endif // PHYSICS_MANAGER_H
