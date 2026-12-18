//=============================================================================//
//
// Purpose: The server's handling of a client's KeyValues message.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "game/server/gameinterface.h"
#include "core/init.h"
#include <algorithm>
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "const.h"
#include "game/server/chat.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "game/server/util_server.h"
#include "game/server/maxplayers_server.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/ffa_targeting_logic.h"
#include "game/server/dynamic_weapons_server.h"
#include "server_class.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/server/vehicle_engine_sounds.h"
#include "game/server/vehicle_tuning.h"
#include "engine/sv_mute.h"

static void(*CServerGameDLL__LevelShutdownEntities)(CServerGameDLL*);

void CServerGameDLL::LevelShutdownEntities(CServerGameDLL* game)
{
	CServerGameDLL__LevelShutdownEntities(game);
	Movement_ResetAuthorityLevel();
	VehicleSounds_OnLevelShutdown();
	VehicleTuning_OnLevelShutdown();
}

DECLARE_HOOK(ServerGameDLLLevelShutdownEntities,
	"server_local.dll + 0x1468C0 : 40 53 48 83 EC 20 8B 05 5C EF 9E 00 83 E8 01 48 63 D8 78 22 0F 1F 40 00",
	&CServerGameDLL__LevelShutdownEntities, &CServerGameDLL::LevelShutdownEntities);

static ServerClass*(*CServerGameDLL__GetAllServerClasses)(CServerGameDLL*);
static void(*CServerGameDLL__LockServerClasses)(CServerGameDLL*);

ServerClass* CServerGameDLL::GetAllServerClasses(CServerGameDLL* game)
{
	DynamicWeapons_RegisterServer(true);
	return CServerGameDLL__GetAllServerClasses(game);
}

void CServerGameDLL::LockServerClasses(CServerGameDLL* game)
{
	DynamicWeapons_RegisterServer(false);
	CServerGameDLL__LockServerClasses(game);
}

DECLARE_HOOK(ServerGameDLLGetAllServerClasses,
	"server_local.dll + 0x146980 : 48 8B 05 E9 A8 AE 00 C3", &CServerGameDLL__GetAllServerClasses,
	static_cast<ServerClass*(*)(CServerGameDLL*)>(&CServerGameDLL::GetAllServerClasses));
DECLARE_HOOK(ServerGameDLLLockServerClasses,
	"server_local.dll + 0x1469A0 : C6 05 97 A7 AE 00 01 C3", &CServerGameDLL__LockServerClasses,
	static_cast<void(*)(CServerGameDLL*)>(&CServerGameDLL::LockServerClasses));

static void(*CServerGameClients__ClientFullyConnect)(void* thisptr, edict_t* pEdict);
static void(*CServerGameDLL__OnReceivedSayTextMessage)(CServerGameDLL* thisptr, int nClientIndex, char* pszText, bool bTeamChat);

// CServerGameClients::ClientCommandKeyValues copies a tree named
// 'OnPlayerAward' from any client and sends it to every client: one client
// reaches every other client's binary KeyValues parser. It does nothing
// else, and no stock client sends it: it is neutralised (guard
// 'cmdkeyvalues_relay'). The engine reader refuses these messages first
// (common/netmessages.cpp). Intake D, N2, R7.
//
// IServerGameClients slot 17 (CGameClient::ProcessCmdKeyValues, engine.dll
// +0x142890, calls it with the client's edict and its KeyValues).
static void(*CServerGameClients__ClientCommandKeyValues)(CServerGameClients* thisptr, edict_t* pEdict, KeyValues* pKeyValues);

static constexpr const char* SEC_GUARD_CMDKEYVALUES_RELAY = "cmdkeyvalues_relay";

//-----------------------------------------------------------------------------
// Purpose: a client's KeyValues: never relayed to the other clients
//-----------------------------------------------------------------------------
void CServerGameClients::ClientCommandKeyValues(CServerGameClients* const thisptr, edict_t* pEdict, KeyValues* pKeyValues)
{
	if (Sec_GuardDisabled(SEC_GUARD_CMDKEYVALUES_RELAY))
	{
		CServerGameClients__ClientCommandKeyValues(thisptr, pEdict, pKeyValues);
		return;
	}

	if (pKeyValues)
		Sec_Refused(SEC_GUARD_CMDKEYVALUES_RELAY, "client KeyValues not relayed");
}

///////////////////////////////////////////////////////////////////////////////

DECLARE_HOOK(VSecClientCommandKeyValues, "server_local.dll + 0x14A6E0 : 4D 85 C0 74 64 53 48 83 EC 20 48 8B 0D ?? ?? ?? ?? 49 8B D8 48 8B 01 FF", &CServerGameClients__ClientCommandKeyValues,
	static_cast<void(*)(CServerGameClients*, edict_t*, KeyValues*)>(&CServerGameClients::ClientCommandKeyValues));
// CBasePlayer members the chat code reads (and CServerGameDLL::OnReceivedSayTextMessage,
// server_local.dll+0x148730, reads and writes).
constexpr ptrdiff_t PLAYER_LIFESTATE_OFFSET = 865;    // byte, LIFE_ALIVE is 0
constexpr ptrdiff_t PLAYER_TEAMNUM_OFFSET = 1148;     // int, compared for team chat
constexpr ptrdiff_t PLAYER_LAST_ACTIVE_TIME_OFFSET = 7508; // float, raised to curtime on every chat line (idle kick)
// The stock "gravetalk" switch: with it on, OnReceivedSayTextMessage marks a dead
// sender's lines as dead and sends them to dead players only. Every
// CServerGameDLL::LevelInit (server_local.dll+0x144B60) sets it back to 0.
static const char* const CHAT_GRAVETALK_CONVAR = "hudchat_dead_can_only_talk_to_other_dead";

// What a muted player sees when it chats.
static const char* const CHAT_MUTED_NOTICE = "You are muted on this server.";

static ConVar delta_chat_dead_prefix("delta_chat_dead_prefix", "0", FCVAR_GAMEDLL,
	"Mark chat from dead players with the [DEAD] prefix for every recipient, without "
	"hudchat_dead_can_only_talk_to_other_dead (gravetalk) limiting who receives it");

//-----------------------------------------------------------------------------
// Purpose: true when the stock gravetalk switch is on
//-----------------------------------------------------------------------------
static bool Chat_IsGravetalkOn()
{
	const ConVar* const pGravetalk = g_pCVar ? g_pCVar->FindVar(CHAT_GRAVETALK_CONVAR) : nullptr;
	return pGravetalk && pGravetalk->GetInt() != 0;
}

//-----------------------------------------------------------------------------
// Purpose: what CServerGameDLL::OnReceivedSayTextMessage does with gravetalk off, but
//          with the dead flag set: the sender's last activity time is
//          raised, and the line goes to every player (for team chat to the
//          sender's team and the sender)
//-----------------------------------------------------------------------------
static void Chat_SendFromDeadPlayer(CBaseEntity* const pSender, const int nClientIndex, const char* const pszText, const bool bTeamChat)
{
	float& flLastActive = *reinterpret_cast<float*>(reinterpret_cast<uint8*>(pSender) + PLAYER_LAST_ACTIVE_TIME_OFFSET);
	flLastActive = std::max(flLastActive, g_ServerGlobalVariables->curtime);

	const int nSenderTeam = *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(pSender) + PLAYER_TEAMNUM_OFFSET);
	CRecipientFilter filter;

	for (int i = 1; i <= g_ServerGlobalVariables->maxClients; i++)
	{
		CBaseEntity* const pRecipient = UTIL_GetEntityByIndex(i);

		if (!pRecipient)
			continue;

		const int nRecipientTeam = *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(pRecipient) + PLAYER_TEAMNUM_OFFSET);

		if (pRecipient == pSender || !bTeamChat || nRecipientTeam == nSenderTeam)
			filter.AddRecipient(pRecipient);
	}

	if (!Chat_SendMessage(filter, nClientIndex, pszText, bTeamChat, true))
		Warning(eDLL_T::SERVER, "Failed to send chat from dead player index %d\n", nClientIndex);
}

//-----------------------------------------------------------------------------
// Purpose: chat line from a client ('say' / 'say_team')
//-----------------------------------------------------------------------------
void CServerGameDLL::OnReceivedSayTextMessage(CServerGameDLL* const thisptr, int nClientIndex, char* pszText, bool bTeamChat)
{
	// A muted player's lines go to nobody (engine/sv_mute.h); the player is told.
	if (Mute_IsPlayerMuted(nClientIndex))
	{
		CBaseEntity* const pSender = UTIL_GetEntityByIndex(nClientIndex);

		if (pSender)
		{
			CRecipientFilter filter;
			filter.AddRecipient(pSender);
			Chat_SendMessage(filter, 0, CHAT_MUTED_NOTICE, false, false);
		}

		return;
	}

	string svText = pszText ? pszText : "";
	Chat_RunScriptCallback(nClientIndex, svText, bTeamChat);

	if (svText.empty())
		return;

	CBaseEntity* const pSender = UTIL_GetEntityByIndex(nClientIndex);
	const bool bSenderDead = pSender &&
		reinterpret_cast<const uint8*>(pSender)[PLAYER_LIFESTATE_OFFSET] != LIFE_ALIVE;

	if (ShouldRouteTeamChatToSenderOnly(FFA_IsServerFfaBased(), bTeamChat))
	{
		// Everyone is on their own in FFA modes: team chat only echoes back.
		if (!pSender)
		{
			Warning(eDLL_T::SERVER, "Dropping FFA team chat from unresolved sender index %d\n", nClientIndex);
			return;
		}

		CRecipientFilter filter;
		filter.AddRecipient(pSender);

		if (!Chat_SendMessage(filter, nClientIndex, svText.c_str(), true, bSenderDead))
			Warning(eDLL_T::SERVER, "Failed to send FFA team chat to sender index %d\n", nClientIndex);
	}
	else if (bSenderDead && delta_chat_dead_prefix.GetBool() && !Chat_IsGravetalkOn())
	{
		// The stock code computes the dead flag only with gravetalk on.
		Chat_SendFromDeadPlayer(pSender, nClientIndex, svText.c_str(), bTeamChat);
	}
	else
	{
		CServerGameDLL__OnReceivedSayTextMessage(thisptr, nClientIndex, svText.data(), bTeamChat);
	}

	if (IsDedicated() && pSender)
	{
		const char* pszName = pSender->GetPlayerName();

		Msg(eDLL_T::SERVER, "*** CHAT *** %s%s%s: %s\n",
			bSenderDead ? "[DEAD]" : "",
			bTeamChat ? "[TEAM]" : "",
			pszName ? pszName : "<Unknown>",
			svText.c_str());
	}
}




DECLARE_HOOK(VServerChatSayText, "server_local.dll + 0x148730 : 85 D2 0F 8E 56 03 00 00 48 8B C4 4C 89 40 18 57", &CServerGameDLL__OnReceivedSayTextMessage,
	static_cast<void(*)(CServerGameDLL*, int, char*, bool)>(&CServerGameDLL::OnReceivedSayTextMessage));
inline void(*v_IdleKick_Think)(CServerGameDLL* thisptr);

inline ConVar* g_pIdleKickEnableConVar;            // idleKick_enable
inline ConVar* g_pIdleKickTimeConVar;              // idleKickTime_minutes
inline ConVar* g_pIdleKickTimePrivateMatchConVar;  // idleKickTime_privatematch_game_minutes
inline ConVar* g_pIdleKickTimeNpeConVar;           // idleKickTime_npe_minutes
inline ConVar* g_pIdleKickMinAliveConVar;          // idleKickTime_min_alive_seconds
inline void** g_ppServerCVar;                      // The server DLL's g_pCVar (ICvar*).
inline ConVar* g_pServerEmptyConVar;               // ConVarRef's s_EmptyConVar.
inline bool* g_pbServerConVarRefFirst;             // ConVarRef::Init's static 'bFirst'.
// Next check time (float) on the caller's object; also the extra time a dead
// player gets per check (the game's 3.0f constant at 0x9EA3C8).
constexpr ptrdiff_t IDLEKICK_NEXT_CHECK_OFFSET = 0x14;
constexpr float IDLEKICK_CHECK_INTERVAL = 3.0f;
constexpr float IDLEKICK_SECONDS_PER_MINUTE = 60.0f;

// CBasePlayer fields.
constexpr ptrdiff_t PLAYER_IS_REPLAY_OFFSET = 0x13AD;         // bool, the replay proxy (script method IsReplay, 0xC1740)
constexpr ptrdiff_t PLAYER_FULLY_CONNECTED_OFFSET = 0x2005;   // bool, set by 0x550850 with "FullyConnected" [INFERENCE: name]

constexpr char IDLEKICK_MATCHMAKING_CONVAR[] = "match_useMatchmaking";
constexpr char IDLEKICK_NPE_MAP[] = "mp_npe";
constexpr char IDLEKICK_REASON[] = "#DISCONNECT_IDLE";

// Players are entity indices 1..maxClients, at most one per client slot.
static_assert(MAX_CLIENTS_SDK >= MAX_CLIENTS_STOCK);

template<typename T>
static T& IdleKick_Field(CBaseEntity* const pEntity, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(reinterpret_cast<uint8*>(pEntity) + nOffset);
}

//-----------------------------------------------------------------------------
// Purpose: the game's inlined 'ConVarRef("match_useMatchmaking")': the found
//          variable, or s_EmptyConVar (clearing ConVarRef::Init's 'bFirst'
//          then, as the game does)
//-----------------------------------------------------------------------------
static ConVar* IdleKick_FindMatchmakingConVar()
{
	ICvar* const pCVar = static_cast<ICvar*>(*g_ppServerCVar);
	ConVar* pVar = nullptr;

	if (pCVar)
		pVar = pCVar->FindVar(IDLEKICK_MATCHMAKING_CONVAR);

	if (!pVar)
	{
		pVar = g_pServerEmptyConVar;

		if (pCVar || *g_pbServerConVarRefFirst)
			*g_pbServerConVarRefFirst = false;
	}

	return pVar;
}

//-----------------------------------------------------------------------------
// Purpose: replaces the idle kick check
// Input  : *thisptr - the caller (CServerGameDLL::GameFrame's object)
//-----------------------------------------------------------------------------
void CServerGameDLL::IdleKick_Think()
{
	auto* const thisptr = this;
	*reinterpret_cast<float*>(reinterpret_cast<uint8*>(thisptr) + IDLEKICK_NEXT_CHECK_OFFSET) =
		(*g_ppServerGameGlobals)->curtime + IDLEKICK_CHECK_INTERVAL;

	if (g_pIdleKickEnableConVar->GetInt() == 0)
		return;

	// ConVarRef::GetInt reads the found variable's own value.
	if (IdleKick_FindMatchmakingConVar()->m_Value.m_nValue == 0)
		return;

	// Live, fully connected players that are not the replay proxy.
	CBaseEntity* players[MAX_CLIENTS_SDK];
	int nPlayers = 0;

	for (int i = 1; i <= std::min((*g_ppServerGameGlobals)->maxClients, MAX_CLIENTS_SDK); i++)
	{
		CBaseEntity* const pPlayer = SvMaxPlayers_PlayerByIndex(i);

		if (!pPlayer || !pPlayer->IsPlayer())
			continue;

		if (IdleKick_Field<uint8>(pPlayer, PLAYER_IS_REPLAY_OFFSET) != 0 || IdleKick_Field<uint8>(pPlayer, PLAYER_FULLY_CONNECTED_OFFSET) == 0)
			continue;

		players[nPlayers++] = pPlayer;
	}

	if (nPlayers == 0)
		return;

	IVEngineServer* const pEngine = UTIL_GetServerEngine();

	// Dead players get extra time, except on the training map.
	const ConVar* pTimeoutVar;
	bool bDeadGrace;

	if (pEngine->IsPrivateMatch())
	{
		pTimeoutVar = g_pIdleKickTimePrivateMatchConVar;
		bDeadGrace = true;
	}
	else
	{
		const char* const pszMapName = (*g_ppServerGameGlobals)->mapname;

		if (_stricmp(pszMapName ? pszMapName : "", IDLEKICK_NPE_MAP) == 0)
		{
			pTimeoutVar = g_pIdleKickTimeNpeConVar;
			bDeadGrace = false;
		}
		else
		{
			pTimeoutVar = g_pIdleKickTimeConVar;
			bDeadGrace = true;
		}
	}

	const float flTimeout = pTimeoutVar->GetFloat() * IDLEKICK_SECONDS_PER_MINUTE;
	const float flMinAlive = g_pIdleKickMinAliveConVar->GetFloat();

	for (int i = 0; i < nPlayers; i++)
	{
		CBaseEntity* const pPlayer = players[i];
		float& flLastActive = IdleKick_Field<float>(pPlayer, PLAYER_LAST_ACTIVE_TIME_OFFSET);
		const float flIdle = (*g_ppServerGameGlobals)->curtime - flLastActive;

		if (bDeadGrace && !pPlayer->IsAlive() && flIdle > flTimeout - flMinAlive)
		{
			flLastActive += IDLEKICK_CHECK_INTERVAL;
			continue;
		}

		if (flIdle > flTimeout)
		{
			pEngine->DisconnectPlayer(SvMaxPlayers_EntityEdict(pPlayer), IDLEKICK_REASON);
		}
	}
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersIdleKick, [](CModule&)
{
	g_pIdleKickEnableConVar = g_ServerDll.Offset(0xB2FF20).RCast<ConVar*>();
	g_pIdleKickTimeConVar = g_ServerDll.Offset(0xB30060).RCast<ConVar*>();
	g_pIdleKickTimePrivateMatchConVar = g_ServerDll.Offset(0xB302A0).RCast<ConVar*>();
	g_pIdleKickTimeNpeConVar = g_ServerDll.Offset(0xB30490).RCast<ConVar*>();
	g_pIdleKickMinAliveConVar = g_ServerDll.Offset(0xB30160).RCast<ConVar*>();
	g_ppServerCVar = g_ServerDll.Offset(0xC3D140).RCast<void**>();
	g_pServerEmptyConVar = g_ServerDll.Offset(0xE0D4D0).RCast<ConVar*>();
	g_pbServerConVarRefFirst = g_ServerDll.Offset(0xC04238).RCast<bool*>();
	LogVarAdr("idleKick_enable", g_pIdleKickEnableConVar);
	LogVarAdr("idleKickTime_minutes", g_pIdleKickTimeConVar);
	LogVarAdr("idleKickTime_privatematch_game_minutes", g_pIdleKickTimePrivateMatchConVar);
	LogVarAdr("idleKickTime_npe_minutes", g_pIdleKickTimeNpeConVar);
	LogVarAdr("idleKickTime_min_alive_seconds", g_pIdleKickMinAliveConVar);
	LogVarAdr("g_pCVar", g_ppServerCVar);
	LogVarAdr("ConVarRef::s_EmptyConVar", g_pServerEmptyConVar);
	LogVarAdr("ConVarRef::Init bFirst", g_pbServerConVarRefFirst);
});

// Unconditional: the list covers every client slot in either mode.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VServerMaxPlayersIdleKickThink, "server_local.dll + 0x148A90 : 4C 8B DC 48 81 EC 28 01 00 00 48 8B 05 1F 86 AE 00 45 0F 29 4B 98", &v_IdleKick_Think, &CServerGameDLL::IdleKick_Think);
void CServerGameClients::ClientFullyConnect(void* pClients, edict_t* pEdict)
{
	CServerGameClients__ClientFullyConnect(pClients, pEdict);
}
ON_DLL_LOAD("server_local.dll", VBot, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x1499E0, "40 53 48 83 EC 20 F6 02 04 74 06 48 8B 5A 30 EB 02 33 DB").GetPtr(CServerGameClients__ClientFullyConnect);
	LogFunAdr("CServerGameClients::ClientFullyConnect", CServerGameClients__ClientFullyConnect);
});
