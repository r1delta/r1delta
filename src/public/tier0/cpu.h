//===========================================================================//
//
// Purpose: Processor information the game's tier0 module reports.
//
//===========================================================================//
#ifndef TIER0_CPU_H
#define TIER0_CPU_H
#include "tier0/platform.h"


// Lowers the logical processor count the game sees to what its thread id
// table can serve. Requires the game's tier0 module to be loaded, and must run
// before any other game module initializes.
void CPU_LimitLogicalProcessors();

#endif // TIER0_CPU_H
