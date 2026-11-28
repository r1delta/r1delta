//=============================================================================//
//
// Purpose: End-of-match stats record for MAX_PLAYERS_SDK players
//          (docs/re/limits_impl.md, server_local.dll).
//
// 0x5A7220 builds a 0x3FD-byte stack record for the TFO message handler and
// lets 0x21C800 append one 49-byte entry per player of teams 2 and 3 with no
// bound: from about 20 players on it overwrites the frame and the return
// address. It is replaced by the same sequence over a record with room for
// every client slot.
//
//=============================================================================//
#ifndef SERVER_MAXPLAYERS_MATCHRECORD_H
#define SERVER_MAXPLAYERS_MATCHRECORD_H
#include "tier0/platform.h"
#include "tfogamemanager.h"
#include "tfomsghandler.h"

class CTeam;

/* ==== MATCH RECORD ==================================================================================================================================================== */
// Stores the match summary in the stats object (0xC308C0). 'nUnused' is not read.
inline void(*v_MatchStats_SetSummary)(int nUnused, int nGameRulesValue, int nTeam3Score, int nTeam2Score,
	int nTeam3Average, int nTeam2Average, int nTeam3Value, int nTeam2Value);
// Copies the stats object's header block into the record. 'pUnused' is not read.
inline void(*v_MatchStats_FillRecord)(void* pUnused, uint8* pRecord);
// Writes the stats logs and resets the stats object.
inline void(*v_MatchStats_Finish)(void);

inline CTeam*** g_ppTeams;          // g_Teams.m_pElements (CTeam*)
inline int* g_pnTeamCount;          // g_Teams.m_Size
inline ITFOGameManager** g_ppTFOGameManager; // TFOGameManager factory interface
inline ITFOMsgHandler** g_ppTFOMsgHandler;   // TFOMsgHandler001 factory interface


#endif // SERVER_MAXPLAYERS_MATCHRECORD_H
