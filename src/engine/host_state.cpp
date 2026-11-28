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
// (NET_Config ptr) to the no-socket stub (0x202FA0), resets engine+0x6BA3E8
// (NET_GetPacket ptr) to the loopback-only stub (0x200820), and calls
// NET_CloseAllSockets (0x2024E0). When a client leaves mp_lobby (a local listen
// server) to join a remote server, CL_Connect_f schedules HS_GAME_SHUTDOWN via
// Host_Disconnect, opens NS_CLIENT via NET_Config, and enters SIGNONSTATE_CHALLENGE;
// on the very next frame State_GameShutdown ran and closed NS_CLIENT right underneath
// the in-flight connect challenge! NOP those 33 bytes in State_GameShutdown and
// initialize both pointers to the full network functions (0x202FC0 / 0x200920).
static void** s_ppNetConfigFn = nullptr;
static void** s_ppNetGetPacketFn = nullptr;
static void* s_pNetConfigFull = nullptr;
static void* s_pNetGetPacketFull = nullptr;
static CMemory s_pStateGameShutdownNetTeardown;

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
	s_pStateGameShutdownNetTeardown = Module_CheckedRVA(g_EngineDll, 0x197B85,
		"48 8D 05 14 B4 06 00 48 89 05 F5 25 52 00 "
		"48 8D 05 86 8C 06 00 48 89 05 47 28 52 00 "
		"E8 3A A9 06 00");

	s_pStateGameShutdownNetTeardown.Patch(std::vector<uint8_t>(33, 0x90));
	HostState_RestoreFullNetworkFns();
});

DECLARE_HOOK(VHostState_CHostState__State_GameShutdown, "engine.dll + 0x197AC0 : 40 53 48 83 EC 20 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 13", &CHostState__State_GameShutdown, &CHostState::State_GameShutdown);
