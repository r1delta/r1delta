//=============================================================================//
// Purpose: Multiplayer voice policy and connecting-player voice state.
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/multiplay_gamerules.h"
#include "game/shared/voice_gamemgr.h"
#include "engine/host_transition_trace.h"
#include <chrono>

static bool(*CMultiplayRules__ClientConnected)(CMultiplayRules* thisptr, edict_t* pEntity, const char* pszName, const char* pszAddress, char* pszReject, int nMaxRejectLen);
static bool(*CVoiceGameMgrHelper__CanPlayerHearPlayer)(CBaseEntity* pListener, CBaseEntity* pTalker);

bool CVoiceGameMgrHelper::CanPlayerHearPlayer(CBaseEntity* pListener, CBaseEntity* pTalker)
{
	return CVoiceGameMgrHelper__CanPlayerHearPlayer(pListener, pTalker);
}
//-----------------------------------------------------------------------------
// Purpose: replaces CMultiplayRules::ClientConnected, which only resets the voice
//          state of the connecting player and accepts it. The game writes its
//          16-entry arrays without a bound; the SDK tables are bounded.
// Input  : *pEntity - the player's edict
// Output : true (accept the connection)
//-----------------------------------------------------------------------------
bool CMultiplayRules::ClientConnected(CMultiplayRules* /*thisptr*/, edict_t* pEntity, const char* /*pszName*/,
	const char* /*pszAddress*/, char* /*pszReject*/, int /*nMaxRejectLen*/)
{
	if (!HostTransition_ProfileEnabled())
	{
		Voice_ResetClientState(pEntity);
		return true;
	}

	const auto start = std::chrono::steady_clock::now();
	Voice_ResetClientState(pEntity);
	const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	HostTransition_ProfileMarkMs("client-connected-voice-reset", flMs, nullptr);
	return true;
}

ON_DLL_LOAD("server_local.dll", VMultiplayVoiceBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x275E80, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8D 82 10 1E 00 00").GetPtr(CVoiceGameMgrHelper__CanPlayerHearPlayer);
	LogFunAdr("CVoiceGameMgrHelper::CanPlayerHearPlayer", CVoiceGameMgrHelper__CanPlayerHearPlayer);
});

DECLARE_HOOK(VServerMaxPlayersVoiceClientConnected, "server_local.dll + 0x19BE20 : 48 85 D2 74 26 48 8B 05 94 52 A9 00 48 2B 50 78 48 B8 25 49 92 24 49 92 24 49", &CMultiplayRules__ClientConnected,
	static_cast<bool (*)(CMultiplayRules*, edict_t*, const char*, const char*, char*, int)>(&CMultiplayRules::ClientConnected));
