//=============================================================================//
//
// Purpose: Server-side game client voice, command, identity and connection
//          lifecycle integration, plus access to the current command issuer.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "engine/voiceserver_impl.h"
#include "engine/audio/valve_voice/voice.h"
#include "security/guard.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "game/shared/ffa_targeting.h"
#include <chrono>
#include <unordered_map>
#include "security/command_policy.h"
#include "engine/host.h"
#include "engine/host_transition_trace.h"
#include "engine/crash_notify.h"
#include "engine/net_chan.h"
#include "engine/sv_filter.h"
#include "engine/sv_mute.h"
#include "engine/baseserver.h"
#include "engine/dt_send_eng.h"
static constexpr const char* BAN_REFUSE_REASON = "Banned by server";







IClient* SV_GetHostClient()
{
	uint8* const pHostClient = *g_ppSvHostClient;
	return pHostClient ? static_cast<CGameClient*>(static_cast<void*>(pHostClient))->GetIClient() : nullptr;
}

const char* SV_GetCommandIssuerName()
{
	if (*g_pnSvCmdSource == static_cast<int>(cmd_source_t::kCommandSrcCode))
		return "Console";

	IClient* const pHostClient = SV_GetHostClient();
	return pHostClient ? pHostClient->GetClientName() : "Console";
}


///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSV_ClientBindings, [](CModule&)
{

	g_ppSvHostClient = g_EngineDll.Offset(0x22EFB90).RCast<uint8**>();
	g_pnSvCmdSource = g_EngineDll.Offset(0x22EF528).RCast<int*>();

	LogVarAdr("host_client", g_ppSvHostClient);
	LogVarAdr("cmd_source", g_pnSvCmdSource);

	// Defense-in-depth for the r1delta.wpatch player_connect IP leak fix:
	// always take the null-netchan branch so player_connect emits "address" = "none".
	CMemory pPlayerConnectAddr = Module_CheckedRVA(g_EngineDll, 0x142DD4,
		"48 8B 8F 68 04 00 00 48 85 C9 ?? 0B 48 8B 01 FF 50 08 48 8B F0 EB 07 48 8D 35");
	const uint8 nBranchOp = *pPlayerConnectAddr.Offset(10).RCast<const uint8*>();
	if (nBranchOp == 0x74)
		pPlayerConnectAddr.Offset(10).Patch({ 0xEB });
	else if (nBranchOp != 0xEB)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "player_connect branch byte at engine.dll+0x142DDE was 0x%02X, expected 0x74 or 0xEB\n", nBranchOp);
});

// Always deny legacy Source net_File requests on the server too so a client
// cannot probe UNC paths or open arbitrary server file handles.
DECLARE_HOOK(CGameClient_FileRequested,
	"engine.dll + 0x144930 : 48 8B 05 B9 CE 58 00 48 8B 89 68 04 00 00 83 78 64 00 48 8B 01 74 07 48 FF A0 58 01",
	[](auto& hook, void* pHandler, const char* pszFileName, unsigned int nTransferID, bool bIsReplayDemo) -> void
{
	if (Sec_GuardDisabled("net_file"))
	{
		hook.Original(pHandler, pszFileName, nTransferID, bIsReplayDemo);
		return;
	}
	Sec_Refused("net_file", "denied client file request '%.64s'", pszFileName ? pszFileName : "");
	void* const pNetChannel = *reinterpret_cast<void**>(reinterpret_cast<uint8*>(pHandler) + 0x468);
	if (pNetChannel)
	{
		using DenyFileFn = void(*)(void*, const char*, unsigned int, bool);
		void** const pVtable = *reinterpret_cast<void***>(pNetChannel);
		reinterpret_cast<DenyFileFn>(pVtable[0x160 / sizeof(void*)])(pNetChannel, pszFileName, nTransferID, bIsReplayDemo);
	}
});



static constexpr const char* SEC_GUARD_DURANGO_VOICE = "durango_voice";
static constexpr int FFA_SHARED_TEAM_FIRST = 2;
static constexpr int FFA_SHARED_TEAM_SECOND = 3;
static ConVar** g_ppHearPartnerCVar;
static bool(*v_SV_ClientsArePartners)(void* pClientA, void* pClientB);

static int GameClientVoice_ConVarInt(const char* const pszName)
{
	const ConVar* const pConVar = g_pCVar->FindVar(pszName);
	return pConVar ? pConVar->GetInt() : 0;
}

bool CGameClient::IsHearingClient(IClient* const pClient, const int nSlot)
{
	if (pClient->IsReplay())
		return true;

	const int nOwnSlot = pClient->GetPlayerSlot();
	CGameClient* const pThis = CGameClient::FromIClient(pClient);
	if (nSlot == nOwnSlot)
		return pThis->GetVoiceLoopback();
	if (nSlot < 0 || nSlot >= MaxPlayers_GetServerSlotCount())
		return false;

	uint8* const pOther = MaxPlayers_GetGameClients() + nSlot * GAMECLIENT_SIZE;
	if ((*g_ppHearPartnerCVar)->m_Value.m_nValue == 0 &&
		v_SV_ClientsArePartners(pThis, pOther))
		return false;
	if (nOwnSlot < 0 || nOwnSlot >= MAX_CLIENTS_SDK)
		return false;

	return VoiceServer_GetListenBit(nSlot, nOwnSlot);
}

void CGameClient::Inactivate(IClient* const pClient)
{
	CGameClient__Inactivate(pClient);
	VoiceServer_ClearListenMask(pClient);
}

void CGameClient::Clear(IClient* const pClient)
{
	CGameClient__Clear(pClient);
	VoiceServer_ClearListenMask(pClient);
}

bool CGameClient::ProcessVoiceData(IClientMessageHandler* const pHandler, CLC_VoiceData* const pMsg)
{
	// Native code reads unclamped into a 4104-byte stack buffer.
	if (pMsg->m_nLength < 0 || pMsg->m_nLength > VOICE_MAX_DATA_BYTES * 8)
		return false;

	IClient* const pSender = CBaseClient::ClientFromMessageHandler(pHandler);

	// A muted player's voice goes to nobody.
	if (Mute_IsClientMuted(pSender))
		return true;

	if (GameClientVoice_ConVarInt("sv_alltalk") == 0)
	{
		const int nTeam = CGameClient::FromIClient(pSender)->GetTeamNumber();
		if (FFA_IsServerFfaBased() && (nTeam == FFA_SHARED_TEAM_FIRST || nTeam == FFA_SHARED_TEAM_SECOND))
			return true;
		return CGameClient__ProcessVoiceData(pHandler, pMsg);
	}
	if (GameClientVoice_ConVarInt("sv_voiceenable") == 0)
		return CGameClient__ProcessVoiceData(pHandler, pMsg);

	alignas(4) uint8 data[VOICE_MAX_DATA_BYTES];
	pMsg->m_DataIn.ReadBits(data, pMsg->m_nLength);
	if (pMsg->m_DataIn.IsOverflowed())
		return false;

	SV_BroadcastVoiceDataAllTalk(pSender, data, (pMsg->m_nLength + 7) / 8, pMsg->m_xuid);
	return true;
}

bool CGameClient::ProcessDurangoVoiceData(IClientMessageHandler* const pHandler, CLC_DurangoVoiceData* const pMsg)
{
	if (Sec_GuardDisabled(SEC_GUARD_DURANGO_VOICE))
		return CGameClient__ProcessDurangoVoiceData(pHandler, pMsg);

	Sec_Refused(SEC_GUARD_DURANGO_VOICE, "Durango voice message of %d bits", pMsg->m_nLength);
	CNetChan* const pChannel = pMsg->GetNetChannel();
	if (pChannel)
		pChannel->AbortMessageProcessing("Durango voice messages are not accepted");
	return false;
}

// Original mixed VMaxPlayersVoiceBindings remains in voiceserver_impl.cpp;
// original mixed VSecVoiceBindings remains with common/netmessages.cpp helpers.
// No external callback depended on either mixed tag. These binding-only
// callbacks have no producer dependency; hooks attach after all engine callbacks.
ON_DLL_LOAD("engine.dll", VGameClientVoiceBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x141750, "48 89 5C 24 10 57 48 83 EC 20 48 8B DA 48 8B F9 48 85 D2 75").GetPtr(v_SV_ClientsArePartners);
	g_ppHearPartnerCVar = g_EngineDll.Offset(0x6D1890).RCast<ConVar**>();
	LogFunAdr("SV_ClientsArePartners", v_SV_ClientsArePartners);
});


DECLARE_HOOK(VMaxPlayersVoice_CGameClient__IsHearingClient, "engine.dll + 0x1430E0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B 01 48 8D", &CGameClient__IsHearingClient, static_cast<decltype(CGameClient__IsHearingClient)>(&CGameClient::IsHearingClient));
DECLARE_HOOK(VMaxPlayersVoice_CGameClient__Inactivate, "engine.dll + 0x1431E0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B 41 58 48 8B F9 48 85 C0", &CGameClient__Inactivate, static_cast<decltype(CGameClient__Inactivate)>(&CGameClient::Inactivate));
DECLARE_HOOK(VMaxPlayersVoice_CGameClient__Clear, "engine.dll + 0x143300 : 48 89 5C 24 08 57 48 83 EC 20 80 B9 20 04 00 00 00 48 8B D9", &CGameClient__Clear, static_cast<decltype(CGameClient__Clear)>(&CGameClient::Clear));
DECLARE_HOOK(VSecVoice_CGameClient__ProcessVoiceData, "engine.dll + 0x1426D0 : 48 89 5C 24 08 57 B8 20 10 00 00 E8 10 AA 35 00 48 2B E0 44 8B 42 20", &CGameClient__ProcessVoiceData, static_cast<decltype(CGameClient__ProcessVoiceData)>(&CGameClient::ProcessVoiceData));
DECLARE_HOOK(VSecVoice_CGameClient__ProcessDurangoVoiceData, "engine.dll + 0x142760 : 48 89 5C 24 08 57 B8 40 10 00 00 E8 ?? ?? ?? ?? 48 2B E0 44 8B 42 20", &CGameClient__ProcessDurangoVoiceData, static_cast<decltype(CGameClient__ProcessDurangoVoiceData)>(&CGameClient::ProcessDurangoVoiceData));
static constexpr const char* SEC_STRINGCMD_RATE = "stringcmd_rate";
static constexpr const char* SEC_STRINGCMD_SIGNON = "stringcmd_signon";
static constexpr const char* SEC_STRINGCMD_ALLOWLIST = "stringcmd_allowlist";

// Rate state per client object; reset when the slot gets a new channel.
struct SecClientRate_t
{
	INetChannel* m_pNetChannel;
	SecTokenBucket_t m_Bucket;
};
static std::unordered_map<const IClient*, SecClientRate_t> s_ClientRates;


static double SecStringCmd_Now(void)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}


//-----------------------------------------------------------------------------
// Purpose: true when the command name resolves to a command the engine runs
//          before the game DLL: its client list or an FCVAR_GAMEDLL command
//-----------------------------------------------------------------------------
static bool SecStringCmd_IsEngineDispatched(const char* const pszName)
{
	for (const char* const* ppszName = g_ppszEngineClientCommands; *ppszName; ppszName++)
	{
		if (_stricmp(*ppszName, pszName) == 0)
			return true;
	}

	const ConCommandBase* const pBase = g_pCVar->FindCommandBase(pszName);
	return pBase && pBase->IsCommand() && pBase->IsFlagSet(FCVAR_GAMEDLL);
}

//-----------------------------------------------------------------------------
// Purpose: applies the rate limit, the signon rule and the allow-list
// Output : true when the command was handled (refused or run)
//-----------------------------------------------------------------------------
bool CGameClient::ExecuteStringCommand(IClient* thisptr, const char* pszCommand)
{
	// Per-session crash token, set up once after signon. Consumed before the
	// loopback and string-command policy checks so loopback clients and the
	// first post-connect command are covered too.
	if (pszCommand && CrashNotify_HandleClientCommand(thisptr, pszCommand))
		return true;

	INetChannel* const pNetChannel = thisptr->GetNetChannel();

	if (!pszCommand || (pNetChannel && pNetChannel->IsLoopback()))
		return CGameClient__ExecuteStringCommand(thisptr, pszCommand);

	if (!Sec_GuardDisabled(SEC_STRINGCMD_RATE))
	{
		SecClientRate_t& rate = s_ClientRates[thisptr];

		if (rate.m_pNetChannel != pNetChannel)
			rate = { pNetChannel, {} };

		if (!SecTokenBucket_Take(rate.m_Bucket, SecStringCmd_Now(), STRINGCMD_RATE_PER_SECOND, STRINGCMD_BURST))
		{
			Sec_Refused(SEC_STRINGCMD_RATE, "client string command over %.0f/s: '%.64s'", STRINGCMD_RATE_PER_SECOND, pszCommand);
			return true;
		}
	}

	if (!Sec_GuardDisabled(SEC_STRINGCMD_SIGNON) && !thisptr->IsActive())
	{
		Sec_Refused(SEC_STRINGCMD_SIGNON, "client string command before signon: '%.64s'", pszCommand);
		return true;
	}

	if (!Sec_GuardDisabled(SEC_STRINGCMD_ALLOWLIST))
	{
		std::string svName;

		if (SecCmd_FirstToken(pszCommand, strlen(pszCommand), svName)
			&& SecStringCmd_IsEngineDispatched(svName.c_str()) && !SecStringCmd_IsCommandAllowed(svName.c_str()))
		{
			Sec_Refused(SEC_STRINGCMD_ALLOWLIST, "client command '%.64s'", pszCommand);
			return true;
		}
	}

	return CGameClient__ExecuteStringCommand(thisptr, pszCommand);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSecStringCmdBindings, [](CModule&)
{

	g_ppszEngineClientCommands = g_EngineDll.Offset(0x5220C0).RCast<const char* const*>();

	LogVarAdr("g_ppszEngineClientCommands", g_ppszEngineClientCommands);
});

DECLARE_HOOK(VSecStringCmd_CGameClient__ExecuteStringCommand, "engine.dll + 0x144540 : 48 89 5C 24 10 48 89 74 24 18 57 48 81 EC 30 06 00 00 48 8B FA", &CGameClient__ExecuteStringCommand, static_cast<decltype(CGameClient__ExecuteStringCommand)>(&CGameClient::ExecuteStringCommand));

// The native split-screen linker at +0x141940 collects matches in a 20-entry
// stack array. Keep its exact parent/host policy with storage for every slot.
void CGameClient::LinkSplitScreenClients()
{
	const uint64 nId = GetPlatformUserId();
	if (!nId || IsSplitScreenPending() || GetParentPlatformUserId())
		return;
	CGameClient* matches[MAX_CLIENTS_SDK];
	int nMatches = 0;
	const int nSlots = MaxPlayers_GetServerSlotCount();
	for (int i = 0; i < nSlots; i++)
	{
		auto* const pClient = reinterpret_cast<CGameClient*>(MaxPlayers_GetGameClients() + i * GAMECLIENT_SIZE);
		IClient* const pIClient = pClient->GetIClient();
		if (pClient == this || !pIClient->IsConnected() || pClient->IsSplitScreenLinkExcluded())
			continue;
		if (pIClient->IsFakeClient() || pClient->GetParentPlatformUserId() != nId)
			continue;
		matches[nMatches++] = pClient;
	}
	if (nMatches > 1)
	{
		const uint64 nHostId = matches[0]->GetPlatformUserId();
		for (int i = 0; i < nMatches; i++)
			matches[i]->SetParentPlatformUserId(matches[i]->GetPlatformUserId() == nHostId ? 0 : nHostId);
	}
	else if (nMatches == 1)
		matches[0]->SetParentPlatformUserId(0);
	else
		return;
	g_pServer->UpdateSplitScreenLinks();
}

DECLARE_HOOK(VMaxPlayersLists_CGameClient__LinkSplitScreenClients, "engine.dll + 0x141940 : 48 8B C4 55 41 57 48 81 EC D8 00 00 00 4C 8B B9 B8 B8 02 00", &CGameClient__LinkSplitScreenClients, &CGameClient::LinkSplitScreenClients);
//-----------------------------------------------------------------------------
// Players to drop on the next frame because their platform_user_id is banned
//-----------------------------------------------------------------------------
struct BannedConnection_t
{
	IClient* m_pClient;
	int      m_nUserID;
};

static std::vector<BannedConnection_t> s_BannedConnections;

//-----------------------------------------------------------------------------
// Purpose: notes a connecting player whose platform_user_id is banned
//
// This runs inside CBaseClient::Connect, which still sets the client up after
// it returns, so the player is dropped on the next frame.
//-----------------------------------------------------------------------------
int64 CGameClient::ReadPlatformUserId()
{
	CGameClient* const thisptr = this;
	const int64 nResult = CGameClient__ReadPlatformUserId(thisptr);

	IClient* const pClient = thisptr->GetIClient();
	const uint64 nPlatformUserId = thisptr->GetPlatformUserId();

	if (nPlatformUserId && BanList_IsPlatformUserBanned(nPlatformUserId))
		s_BannedConnections.push_back({ pClient, pClient->GetUserID() });

	Mute_OnPlatformUserIdRead(pClient);

	return nResult;
}

//-----------------------------------------------------------------------------
// Purpose: drops the banned players noted since the last frame
//-----------------------------------------------------------------------------
static void SV_Bans_Frame(const double flRealTime)
{
	NOTE_UNUSED(flRealTime);

	if (s_BannedConnections.empty())
		return;

	for (const BannedConnection_t& connection : s_BannedConnections)
	{
		IClient* const pClient = connection.m_pClient;

		// The slot may have been freed or reused since.
		if (!pClient->IsConnected() || pClient->GetUserID() != connection.m_nUserID)
			continue;

		Msg(eDLL_T::ENGINE, "Refusing \"%s\" (userid %d, %s): the unique id is banned.\n",
			pClient->GetClientName(), connection.m_nUserID, pClient->GetNetworkIDString());
		pClient->Disconnect(SV_CLIENT_DISCONNECT_REASON_ADMIN, "%s", BAN_REFUSE_REASON);
	}

	s_BannedConnections.clear();
}

///////////////////////////////////////////////////////////////////////////////

ON_DLL_LOAD_RELIESON("engine.dll", VSV_BansPatches, VNetworkSystemPatches, [](CModule&)
{
	Host_AddFrameCallback(&SV_Bans_Frame);
});

DECLARE_HOOK(VSV_Bans_CGameClient__ReadPlatformUserId, "engine.dll + 0x141B60 : 48 89 74 24 20 57 48 83 EC 20 48 8B F9 48 89 6C 24 38 48 8B 89 10 04 00 00", &CGameClient__ReadPlatformUserId, &CGameClient::ReadPlatformUserId);

static bool(*CGameClient__SendSignonData)(CGameClient*);

bool CGameClient::SendSignonData(CGameClient* pClient)
{
	const CRC32_t nServerCRC = SendTable_GetCRC();
	const CRC32_t nClientCRC = pClient->m_nSendtableCRC;
	if (nServerCRC && !pClient->m_DataBlockSender.m_sending)
	{
		if (nClientCRC == nServerCRC)
		{
			Msg(eDLL_T::SERVER, "Client send table CRC %08X matches: the signon leaves the tables out\n", nClientCRC);
		}
		else
		{
			const CGameServer* const pServer = static_cast<const CGameServer*>(g_pServer);
			Msg(eDLL_T::SERVER, "Client send table CRC %08X differs from the server's %08X: the signon carries the tables (%d bytes)\n",
				nClientCRC, nServerCRC, pServer->m_FullSendTables.GetNumBytesWritten());
		}
	}
	const bool bProfile = HostTransition_ProfileEnabled();
	const auto profileStart = bProfile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	const bool bResult = CGameClient__SendSignonData(pClient);
	if (bProfile)
	{
		const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - profileStart).count();
		HostTransition_ProfileMarkMs("client-send-signon-data", flMs, bResult ? "ok" : "failed");
	}
	return bResult;
}

DECLARE_HOOK(CGameClient_SendSignonData,
	"engine.dll + 0x143DD0 : 48 8B C4 55 57 41 56 48 8D A8 08 FF FF FF 48 81 EC E0 01 00 00",
	&CGameClient__SendSignonData, static_cast<decltype(CGameClient__SendSignonData)>(&CGameClient::SendSignonData));
