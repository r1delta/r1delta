//=============================================================================//
//
// Purpose: End-of-match stats record for MAX_PLAYERS_SDK players.
//          Reimplements server_local.dll 0x5A7220 from its disassembly; the
//          only change is the size of the record buffer.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include "game/server/maxplayers_server.h"
#include "game/server/maxplayers_matchrecord.h"
#include "game/server/team.h"


// Stock record: 0x3FD bytes on the stack. The player count byte (signed) at
// +61 is followed by one 49-byte entry per player.
constexpr size_t MATCHRECORD_STOCK_SIZE = 0x3FD;
constexpr ptrdiff_t MATCHRECORD_PLAYER_COUNT_OFFSET = 61;
constexpr ptrdiff_t MATCHRECORD_PLAYERS_OFFSET = 62;
constexpr size_t MATCHRECORD_PLAYER_SIZE = 49;
// Room for an entry per client slot, never smaller than the stock record
// (the header block of 0x22BB90 ends there).
constexpr size_t MATCHRECORD_SDK_SIZE = std::max(MATCHRECORD_STOCK_SIZE,
	static_cast<size_t>(MATCHRECORD_PLAYERS_OFFSET) + MAX_CLIENTS_SDK * MATCHRECORD_PLAYER_SIZE);

static_assert(MAX_CLIENTS_SDK <= INT8_MAX, "the record's player count is a signed byte");
static_assert(MAX_PLAYERS_SDK != 64 || MATCHRECORD_SDK_SIZE == 3247);

// Header fields the function writes itself.
constexpr ptrdiff_t MATCHRECORD_FLAG_OFFSET = 4;              // byte, 0
constexpr ptrdiff_t MATCHRECORD_INFO14_OFFSET = 5;            // int, match info +0x14
constexpr ptrdiff_t MATCHRECORD_INFO18_OFFSET = 9;            // int64, match info +0x18
constexpr ptrdiff_t MATCHRECORD_TEAM2_SCORE_OFFSET = 0x23;    // int16, team 2 +0x88C
constexpr ptrdiff_t MATCHRECORD_TEAM3_SCORE_OFFSET = 0x25;    // int16, team 3 +0x88C
constexpr ptrdiff_t MATCHRECORD_INFO24_OFFSET = 0x28;         // int, match info +0x24
constexpr ptrdiff_t MATCHRECORD_INFO28_OFFSET = 0x2C;         // byte, match info +0x28
constexpr ptrdiff_t MATCHRECORD_DURATION_OFFSET = 0x39;       // int, seconds since match info +0x58

// Match info block returned by ITFOGameManager::GetMatchInfo.
constexpr ptrdiff_t MATCHINFO_FIELD14_OFFSET = 0x14;
constexpr ptrdiff_t MATCHINFO_FIELD18_OFFSET = 0x18;
constexpr ptrdiff_t MATCHINFO_FIELD24_OFFSET = 0x24;
constexpr ptrdiff_t MATCHINFO_FIELD28_OFFSET = 0x28;
constexpr ptrdiff_t MATCHINFO_START_TICK_OFFSET = 0x58;       // GetTickCount64() at the start
constexpr float MATCHRECORD_SECONDS_PER_TICK = 0.001f;

// The two teams the record covers (g_Teams indices).
constexpr int MATCHRECORD_TEAM_A = 2;
constexpr int MATCHRECORD_TEAM_B = 3;
// CTeam members.
constexpr ptrdiff_t TEAM_SCORE_OFFSET = 0x88C;                 // int [INFERENCE: score]
constexpr ptrdiff_t TEAM_PLAYER_COUNT_OFFSET = 0x670;          // m_aPlayers.Count()
// g_pGameRules member passed to the summary and cleared afterwards.
constexpr ptrdiff_t GAMERULES_MATCHRECORD_VALUE_OFFSET = 0x1078;


// 'mov rcx,[g_pTFOMsgHandler]' starting the send; r1delta.wpatch replaces
// it with 'jmp +2Ch' to the 0x22A6C0 call, which skips the send.
static constexpr SvMaxPlayersSite_t s_MatchRecordSend =
	{ 0x5A73FF, 7, 0, SV_OPERAND_NONE, { 0x48, 0x8B, 0x0D, 0x8A, 0x9C, 0x68, 0x00 } };
static constexpr SvMaxPlayersSite_t s_MatchRecordSendSkipped =
	{ 0x5A73FF, 7, 0, SV_OPERAND_NONE, { 0xEB, 0x2C, 0x0D, 0x8A, 0x9C, 0x68, 0x00 } };

// Whether the game would send the record (the wpatch is not applied).
static bool s_bMatchRecordSend;

template<typename T>
static T& MatchRecord_At(uint8* const pBase, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(pBase + nOffset);
}

static int MatchRecord_TeamPlayers(CTeam* const pTeam)
{
	return MatchRecord_At<int>(reinterpret_cast<uint8*>(pTeam), TEAM_PLAYER_COUNT_OFFSET);
}

static uint8* MatchRecord_GetInfo()
{
	return reinterpret_cast<uint8*>((*g_ppTFOGameManager)->GetMatchInfo());
}

//-----------------------------------------------------------------------------
// Purpose: replaces 0x5A7220
// Input  : *pGameRules - g_pGameRules
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(MatchRecord_Send, "server_local.dll + 0x5A7220 : 40 55 56 57 48 81 EC 40 04 00 00 8B 05 47 64 6C 00 48 8B E9",
	[](auto&, void* pGameRules) -> void
{
	const int nTeams = *g_pnTeamCount;
	CTeam* const pTeamA = nTeams > MATCHRECORD_TEAM_A ? (*g_ppTeams)[MATCHRECORD_TEAM_A] : nullptr;

	if (nTeams <= MATCHRECORD_TEAM_B)
		return;

	CTeam* const pTeamB = (*g_ppTeams)[MATCHRECORD_TEAM_B];

	if (!pTeamB || !pTeamA)
		return;

	uint8* const pTeamABytes = reinterpret_cast<uint8*>(pTeamA);
	uint8* const pTeamBBytes = reinterpret_cast<uint8*>(pTeamB);
	uint8* const pGameRulesBytes = static_cast<uint8*>(pGameRules);

	const int nScoreA = MatchRecord_At<int>(pTeamABytes, TEAM_SCORE_OFFSET);
	const int nScoreB = MatchRecord_At<int>(pTeamBBytes, TEAM_SCORE_OFFSET);
	const int nValueA = pTeamA->GetScore();
	const int nValueB = pTeamB->GetScore();
	const int nAverageA = static_cast<int>(pTeamA->GetAverageSample());
	const int nAverageB = static_cast<int>(pTeamB->GetAverageSample());

	v_MatchStats_SetSummary(nAverageB, MatchRecord_At<int>(pGameRulesBytes, GAMERULES_MATCHRECORD_VALUE_OFFSET),
		nScoreB, nScoreA, nAverageB, nAverageA, nValueB, nValueA);

	// The appended entries must fit: the game has no bound.
	const int nPlayers = MatchRecord_TeamPlayers(pTeamA) + MatchRecord_TeamPlayers(pTeamB);

	if (nPlayers < 0 || nPlayers > MAX_CLIENTS_SDK)
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MatchRecord: %d team players do not fit the record (%d)\n",
			nPlayers, MAX_CLIENTS_SDK);
	}

	uint8 record[MATCHRECORD_SDK_SIZE];
	memset(record, 0, sizeof(record));

	MatchRecord_At<uint8>(record, MATCHRECORD_FLAG_OFFSET) = 0;
	MatchRecord_At<int>(record, MATCHRECORD_INFO14_OFFSET) = MatchRecord_At<int>(MatchRecord_GetInfo(), MATCHINFO_FIELD14_OFFSET);
	MatchRecord_At<int64>(record, MATCHRECORD_INFO18_OFFSET) = MatchRecord_At<int64>(MatchRecord_GetInfo(), MATCHINFO_FIELD18_OFFSET);
	MatchRecord_At<uint8>(record, MATCHRECORD_INFO28_OFFSET) = MatchRecord_At<uint8>(MatchRecord_GetInfo(), MATCHINFO_FIELD28_OFFSET);
	MatchRecord_At<int>(record, MATCHRECORD_INFO24_OFFSET) = MatchRecord_At<int>(MatchRecord_GetInfo(), MATCHINFO_FIELD24_OFFSET);

	uint8* const pInfo = MatchRecord_GetInfo();
	const uint64 nElapsed = GetTickCount64() - MatchRecord_At<uint64>(pInfo, MATCHINFO_START_TICK_OFFSET);
	MatchRecord_At<int>(record, MATCHRECORD_DURATION_OFFSET) = static_cast<int>(static_cast<float>(nElapsed) * MATCHRECORD_SECONDS_PER_TICK);

	v_MatchStats_FillRecord(nullptr, record);

	MatchRecord_At<uint16>(record, MATCHRECORD_TEAM2_SCORE_OFFSET) = MatchRecord_At<uint16>(pTeamABytes, TEAM_SCORE_OFFSET);
	MatchRecord_At<uint16>(record, MATCHRECORD_TEAM3_SCORE_OFFSET) = MatchRecord_At<uint16>(pTeamBBytes, TEAM_SCORE_OFFSET);

	pTeamA->AppendPlayerRecords(record);
	pTeamB->AppendPlayerRecords(record);

	if (s_bMatchRecordSend)
	{
		ITFOMsgHandler* const pHandler = *g_ppTFOMsgHandler;

		if (pHandler->IsConnected())
			pHandler->SendMatchRecord(record);
		else
			pHandler->CacheMatchRecord(record);
	}

	v_MatchStats_Finish();
	MatchRecord_At<int>(pGameRulesBytes, GAMERULES_MATCHRECORD_VALUE_OFFSET) = 0;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersMatchRecordChecks, [](CModule&)
{
		// r1delta.wpatch is applied before the hook contexts attach; follow
		// what it left there.
		const uint8* const pSend = reinterpret_cast<const uint8*>(g_ServerDll.GetModuleBase() + s_MatchRecordSend.nRVA);

		if (memcmp(pSend, s_MatchRecordSendSkipped.original, s_MatchRecordSendSkipped.nLength) == 0)
			s_bMatchRecordSend = false;
		else
		{
			SvMaxPlayers_CheckSite(s_MatchRecordSend, "match record send");
			s_bMatchRecordSend = true;
		}
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersMatchRecord, [](CModule&)
{
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x22BAB0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 1D F5 4D A0 00").GetPtr(v_MatchStats_SetSummary);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x22BB90, "48 89 5C 24 08 57 48 83 EC 20 48 8B 1D 1F 4D A0 00 48 8B FA").GetPtr(v_MatchStats_FillRecord);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x22A6C0, "40 53 48 83 EC 20 48 8B 1D F3 61 A0 00 48 8D 8B 78 01 00 00").GetPtr(v_MatchStats_Finish);
		g_ppTeams = g_ServerDll.Offset(0xC6D660).RCast<CTeam***>();
		g_pnTeamCount = g_ServerDll.Offset(0xC6D678).RCast<int*>();
		g_ppTFOGameManager = g_ServerDll.Offset(0xC31008).RCast<ITFOGameManager**>();
		g_ppTFOMsgHandler = g_ServerDll.Offset(0xC31090).RCast<ITFOMsgHandler**>();
		LogFunAdr("MatchStats_SetSummary", v_MatchStats_SetSummary);
		LogFunAdr("MatchStats_FillRecord", v_MatchStats_FillRecord);
		LogFunAdr("MatchStats_Finish", v_MatchStats_Finish);
		LogVarAdr("g_Teams", g_ppTeams);
		LogVarAdr("g_pTFOGameManager", g_ppTFOGameManager);
		LogVarAdr("g_pTFOMsgHandler", g_ppTFOMsgHandler);
});
