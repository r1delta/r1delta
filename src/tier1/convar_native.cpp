#include "core/stdafx.h"
#include "tier1/cvar.h"

// Standalone ConVar consumers do not load the native engine hook runtime.
///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(ConVar_ConVar_PrintDescription, "engine.dll + 0x275DC0 : 40 53 57 B8 78 10 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 01 48 8B D9", &v_ConVar_PrintDescription, ConVar_PrintDescription);
