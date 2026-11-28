//=============================================================================//
//
// Purpose: Logs who changes TFO's client room state and who runs its
//          DisconnectHost steps, with the caller's stack.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/host_transition_trace.h"

// INVENTED NAME: the room-state entry logs "pre/post New Room State".
DECLARE_HOOK(TFORoom_SetRoomState,
	"client.dll + 0x29EE10 : 48 89 5C 24 10 57 48 83 EC 20 8B DA 48 8B F9",
	[](auto& hook, void* const pRoom, const uint nState) -> char
{
	char szEvent[64];
	snprintf(szEvent, sizeof(szEvent), "TFORoom::SetRoomState(%u)", nState);
	HostTransition_LogCaller(eDLL_T::CLIENT, szEvent);

	return hook.Original(pRoom, nState);
});

// INVENTED NAME: the native entry logs "[DisconnectHost step 0]".
DECLARE_HOOK(TFORoom_DisconnectHost,
	"client.dll + 0x29F080 : 48 8B C4 55 57 41 56 48 8D A8 58 FF FF FF 48 81 EC 90 01 00 00",
	[](auto& hook, void* const pRoom, const uint nStep, const int64 nArgument) -> int64
{
	char szEvent[64];
	snprintf(szEvent, sizeof(szEvent), "TFORoom::DisconnectHost(step=%u)", nStep);
	HostTransition_LogCaller(eDLL_T::CLIENT, szEvent);

	return hook.Original(pRoom, nStep, nArgument);
});
