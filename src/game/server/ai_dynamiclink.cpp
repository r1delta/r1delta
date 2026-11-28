//=============================================================================//
// Purpose: Native dynamic-link initialization coordinated with requested AI builds.
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/ai_dynamiclink.h"

static void(*CAI_DynamicLink__InitDynamicLinks)(void);
extern bool s_bBuildHooksAttached;
bool AIN_RebuildAtDynamicLinkInit();

void CAI_DynamicLink::InitDynamicLinks()
{
	if (AIN_RebuildAtDynamicLinkInit())
		return;

	CAI_DynamicLink__InitDynamicLinks();
}
DECLARE_HOOK(VAI_InitDynamicLinks, "server_local.dll + 0x337E80 : 48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 8B 88 38 06 00 00 48 83 79 18 00", &CAI_DynamicLink__InitDynamicLinks, &CAI_DynamicLink::InitDynamicLinks, [] { return s_bBuildHooksAttached; });
