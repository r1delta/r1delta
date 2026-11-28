//===========================================================================//
//
// Purpose: Hook diagnostics for the background test mode.
// Installation and shutdown belong to the shared declarative hook registry.
//
//===========================================================================//
#ifndef BACKGROUND_HOOKS_H
#define BACKGROUND_HOOKS_H

#include "tier0/platform.h"

// Number of enabled hooks, and how many originals point at trampolines.
// 'svUnpatched' receives each unattached hook name preceded by a space.
size_t BackgroundHooks_Count();
size_t BackgroundHooks_CountPatched(string& svUnpatched);

#endif // BACKGROUND_HOOKS_H
