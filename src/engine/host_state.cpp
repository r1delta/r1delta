//=============================================================================//
//
// Purpose: Host state machine (CHostState) hooks.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host_state.h"
#include "engine/host_transition_trace.h"

// TFO CHostState::State_GameShutdown (engine.dll+0x197AC0) resets engine+0x6BA188
// (NET_Config ptr) to the no-socket stub (0x202FA0) and engine+0x6BA3E8 (NET_GetPacket
// ptr) to the loopback-only stub (0x200820). When a client leaves mp_lobby to join a
// remote server, those stubs prevent opening/reading UDP sockets until a local server
// starts again. Restore the full network functions (0x202FC0 / 0x200920) immediately.
static void** s_ppNetConfigFn = nullptr;
static void** s_ppNetGetPacketFn = nullptr;
static void* s_pNetConfigFull = nullptr;
static void* s_pNetGetPacketFull = nullptr;

static void HostState_RestoreFullNetworkFns()
{
	if (s_ppNetConfigFn && s_pNetConfigFull)
		*s_ppNetConfigFn = s_pNetConfigFull;
	if (s_ppNetGetPacketFn && s_pNetGetPacketFull)
		*s_ppNetGetPacketFn = s_pNetGetPacketFull;
}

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
	HostState_RestoreFullNetworkFns();
}

///////////////////////////////////////////////////////////////////////////////

ON_DLL_LOAD("engine.dll", VHostStateNetFnBindings, [](CModule&)
{
	s_pNetConfigFull = Module_CheckedRVA(g_EngineDll, 0x202FC0, "48 83 EC 28 E8 17 F5 FF FF 80 3D AA 85 0F 02 00").RCast<void*>();
	s_pNetGetPacketFull = Module_CheckedRVA(g_EngineDll, 0x200920, "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48").RCast<void*>();
	s_ppNetConfigFn = g_EngineDll.Offset(0x6BA188).RCast<void**>();
	s_ppNetGetPacketFn = g_EngineDll.Offset(0x6BA3E8).RCast<void**>();

	HostState_RestoreFullNetworkFns();
});

DECLARE_HOOK(VHostState_CHostState__State_GameShutdown, "engine.dll + 0x197AC0 : 40 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 13", &CHostState__State_GameShutdown, &CHostState::State_GameShutdown);
