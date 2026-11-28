//=============================================================================//
//
// Purpose: TEAM_COUNT_SDK teams (public/engine/maxteams.h) in engine.dll.
//
// The stock engine sizes every per-team table for 19 teams (its slot count)
// and never bounds a team number (docs/re/teams.md). This file moves or
// guards each of them:
//
//  - CBaseServer::m_nTeamJoinValues, int[19] at sv+0x33EE5C: written by
//    ConnectClient (+0x134D32) with the picked team, never read. Moved.
//  - CBaseServer::m_bTeamHasNoActiveClient, bool[19] at sv+0x33EEA8: written
//    by +0x134E20 (+0x134E4C read, +0x134ED8 write) with the game team on
//    client activation, disconnect and refresh; read for teams 2 and 3 by
//    ConnectClient (+0x134869, +0x134872). Teams 24..31 wrote into the
//    pointer of the next member, m_QueuedForDisconnect. Moved; +0x134E20 is
//    guarded against team numbers outside the SDK array.
//  - Per-team names {float time; char name[0x100]}[19] at sv+0x33EFB0 (names
//    from RVA 0x2998504): read by ConnectClient (+0x134D45, sends
//    match_myHashtag) and server activation (+0x152E31, loop count
//    +0x152E5E; passes each to the game DLL's vfunc +0x1E0, SetTeamName),
//    written by IVEngineServer::SetPlayerHashtag (+0x15F110) through
//    sv-relative operands. Names moved, loop count TEAM_COUNT_SDK,
//    SetPlayerHashtag reimplemented on the moved table. The time stamp was
//    write-only (+0x15F234, the only operand that reaches it) and is dropped.
//  - The team pick SV_PickTeam (+0x5A1F0) and its helpers (+0x58CA0,
//    +0x58E30, +0x59000, +0x59270) count clients per CGameClient
//    m_nInitialTeam in int[19] stack arrays. Reimplemented with
//    TEAM_COUNT_SDK counts; the party balancer path still runs the native
//    code (it assigns teams 2/3 or the party's team and has no per-team table).
//  - Matchmaking reports with CGameClient* members[19][19] stack tables
//    (+0x584A0, +0x58AD0, +0x5A4A0, +0x5B400; a team of 19 or more writes over
//    the return address) and int[19] counts (+0x5AAA0, +0x5AE10): the native
//    function runs only when every client's team and team size fits those
//    tables, otherwise the call is skipped. They print nothing (+0x58AD0) or
//    build HTTP requests for Respawn's matchmaking and stats services.
//
// Patched in every process, like the 64-player patches.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "common/netmessages.h"
#include "public/engine/maxteams.h"
#include "public/engine/maxplayers.h"
#include "engine/server/sv_server.h"
#include "engine/server/vengineserver_impl.h"

static_assert(TEAM_COUNT_SDK <= 127, "the activation loop count is a sign-extended imm8");
static_assert(offsetof(CBaseClient, m_nInitialTeam) == 0x4724);
static_assert(offsetof(CBaseClient, m_nTeamNumber) == 0x300);

//-----------------------------------------------------------------------------
// Per-team storage
//-----------------------------------------------------------------------------
// A stock name entry is a float time stamp followed by the name; native code
// steps through the names by the entry size (ConnectClient +0x134D3E, server
// activation +0x152E57), so the moved names keep that stride.
static constexpr size_t TEAM_NAME_BYTES = 0x100;
static constexpr size_t TEAM_NAME_ENTRY_BYTES = 0x104;

// Stock RVAs the moved operands reach.
static constexpr uint64 SV_TEAM_JOIN_VALUES_RVA = CGameServer::NATIVE_RVA + offsetof(CBaseServer, m_nTeamJoinValues);
static constexpr uint64 SV_TEAM_NO_ACTIVE_CLIENT_RVA = CGameServer::NATIVE_RVA + offsetof(CBaseServer, m_bTeamHasNoActiveClient);
static constexpr uint64 SV_TEAM_NAMES_RVA = 0x2998504; // sv+0x33EFB4: name of team 0
static_assert(SV_TEAM_JOIN_VALUES_RVA == 0x29983AC);
static_assert(SV_TEAM_NO_ACTIVE_CLIENT_RVA == 0x29983F8);

// SDK-owned storage near engine.dll that the moved operands address.
struct MaxTeamsEngineData_t
{
	int32 m_nTeamJoinValues[TEAM_COUNT_SDK];
	bool m_bTeamHasNoActiveClient[TEAM_COUNT_SDK];
	char m_TeamNames[TEAM_COUNT_SDK][TEAM_NAME_ENTRY_BYTES];
};

static MaxTeamsEngineData_t* s_pMaxTeamsEngineData = nullptr;

enum MaxTeamsStorage_t : uint8
{
	MAXTEAMS_JOIN_VALUES,
	MAXTEAMS_NO_ACTIVE_CLIENT,
	MAXTEAMS_NAMES,
};

enum MaxTeamsOperandBase_t : uint8
{
	MAXTEAMS_BASE_SV,  // disp32 is an offset from &sv (the instruction's base register holds &sv).
	MAXTEAMS_BASE_RIP, // disp32 is RIP-relative.
};

struct MaxTeamsDispSite_t
{
	uint32 m_nRVA;
	uint8 m_nDispOffset;
	uint8 m_Bytes[8];             // Original instruction.
	uint8 m_nLength;
	MaxTeamsOperandBase_t m_eBase;
	uint64 m_nStockTargetRVA;     // Address the stock operand reaches (team 0, or m_nTeam).
	MaxTeamsStorage_t m_eStorage;
	uint8 m_nTeam;                // Element the operand addresses without an index register.
};

// Every reference to the three stock tables (operand scans of .text over
// sv+0x33EE5C..0x33EEBF and RVA 0x2998500..0x299984C, docs/re/teams.md).
static const MaxTeamsDispSite_t s_MaxTeamsDispSites[] =
{
	// ConnectClient +0x1341C0: mov [rdi+rcx*4+33EE5Ch], eax (rdi = &sv, rcx = picked team).
	{ 0x134D32, 3, { 0x89, 0x84, 0x8F, 0x5C, 0xEE, 0x33, 0x00 }, 7, MAXTEAMS_BASE_SV, SV_TEAM_JOIN_VALUES_RVA, MAXTEAMS_JOIN_VALUES, 0 },
	// +0x134E20: movzx ebp, byte [r14+33EEA8h] and mov [r14+33EEA8h], sil (r14 = &sv + team).
	{ 0x134E4C, 4, { 0x41, 0x0F, 0xB6, 0xAE, 0xA8, 0xEE, 0x33, 0x00 }, 8, MAXTEAMS_BASE_SV, SV_TEAM_NO_ACTIVE_CLIENT_RVA, MAXTEAMS_NO_ACTIVE_CLIENT, 0 },
	{ 0x134ED8, 3, { 0x41, 0x88, 0xB6, 0xA8, 0xEE, 0x33, 0x00 }, 7, MAXTEAMS_BASE_SV, SV_TEAM_NO_ACTIVE_CLIENT_RVA, MAXTEAMS_NO_ACTIVE_CLIENT, 0 },
	// ConnectClient: cmp [teams 2 and 3], r14b.
	{ 0x134869, 3, { 0x44, 0x38, 0x35, 0x8A, 0x3B, 0x86, 0x02 }, 7, MAXTEAMS_BASE_RIP, SV_TEAM_NO_ACTIVE_CLIENT_RVA + 2, MAXTEAMS_NO_ACTIVE_CLIENT, 2 },
	{ 0x134872, 3, { 0x44, 0x38, 0x35, 0x82, 0x3B, 0x86, 0x02 }, 7, MAXTEAMS_BASE_RIP, SV_TEAM_NO_ACTIVE_CLIENT_RVA + 3, MAXTEAMS_NO_ACTIVE_CLIENT, 3 },
	// lea rax, names (ConnectClient, match_myHashtag) and lea rdi, names (server activation).
	{ 0x134D45, 3, { 0x48, 0x8D, 0x05, 0xB8, 0x37, 0x86, 0x02 }, 7, MAXTEAMS_BASE_RIP, SV_TEAM_NAMES_RVA, MAXTEAMS_NAMES, 0 },
	{ 0x152E31, 3, { 0x48, 0x8D, 0x3D, 0xCC, 0x56, 0x84, 0x02 }, 7, MAXTEAMS_BASE_RIP, SV_TEAM_NAMES_RVA, MAXTEAMS_NAMES, 0 },
};

// Server activation +0x152B70: cmp ebx, 13h, the count of the loop that passes
// every team name to the game DLL (SetTeamName ignores teams past its own count).
static constexpr uint64 SV_ACTIVATE_TEAM_NAME_LOOP_RVA = 0x152E5E;
static const uint8 s_MaxTeamsNameLoopBytes[] = { 0x83, 0xFB, 0x13 };
static constexpr size_t SV_ACTIVATE_TEAM_NAME_LOOP_IMM = 2;

//-----------------------------------------------------------------------------
// Native bindings and globals
//-----------------------------------------------------------------------------
// Connected client whose m_platformUserId is the argument (null for 0).
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
static CGameClient* (*v_SV_FindClientByPlatformId)(uint64);
// Playlist var "maxteams"; 2 when missing or not positive.
static int (*v_SV_GetPlaylistMaxTeams)();

static ConVar* s_pMaxTeamsLobbyTypeConVar;     // sv_lobbyType (0x6C1B50)
static const uint8* s_pMaxTeamsPrivateMatch;   // 0x2A8EE1F: the playlist is "private_match" (playlists.cpp +0x1A249D)
static const uint8* s_pMaxTeamsPartyDediOnly;  // 0x1ED9129: -partyDediOnly (+0x5835F)
static uint8* s_pMaxTeamsRebalancePending;     // 0x1ED912E: [INFERENCE] teams changed, a party rebalance (+0x5A170) is due

// The engine picks among teams 2 .. maxteams+1.
static constexpr int SV_PICKTEAM_FIRST_TEAM = 2;
// [INFERENCE] TEAM_MILITIA: the stock result for spectators and for maxteams 1.
static constexpr int SV_PICKTEAM_FALLBACK_TEAM = 3;

// Stock matchmaking stack tables: CGameClient* members[19][19] (row = team)
// and int perTeam[19].
static constexpr int MAXTEAMS_STOCK_TABLE_TEAMS = TEAM_ARRAY_ENGINE_STOCK;
static constexpr int MAXTEAMS_STOCK_TABLE_ROW = MAX_CLIENTS_STOCK;

static bool MaxTeams_IsValidTeam(const int nTeam)
{
	return nTeam >= 0 && nTeam < TEAM_COUNT_SDK;
}

static int MaxTeams_RandomInt(const int nMin, const int nMax)
{
	static int (*const s_pfnRandomInt)(int, int) = g_VstdlibDll.GetExportedSymbol("RandomInt").RCast<int(*)(int, int)>();

	if (!s_pfnRandomInt)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "vstdlib.dll does not export RandomInt\n");

	return s_pfnRandomInt(nMin, nMax);
}

//-----------------------------------------------------------------------------
// Purpose: new disp32 of a moved operand; fatal when it does not fit
//-----------------------------------------------------------------------------
static void MaxTeams_PatchDisp(const MaxTeamsDispSite_t& site, const void* const pNew)
{
	int32 nOld;
	memcpy(&nOld, site.m_Bytes + site.m_nDispOffset, sizeof(nOld));

	// The table row must describe the stock operand it moves.
	const uint64 nStockTarget = (site.m_eBase == MAXTEAMS_BASE_RIP)
		? uint64(int64(site.m_nRVA) + site.m_nLength + nOld)
		: uint64(int64(CGameServer::NATIVE_RVA) + nOld);

	if (nStockTarget != site.m_nStockTargetRVA)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxTeams: engine.dll+0x%X addresses +0x%llX, not +0x%llX\n",
			site.m_nRVA, nStockTarget, site.m_nStockTargetRVA);
	}

	const int64 nNew = int64(nOld) + int64(reinterpret_cast<uintp>(pNew)) - int64(g_EngineDll.GetModuleBase() + site.m_nStockTargetRVA);

	if (nNew < INT32_MIN || nNew > INT32_MAX)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxTeams: displacement at engine.dll+0x%X does not fit 32 bits after the move (%lld)\n",
			site.m_nRVA, nNew);
	}

	const int32 nNew32 = static_cast<int32>(nNew);
	uint8 newBytes[sizeof(site.m_Bytes)];
	memcpy(newBytes, site.m_Bytes, site.m_nLength);
	memcpy(newBytes + site.m_nDispOffset, &nNew32, sizeof(nNew32));

	MaxPlayers_WriteBytes(g_EngineDll, site.m_nRVA, newBytes, site.m_nLength);
}

//-----------------------------------------------------------------------------
// Purpose: moves the per-team tables and raises the name loop count
//-----------------------------------------------------------------------------
static void MaxTeams_MoveTeamTables()
{
	s_pMaxTeamsEngineData = reinterpret_cast<MaxTeamsEngineData_t*>(
		MaxPlayers_AllocNearModule(g_EngineDll, sizeof(MaxTeamsEngineData_t), PAGE_READWRITE));

	if (!s_pMaxTeamsEngineData)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxTeams: no memory near engine.dll for the per-team tables\n");

	for (const MaxTeamsDispSite_t& site : s_MaxTeamsDispSites)
	{
		MaxPlayers_CheckBytes(g_EngineDll, site.m_nRVA, site.m_Bytes, site.m_nLength, "per-team table reference");

		const void* pNew = nullptr;

		switch (site.m_eStorage)
		{
		case MAXTEAMS_JOIN_VALUES: pNew = &s_pMaxTeamsEngineData->m_nTeamJoinValues[site.m_nTeam]; break;
		case MAXTEAMS_NO_ACTIVE_CLIENT: pNew = &s_pMaxTeamsEngineData->m_bTeamHasNoActiveClient[site.m_nTeam]; break;
		case MAXTEAMS_NAMES: pNew = s_pMaxTeamsEngineData->m_TeamNames[site.m_nTeam]; break;
		default: Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxTeams: per-team site engine.dll+0x%X has no target\n", site.m_nRVA);
		}

		MaxTeams_PatchDisp(site, pNew);
	}

	MaxPlayers_CheckBytes(g_EngineDll, SV_ACTIVATE_TEAM_NAME_LOOP_RVA, s_MaxTeamsNameLoopBytes, sizeof(s_MaxTeamsNameLoopBytes), "team name loop count");
	const uint8 nCount = uint8(TEAM_COUNT_SDK);
	MaxPlayers_WriteBytes(g_EngineDll, SV_ACTIVATE_TEAM_NAME_LOOP_RVA + SV_ACTIVATE_TEAM_NAME_LOOP_IMM, &nCount, sizeof(nCount));

	DevMsg(eDLL_T::ENGINE, "MaxTeams: %d teams, per-team tables at %p\n", TEAM_COUNT_SDK, s_pMaxTeamsEngineData);
}

//-----------------------------------------------------------------------------
// Client counts per team
//-----------------------------------------------------------------------------
// Clients per m_nInitialTeam as the stock team pick counts them: connected
// and not excluded (IClient+0x437); teams outside the SDK range are ignored.
static void MaxTeams_CountInitialTeams(int (&nCounts)[TEAM_COUNT_SDK])
{
	memset(nCounts, 0, sizeof(nCounts));

	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);
		const CGameClient* const pGameClient = CGameClient::FromIClient(pClient);

		if (!pClient->IsConnected() || pGameClient->IsSplitScreenLinkExcluded())
			continue;

		if (MaxTeams_IsValidTeam(pGameClient->m_nInitialTeam))
			nCounts[pGameClient->m_nInitialTeam]++;
	}
}

// Teams the pick uses: playlist "maxteams", limited to the SDK range.
static int MaxTeams_GetPickTeamCount()
{
	const int nTeams = v_SV_GetPlaylistMaxTeams();
	return nTeams < TEAM_COUNT_SDK - SV_PICKTEAM_FIRST_TEAM ? nTeams : TEAM_COUNT_SDK - SV_PICKTEAM_FIRST_TEAM;
}

//-----------------------------------------------------------------------------
// Purpose: team for a client without a party, as +0x58E30: a random empty
//          team while one is empty (+0x59000, +0x58CA0), else a random team
//          among the least populated
//-----------------------------------------------------------------------------
static int MaxTeams_PickLeastPopulatedTeam()
{
	int nCounts[TEAM_COUNT_SDK];
	MaxTeams_CountInitialTeams(nCounts);

	const int nTeams = MaxTeams_GetPickTeamCount();
	const int nEnd = SV_PICKTEAM_FIRST_TEAM + nTeams;

	int nCandidates[TEAM_COUNT_SDK];
	int nCandidateCount = 0;

	for (int nTeam = SV_PICKTEAM_FIRST_TEAM; nTeam < nEnd; nTeam++)
	{
		if (nCounts[nTeam] == 0)
			nCandidates[nCandidateCount++] = nTeam;
	}

	// Stock: when no team is empty here it runs +0x58AD0, which has no
	// effect, and continues with the least populated teams.
	if (nCandidateCount > 0)
		return nCandidates[MaxTeams_RandomInt(0, nCandidateCount - 1)];

	// Stock starts the minimum at 19 (+0x58F60), so with 19 or more clients on
	// every team it found no team and returned team 0; the SDK has 64 slots.
	int nMinimum = INT32_MAX;

	for (int nTeam = SV_PICKTEAM_FIRST_TEAM; nTeam < nEnd; nTeam++)
	{
		if (nCounts[nTeam] < nMinimum)
		{
			nMinimum = nCounts[nTeam];
			nCandidateCount = 0;
		}

		if (nCounts[nTeam] == nMinimum)
			nCandidates[nCandidateCount++] = nTeam;
	}

	return nCandidates[MaxTeams_RandomInt(0, nCandidateCount - 1)];
}

//-----------------------------------------------------------------------------
// Purpose: free places on a team, as +0x59270: slots per team minus clients
//-----------------------------------------------------------------------------
static int MaxTeams_GetTeamFreePlaces(const int nTeam)
{
	int nCounts[TEAM_COUNT_SDK];
	MaxTeams_CountInitialTeams(nCounts);

	return SV_GetClientCount() / MaxTeams_GetPickTeamCount() - nCounts[nTeam];
}

//-----------------------------------------------------------------------------
// Purpose: true when every connected client's team indexes the stock
//          matchmaking tables and, when 'bRows', no team has more members
//          than a members[19][19] row holds
//-----------------------------------------------------------------------------
static bool MaxTeams_StockTablesHoldTeams(const bool bInitialTeam, const bool bRows)
{
	int nMembers[MAXTEAMS_STOCK_TABLE_TEAMS] = {};

	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (!pClient->IsConnected())
			continue;

		const CGameClient* const pGameClient = CGameClient::FromIClient(pClient);
		const int nTeam = bInitialTeam ? pGameClient->m_nInitialTeam : pGameClient->GetTeamNumber();

		if (nTeam < 0 || nTeam >= MAXTEAMS_STOCK_TABLE_TEAMS)
			return false;

		if (bRows && ++nMembers[nTeam] > MAXTEAMS_STOCK_TABLE_ROW)
			return false;
	}

	return true;
}

static void MaxTeams_WarnSkipped(const char* const pszWhat)
{
	DevWarning(eDLL_T::ENGINE, "MaxTeams: %s skipped: a client's team or team size does not fit the engine's stock %d-team tables\n",
		pszWhat, MAXTEAMS_STOCK_TABLE_TEAMS);
}

///////////////////////////////////////////////////////////////////////////////

// +0x134E20 [INFERENCE: updates CBaseServer::m_bTeamHasNoActiveClient[team]]:
// callers pass the picked team (ConnectClient) or the client's game team
// (+0x138030, activation +0x13D730, disconnect +0x13DEB0). Its table operands
// are moved relative to &sv, so the receiver must be sv.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(CBaseServer_UpdateTeamHasNoActiveClient,
	"engine.dll + 0x134E20 : 4C 8B DC 48 83 EC 38 48 8B 05 ?? ?? ?? ?? 49 89 6B 10 49 89",
	[](auto& hook, CBaseServer* const pServer, const int nTeam) -> void
{
	if (pServer != g_EngineDll.Offset(CGameServer::NATIVE_RVA).RCast<CBaseServer*>())
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "MaxTeams: engine.dll+0x134E20 called for a server other than sv (%p)\n", pServer);

	if (!MaxTeams_IsValidTeam(nTeam))
	{
		DevWarning(eDLL_T::ENGINE, "MaxTeams: team %d is outside 0..%d; its active-client flag is not kept\n", nTeam, TEAM_COUNT_SDK - 1);
		return;
	}

	hook.Original(pServer, nTeam);
});

// IVEngineServer::SetPlayerHashtag (slot 196): the first argument is a team.
// Same steps as the native function on the moved name table; the native time
// stamp was never read and is not kept.
DECLARE_HOOK(IVEngineServer_SetPlayerHashtag,
	"engine.dll + 0x15F110 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 81 EC 70 04 00 00 48",
	[](auto&, CVEngineServer* const /*pEngineServer*/, const int nTeam, const char* const pszHashtag) -> void
{
	if (!MaxTeams_IsValidTeam(nTeam) || !pszHashtag)
	{
		Warning(eDLL_T::ENGINE, "SetPlayerHashtag: team %d is outside 0..%d\n", nTeam, TEAM_COUNT_SDK - 1);
		return;
	}

	char* const pszName = s_pMaxTeamsEngineData->m_TeamNames[nTeam];

	if (_stricmp(pszName, pszHashtag) != 0)
	{
		char szCommand[TEAM_NAME_BYTES + 32];
		snprintf(szCommand, sizeof(szCommand), "match_myHashtag \"%s\"", pszHashtag);
		NET_StringCmd msg(szCommand);

		for (int i = 0; i < SV_GetClientCount(); i++)
		{
			IClient* const pClient = SV_GetClient(i);
			const CGameClient* const pGameClient = CGameClient::FromIClient(pClient);

			// Native test: IClient+0x2B8B8, the object's +0x2B8C0.
			if (pClient->IsConnected() && pGameClient->GetTeamNumber() == nTeam && pGameClient->GetParentPlatformUserId() != 0)
				pClient->SendNetMsg(msg, false, false, false);
		}
	}

	strncpy(pszName, pszHashtag, TEAM_NAME_BYTES);
	pszName[TEAM_NAME_BYTES - 1] = '\0';
});

// SV_PickTeam (callers ConnectClient +0x134A9E, CreateFakeClient +0x1394E2):
// the native steps with per-team counts sized TEAM_COUNT_SDK. -1 rejects the
// client (#Valve_Reject_Server_Full).
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(SV_PickTeam,
	"engine.dll + 0x5A1F0 : 48 89 6C 24 18 57 48 83 EC 50 49 8B E9 48 8B F9 84 D2 74 11",
	[](auto& hook, CGameClient* const pClient, const bool bKeepTeam, void* const pUnused,
		const uint64 nPartyId, const uint64 nPlatformId, const bool bSpectator) -> int
{
	if (bKeepTeam)
	{
		// Stock returns any value; one outside the SDK range would index the
		// per-team tables, so such a client gets a new team.
		if (MaxTeams_IsValidTeam(pClient->m_nInitialTeam))
			return pClient->m_nInitialTeam;

		return MaxTeams_PickLeastPopulatedTeam();
	}

	if (bSpectator)
		return SV_PICKTEAM_FALLBACK_TEAM;

	if (*s_pMaxTeamsPrivateMatch && s_pMaxTeamsLobbyTypeConVar->GetInt() == 1)
		return MaxTeams_PickLeastPopulatedTeam();

	CGameClient* const pPartyMember = nPlatformId ? v_SV_FindClientByPlatformId(nPlatformId) : nullptr;

	if (!pPartyMember)
	{
		if (v_SV_GetPlaylistMaxTeams() == 1)
			return SV_PICKTEAM_FALLBACK_TEAM;

		const int nTeam = MaxTeams_PickLeastPopulatedTeam();

		if (!*s_pMaxTeamsRebalancePending)
			*s_pMaxTeamsRebalancePending = 1;

		return nTeam;
	}

	if (*s_pMaxTeamsPartyDediOnly || v_SV_GetPlaylistMaxTeams() == 1)
	{
		// Join the party member's team while it has a free place.
		const int nTeam = pPartyMember->GetTeamNumber();

		if (MaxTeams_IsValidTeam(nTeam) && MaxTeams_GetTeamFreePlaces(nTeam) > 0)
			return nTeam;

		return -1;
	}

	// Party balancer (+0x5A070): the party's team, or 2/3 when parties are
	// rebalanced; it has no per-team table.
	const int nTeam = hook.Original(pClient, bKeepTeam, pUnused, nPartyId, nPlatformId, bSpectator);

	if (nTeam < 0 || MaxTeams_IsValidTeam(nTeam))
		return nTeam;

	return MaxTeams_PickLeastPopulatedTeam();
});

// +0x58AD0: ConCommand 'printteams' (+0x5A480), the end of
// IVEngineServer::ResetTeams (+0x136DE9) and a fallback of the stock team
// pick (+0x58E68, replaced above). Builds members[19][19] by game team and
// averages each team's skill (+0x5B400) without using the result.
DECLARE_HOOK(SV_PrintTeams,
	"engine.dll + 0x58AD0 : 48 81 EC E8 0B 00 00 33 C0 48 8D 4C 24 70 33 D2 48 89 44 24",
	[](auto& hook) -> void
{
	if (!MaxTeams_StockTablesHoldTeams(false, true))
	{
		MaxTeams_WarnSkipped("printteams");
		return;
	}

	hook.Original();
});

// +0x584A0: ConCommands 'matchmake' and 'match_searchForEmptyServers'. With a
// running server it sends each team's members (members[19][19] by
// m_nInitialTeam) to Respawn's matchmaking (+0x57F80).
DECLARE_HOOK(SV_Matchmake,
	"engine.dll + 0x584A0 : 48 89 5C 24 10 57 48 81 EC E0 0B 00 00 48 8B D9 33 D2 48 8B",
	[](auto& hook, const CCommand& args) -> void
{
	if (!MaxTeams_StockTablesHoldTeams(true, true))
	{
		MaxTeams_WarnSkipped("matchmake");
		return;
	}

	hook.Original(args);
});

// +0x5A4A0: matchresults.php report (members[19][19] by game team). Its only
// entry is the tail jump of IVEngineServer::ReportTeamMatchmakingStats
// (slot 191, +0x15F100), whose arguments it receives and does not read.
DECLARE_HOOK(SV_ReportMatchResults,
	"engine.dll + 0x5A4A0 : 48 89 5C 24 08 4C 89 4C 24 20 55 56 57 41 54 41 55 41 56 41 57",
	[](auto& hook, CVEngineServer* const pEngineServer, const int* const pPlayerCounts, const int* const pLastJoinTimes,
		const int* const pLastLeaveTimes, const float* const pAverageSkill, const int nTeamCount) -> void
{
	if (!MaxTeams_StockTablesHoldTeams(false, true))
	{
		MaxTeams_WarnSkipped("matchresults report");
		return;
	}

	hook.Original(pEngineServer, pPlayerCounts, pLastJoinTimes, pLastLeaveTimes, pAverageSkill, nTeamCount);
});

// +0x5AAA0: teamskill.php report (int perTeam[19] by game team). Entered by
// the tail jumps of IVEngineServer::RefreshPlayerSkillRatings (slot 151,
// +0x15ECAA) and of +0x5B550 (+0x5B56A); the receiver is not read.
DECLARE_HOOK(SV_ReportTeamSkill,
	"engine.dll + 0x5AAA0 : 48 89 5C 24 10 48 89 6C 24 18 56 57 41 55 41 56 41 57 48 81",
	[](auto& hook, void* const pReceiver) -> void
{
	if (!MaxTeams_StockTablesHoldTeams(false, false))
	{
		MaxTeams_WarnSkipped("teamskill report");
		return;
	}

	hook.Original(pReceiver);
});

// +0x5AE10: teamskill.php request for the clients the skill read (+0x5B110,
// +0x5B25B) lists; int perTeam[19] by each listed client's game team.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(SV_RequestPlayerSkills,
	"engine.dll + 0x5AE10 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 20 57 41 56 41 57",
	[](auto& hook, CGameClient** const ppClients, const int nCount) -> void
{
	for (int i = 0; i < nCount; i++)
	{
		const int nTeam = ppClients[i]->GetTeamNumber();

		if (nTeam < 0 || nTeam >= MAXTEAMS_STOCK_TABLE_TEAMS)
		{
			MaxTeams_WarnSkipped("teamskill request");
			return;
		}
	}

	hook.Original(ppClients, nCount);
});

ON_DLL_LOAD("engine.dll", VMaxTeamsEngineBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x13B120, "40 57 48 83 EC 20 48 8B F9 48 85 C9 75 08 33 C0 48 83 C4 20 5F C3").GetPtr(v_SV_FindClientByPlatformId);
	Module_CheckedRVA(g_EngineDll, 0x59200, "40 53 48 83 EC 20 48 8B 0D ?? ?? ?? ?? BB 02 00 00 00 48 85").GetPtr(v_SV_GetPlaylistMaxTeams);

	s_pMaxTeamsLobbyTypeConVar = g_EngineDll.Offset(0x6C1B50).RCast<ConVar*>();
	s_pMaxTeamsPrivateMatch = g_EngineDll.Offset(0x2A8EE1F).RCast<const uint8*>();
	s_pMaxTeamsPartyDediOnly = g_EngineDll.Offset(0x1ED9129).RCast<const uint8*>();
	s_pMaxTeamsRebalancePending = g_EngineDll.Offset(0x1ED912E).RCast<uint8*>();
});

ON_DLL_LOAD("engine.dll", VMaxTeamsEnginePatches, [](CModule&)
{
	// Code patches, not detours: made once and kept, because the moved
	// tables are in use until the process exits.
	MaxTeams_MoveTeamTables();
});
