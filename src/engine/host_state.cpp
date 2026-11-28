//=============================================================================//
//
// Purpose: Host state machine (CHostState) hooks.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/host_state.h"
#include "engine/host_transition_trace.h"

static std::vector<HostStateCallback_t>& HostState_GameShutdownCallbacks()
{
	static std::vector<HostStateCallback_t> s_Callbacks;
	return s_Callbacks;
}

void HostState_AddGameShutdownCallback(const HostStateCallback_t pCallback)
{
	Assert(pCallback);
	HostState_GameShutdownCallbacks().push_back(pCallback);
}

//-----------------------------------------------------------------------------
// Purpose: runs the SDK game shutdown callbacks, then the engine's state
//-----------------------------------------------------------------------------
void CHostState::State_GameShutdown()
{
	HostTransition_LogCaller(eDLL_T::ENGINE, "CHostState::State_GameShutdown");

	for (size_t i = 0; i < HostState_GameShutdownCallbacks().size(); i++)
		HostState_GameShutdownCallbacks()[i]();

	CHostState__State_GameShutdown(this);
}

///////////////////////////////////////////////////////////////////////////////

DECLARE_HOOK(VHostState_CHostState__State_GameShutdown, "engine.dll + 0x197AC0 : 40 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 13", &CHostState__State_GameShutdown, &CHostState::State_GameShutdown);
