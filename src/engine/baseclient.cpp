//=============================================================================//
//
// Purpose: Connect-time checks on the server: R1Delta version gate, online
//          auth switch and player name sanitizer.
//
// Online auth: the original verifies an ES256 JWT from the master server
// (delta_server_auth_token), applies Discord id bans and renames players to
// their Discord name, but that code is compiled out there (JWT undefined), so
// what a host sees with delta_online_auth_enable 1 is that every remote
// client is refused. That is what is ported; the token verification, Discord
// id bans and username sync are not (see docs/re/network.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cvar.h"
#include "engine/fastdl.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/dynamic_weapons.h"
#include "engine/baseclient.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "engine/net_chan.h"
#include "core/limitstats.h"
#include "security/command_policy.h"
#include "security/guard.h"
#include "game/shared/persistentdata_server.h"
#include "game/shared/persistentdata_slots.h"
#include "engine/sv_mute.h"
#include "r1dversion.h"

static constexpr size_t PLAYER_NAME_MIN_LENGTH = 2;
static constexpr size_t PLAYER_NAME_MAX_LENGTH = 32;
static constexpr const char* PLAYER_NAME_DEFAULT = "unnamed";


//-----------------------------------------------------------------------------
// Convars (identical to the original's registration)
//-----------------------------------------------------------------------------
static ConVar delta_version("delta_version", R1D_VERSION, FCVAR_USERINFO | FCVAR_DONTRECORD, "R1Delta version number");
static ConVar delta_skip_version_check("delta_skip_version_check", "0", FCVAR_GAMEDLL, "Skip version check for connecting clients (sets server to dev mode)");
static ConVar delta_online_auth_enable("delta_online_auth_enable", "0", FCVAR_GAMEDLL, "Whether to use master server auth");
static ConVar delta_discord_username_sync("delta_discord_username_sync", "0", FCVAR_GAMEDLL, "Controls if player names are synced with Discord");
static ConVar delta_server_auth_token("delta_server_auth_token", "",
	FCVAR_USERINFO | FCVAR_SERVER_CANNOT_QUERY | FCVAR_DONTRECORD | FCVAR_PROTECTED | FCVAR_HIDDEN, "Per-server auth token");

//-----------------------------------------------------------------------------
// Purpose: finds a userinfo value the client sent
//-----------------------------------------------------------------------------
static const char* SV_FindConnectConVar(const CUtlVector<NET_SetConVar::cvar_t>* const pConVars, const char* const pszName)
{
	if (!pConVars)
		return nullptr;

	for (int i = 0; i < pConVars->Count(); i++)
	{
		const NET_SetConVar::cvar_t& var = (*pConVars)[i];

		if (strncmp(var.name, pszName, sizeof(var.name)) == 0)
			return var.value;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: parses "[v]major.minor[.hotfix]"
// Output : number of fields parsed
//-----------------------------------------------------------------------------
static int SV_ParseVersion(const char* const pszVersion, int& nMajor, int& nMinor, int& nHotfix)
{
	int nParsed = sscanf_s(pszVersion, "v%d.%d.%d", &nMajor, &nMinor, &nHotfix);
	if (nParsed < 2)
		nParsed = sscanf_s(pszVersion, "%d.%d.%d", &nMajor, &nMinor, &nHotfix);

	return nParsed;
}

//-----------------------------------------------------------------------------
// Purpose: the delta_version gate
// Output : false with the reject reason written when the client is refused
//-----------------------------------------------------------------------------
static bool SV_CheckClientVersion(const CUtlVector<NET_SetConVar::cvar_t>* const pConVars, char* const pszReject, const int nRejectLength)
{
	if (delta_skip_version_check.GetInt() != 0)
		return true;

	const char* const pszServerVersion = R1D_VERSION;
	const char* const pszClientVersion = SV_FindConnectConVar(pConVars, "delta_version");

	if (!pszClientVersion)
	{
		snprintf(pszReject, nRejectLength, "Client is missing delta_version. Please update R1Delta.");
		return false;
	}

	// A dev server accepts every client and a dev client joins every server.
	if (strcmp(pszServerVersion, "dev") == 0 || strcmp(pszClientVersion, "dev") == 0)
		return true;

	int nServerMajor = 0, nServerMinor = 0, nServerHotfix = 0;
	int nClientMajor = 0, nClientMinor = 0, nClientHotfix = 0;

	const int nServerParsed = SV_ParseVersion(pszServerVersion, nServerMajor, nServerMinor, nServerHotfix);
	const int nClientParsed = SV_ParseVersion(pszClientVersion, nClientMajor, nClientMinor, nClientHotfix);

	if (nServerParsed >= 2 && nClientParsed >= 2)
	{
		// major.minor must match; the client may run a newer hotfix.
		if (nServerMajor != nClientMajor || nServerMinor != nClientMinor)
		{
			snprintf(pszReject, nRejectLength, "Version mismatch: Server is running R1Delta %s, you have %s. Both must run the same R1Delta %d.%d release series.",
				pszServerVersion, pszClientVersion, nServerMajor, nServerMinor);
			return false;
		}

		if (nClientHotfix < nServerHotfix)
		{
			snprintf(pszReject, nRejectLength, "Version mismatch: Server is running R1Delta %s, you have %s. Please update your client.",
				pszServerVersion, pszClientVersion);
			return false;
		}

		return true;
	}

	// Non-standard version strings must match exactly.
	if (strcmp(pszServerVersion, pszClientVersion) != 0)
	{
		snprintf(pszReject, nRejectLength, "Version mismatch: Server is running R1Delta %s, you have %s.",
			pszServerVersion, pszClientVersion);
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the online auth switch
// Output : false with the reject reason written when the client is refused
//-----------------------------------------------------------------------------
static bool SV_CheckOnlineAuth(INetChannel* const pNetChannel, const CUtlVector<NET_SetConVar::cvar_t>* const pConVars,
	char* const pszReject, const int nRejectLength)
{
	if (delta_online_auth_enable.GetInt() != 1)
		return true;

	const char* pszAddress = "";
	if (pNetChannel)
	{
		pszAddress = pNetChannel->GetAddress();
	}

	// The host of a listen server joins its own server without a token.
	const bool bLoopback = !IsDedicated() && pszAddress &&
		(strcmp(pszAddress, "loopback") == 0 || strncmp(pszAddress, "[::1]", 5) == 0);

	if (bLoopback)
		return true;

	if (!SV_FindConnectConVar(pConVars, "delta_server_auth_token"))
	{
		snprintf(pszReject, nRejectLength, "%s", "Invalid ConVars in CBaseClient::Connect.");
		return false;
	}

	// Token verification is compiled out in the original; it refuses every
	// token with this reason.
	snprintf(pszReject, nRejectLength, "%s", "Discord support not enabled");
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: removes the entries of a connecting client's convar list that are
//          not userinfo (security/command_policy.h), keeping the order
//-----------------------------------------------------------------------------
static void SV_FilterConnectConVars(CUtlVector<NET_SetConVar::cvar_t>* const pConVars)
{
	if (!pConVars || Sec_GuardDisabled("connect_convars"))
		return;

	int nKept = 0;

	for (int i = 0; i < pConVars->Count(); i++)
	{
		NET_SetConVar::cvar_t& var = (*pConVars)[i];
		var.name[sizeof(var.name) - 1] = '\0';

		const ConVar* const pConVar = g_pCVar->FindVar(var.name);

		if (!SecConnect_KeepConVar(var.name, pConVar != nullptr, pConVar && pConVar->IsFlagSet(FCVAR_USERINFO)))
		{
			Sec_Refused("connect_convars", "connect convar '%.64s' dropped", var.name);
			continue;
		}

		if (nKept != i)
			(*pConVars)[nKept] = var;

		nKept++;
	}

	pConVars->RemoveMultipleFromTail(pConVars->Count() - nKept);
}

//-----------------------------------------------------------------------------
// Purpose: runs the R1Delta checks before the engine accepts the client
//-----------------------------------------------------------------------------
bool CBaseClient::Connect(IClient* thisptr, const char* pszName, int nUserID, void* pUnknown, INetChannel* pNetChannel,
	bool bFakePlayer, int nUnknown, CUtlVector<NET_SetConVar::cvar_t>* pConVars, char* pszRejectReason, int nRejectReasonLength)
{
	if (!bFakePlayer)
	{
		if (!SV_CheckClientVersion(pConVars, pszRejectReason, nRejectReasonLength) ||
			!SV_CheckOnlineAuth(pNetChannel, pConVars, pszRejectReason, nRejectReasonLength))
		{
			return false;
		}

		SV_FilterConnectConVars(pConVars);

		// DLC ownership (docs/re/dlc.md): a client without the current map's group is refused here, where its userinfo is in hand.
		if (!Dlc_CheckConnect(Dlc_MaskFromConnectConVars(pConVars), pszRejectReason, nRejectReasonLength))
			return false;

		// Signed-addon FastDL (docs/FASTDL.md): check before weapon-roster parity so a missing weapon addon downloads first.
		if (!FastDL_ServerCheckConnect(pNetChannel, pConVars, pszRejectReason, nRejectReasonLength))
			return false;

		// Weapon roster (scripts/weapon_manifest.txt): a client that registers other weapon classes would desync class IDs and entity creation.
		if (!DynamicWeapons_CheckConnect(SV_FindConnectConVar(pConVars, "delta_weapon_roster"), pszRejectReason, nRejectReasonLength))
			return false;
	}

	return CBaseClient__Connect(thisptr, pszName, nUserID, pUnknown, pNetChannel, bFakePlayer, nUnknown,
		pConVars, pszRejectReason, nRejectReasonLength);
}

//-----------------------------------------------------------------------------
// Purpose: tells whether a character may appear in a player name; the
//          others could break console commands, scripts or markup
//-----------------------------------------------------------------------------
static bool SV_IsNameCharacterAllowed(const char c)
{
	if (c < ' ' || c > '~')
		return false;

	switch (c)
	{
	case '"': case '\\': case '{': case '}': case '\'': case '`': case ';': case '/':
	case '*': case '<': case '>': case '&': case '|': case '$': case '!': case '?':
	case '+': case '%':
		return false;
	default:
		return true;
	}
}

//-----------------------------------------------------------------------------
// Purpose: sanitizes a player name before the engine stores it: printable
//          ASCII without command, script or markup characters, at most 32
//          characters; shorter than 2 or empty after filtering is "unnamed".
//          A muted player keeps the mute name (engine/sv_mute.h).
//-----------------------------------------------------------------------------
void CBaseClient::SetName(CBaseClient* const thisptr, const char* pszName)
{
	// UpdateUserSettings feeds the accepted userinfo back into SetName. A
	// collision prefix can take it past 32 bytes; don't truncate that echo
	// into a different request during changelevel.
	if (pszName && *pszName && strcmp(pszName, thisptr->m_Name) == 0)
	{
		Mute_SetName(thisptr, thisptr->m_Name);
		return;
	}

	const size_t nLength = pszName ? strlen(pszName) : 0;

	if (nLength < PLAYER_NAME_MIN_LENGTH)
	{
		Mute_SetName(thisptr, PLAYER_NAME_DEFAULT);
		return;
	}

	char szSanitized[PLAYER_NAME_MAX_LENGTH + 1];
	size_t nSanitized = 0;

	for (size_t i = 0; i < nLength && i < PLAYER_NAME_MAX_LENGTH; i++)
	{
		if (SV_IsNameCharacterAllowed(pszName[i]))
			szSanitized[nSanitized++] = pszName[i];
	}

	szSanitized[nSanitized] = '\0';
	Mute_SetName(thisptr, nSanitized ? szSanitized : PLAYER_NAME_DEFAULT);
}

///////////////////////////////////////////////////////////////////////////////

DECLARE_HOOK(VServerAuth_CBaseClient__Connect, "engine.dll + 0x13DA70 : 40 56 57 41 56 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 58", &CBaseClient__Connect, static_cast<decltype(CBaseClient__Connect)>(&CBaseClient::Connect));

DECLARE_HOOK(VServerAuth_CBaseClient__SetName, "engine.dll + 0x13D280 : 40 55 56 48 81 EC 48 01 00 00 48 8D B1 9C 00 00 00 48 8B E9 80 3E 00", &CBaseClient__SetName, static_cast<decltype(CBaseClient__SetName)>(&CBaseClient::SetName));
// What the engine's network id formatter returns for a human client.
static constexpr const char* SV_CLIENT_UNKNOWN_NETWORK_ID = "UNKNOWN";
//-----------------------------------------------------------------------------
// Purpose: reports a human client's platform_user_id as its network id
//-----------------------------------------------------------------------------
const char* CBaseClient::GetNetworkIDString(IClient* const thisptr)
{
	const char* const pszNetworkId = CBaseClient__GetNetworkIDString(thisptr);

	if (!pszNetworkId || strcmp(pszNetworkId, SV_CLIENT_UNKNOWN_NETWORK_ID) != 0)
		return pszNetworkId;

	const uint64 nPlatformUserId = CGameClient::FromIClient(thisptr)->GetPlatformUserId();

	if (!nPlatformUserId)
		return pszNetworkId;

	// Valid until the next call on the same thread, like the engine's own
	// static result buffer.
	thread_local char s_szNetworkId[24];
	snprintf(s_szNetworkId, sizeof(s_szNetworkId), "%llu", static_cast<unsigned long long>(nPlatformUserId));

	return s_szNetworkId;
}
DECLARE_HOOK(VSV_Client_CBaseClient__GetNetworkIDString, "engine.dll + 0x140CA0 : 48 89 5C 24 08 57 48 83 EC 40 48 8B 01 48 8D 3D ?? ?? ?? ?? 48 8B D9 48 3B C7", &CBaseClient__GetNetworkIDString, static_cast<decltype(CBaseClient__GetNetworkIDString)>(&CBaseClient::GetNetworkIDString));
//-----------------------------------------------------------------------------
// Purpose: records the size of each snapshot that was written
//-----------------------------------------------------------------------------
int CBaseClient::SendSnapshot(CBaseClient* const pClient, CServerClientFrame* const pFrame)
{
	const bool bFullUpdate = pClient->m_nDeltaTick < 0;
	const bool bFake = pClient->IsFakePlayer();
	const int nSlot = pClient->m_nClientSlot;

	const int nBytes = v_CBaseClient__SendSnapshot(pClient, pFrame);

	if (nBytes > 0)
	{
		const LimitStat_t stat = bFake
			? (bFullUpdate ? LimitStat_t::SNAPSHOT_FULL_BOT : LimitStat_t::SNAPSHOT_DELTA_BOT)
			: (bFullUpdate ? LimitStat_t::SNAPSHOT_FULL_CLIENT : LimitStat_t::SNAPSHOT_DELTA_CLIENT);

		LimitStats_Record(stat, nBytes, *g_pSnapshotBufferBytes, nSlot);
	}

	return nBytes;
}

ON_DLL_LOAD("engine.dll", VLimitStatsEngineBindings, [](CModule&)
{
	g_pSnapshotBufferBytes = Module_CheckedRVA(g_EngineDll, 0x13FDA4, "C7 44 24 48 00 71 02 00").Offset(4).RCast<const int32*>();
	LogVarAdr("g_pSnapshotBufferBytes", g_pSnapshotBufferBytes);
});

ON_DLL_LOAD("engine.dll", VLimitStatsEnginePatches, [](CModule&)
{
	if (!LimitStats_Enabled())
		return;

	LimitStats_Start();
});

DECLARE_HOOK(VLimitStatsEngine_v_CBaseClient__SendSnapshot, "engine.dll + 0x13FC80 : 40 53 55 57 41 55 41 57 48 81 EC F0 00 00 00", &v_CBaseClient__SendSnapshot, static_cast<decltype(v_CBaseClient__SendSnapshot)>(&CBaseClient::SendSnapshot), [] { return LimitStats_Enabled(); });
//-----------------------------------------------------------------------------
// Purpose: drops a slot's persistent data state when its connection closes
//-----------------------------------------------------------------------------
void CBaseClient::Clear(IClient* thisptr)
{
	const uint8* const pClient = reinterpret_cast<const uint8*>(thisptr);
	const uintp nNetChannel = reinterpret_cast<uintp>(FromIClient(thisptr)->GetNetChannel());
	const uint8* const pClients = MaxPlayers_GetClientSlots();

	if (nNetChannel && pClient >= pClients)
	{
		const size_t nOffset = static_cast<size_t>(pClient - pClients);

		if (nOffset % GAMECLIENT_SIZE == 0 && nOffset / GAMECLIENT_SIZE < static_cast<size_t>(PersistentDataSlots::kMaximumSupportedClients))
			PData_ServerOnClientCleared(static_cast<int>(nOffset / GAMECLIENT_SIZE));
	}

	if (FromIClient(thisptr)->m_Name[0])
		Mute_OnNameReleased();

	CBaseClient__Clear(thisptr);
}


DECLARE_HOOK(VPersistentNetClearClient, "engine.dll + 0x13CCD0 : 41 56 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40 48 89 6C 24", &CBaseClient__Clear, static_cast<decltype(CBaseClient__Clear)>(&CBaseClient::Clear));
