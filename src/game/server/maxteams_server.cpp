//=============================================================================//
//
// Purpose: TEAM_COUNT_SDK teams (public/engine/maxteams.h) in
//          server_local.dll (docs/re/teams.md).
//
// The stock game DLL creates 14 teams and sizes its per-team storage for 16.
// This file creates TEAM_COUNT_SDK teams and moves or bounds every per-team
// store a team number up to TEAM_COUNT_SDK - 1 would overrun:
//
//  - Team creation, CR1MPGameRules constructor 0x5A6790: the 14-entry
//    {name, flag} table at 0xB29970 is replaced by an SDK table of
//    TEAM_COUNT_SDK entries ('lea rsi' 0x5A6801) and the loop count
//    0x5A692F is TEAM_COUNT_SDK. The new teams are "#TEAM_SURVIVAL8".. .
//  - SendProps: DT_Team m_iTeamTeamNum 5 -> 6 bits signed (0x21B9B9),
//    DT_BaseEntity m_spottedByTeams 16 -> TEAM_COUNT_SDK bits unsigned
//    (0x3A2E3A). Every other prop that holds a team number is checked.
//  - Team spotting, CBaseEntity 0x3C06C0: the two float[16] arrays at
//    +0x570/+0x5B0 (first and last time a team saw the entity) cannot grow
//    inside CBaseEntity; the function is reimplemented with the times in
//    SDK storage indexed by entity handle. IsSpottedByTeam (0x3CC910) is
//    bounded by TEAM_COUNT_SDK - 1.
//  - Minimap_CreatePingForTeam (0x2857F0) only picks recipients by team;
//    bound TEAM_COUNT_SDK - 1. The minimap visibility natives (0x3C1220,
//    0x3C1350, 0x3C1480) keep their stock bound (team <= 13): the mask
//    layout (teams 0..13, players from bit 14) is unchanged.
//  - CTeamplayRules static team_names[16][256] / team_scores[16]
//    (0xE2AA10 / 0xE2A9C0), appended to without a bound by RecountTeams
//    (0x224490): RecountTeams, GetTeamIndex (0x224320) and
//    GetIndexedTeamName (0x224430) are reimplemented on SDK arrays of
//    TEAM_COUNT_SDK entries.
//  - CTeamSpawnPoint TeamData[16] (+0x66C, 0x30 bytes per team) and the
//    float[16][6] stack array of its update 0x21FA00: the update and the four
//    script getters (0x220140, 0x2201C0, 0x220240, 0x2202C0) are
//    reimplemented on SDK storage; CalculateRating (0x220710), GetRatingData
//    (0x220340) and the debug overlay text (0x21ECD0) read team slot 0 of
//    the stock array (index patches 0x22075A, 0x2203BB, 0x21ED1C), which
//    their hooks fill from the SDK storage first. The spawn team bounds
//    0x21E1FB/0x2210B6 follow TEAM_COUNT_SDK.
//  - CAI_Cluster (records of 0xD41AD0, created by the AIN loader 0x364D00):
//    float[16] at +0x58 indexed by team without a bound. The record grows to
//    float[TEAM_COUNT_SDK]; the two fields behind it move from 0x98/0x9C
//    (game/server/ai_node.h).
//  - GetTeamPlayerCount (0x28C870) read a null CTeam for a team outside
//    g_Teams: it now raises a script error and returns 0.
//  - The minimap visibility natives' player resolver (0x3C1110) yields the
//    bit index entindex + 13 (team bits 0..13 first); for entity indices
//    above 18 the 32-bit shift wraps onto team bits. Such players are now
//    rejected (DevWarning, no bit), as the client gives them default
//    visibility.
//
// Patched in every process, like the 64-player patches.
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxteams.h"
#include "public/engine/maxplayers.h"
#include "public/engine/istaticclasssystem.h"
#include "game/server/maxteams_server.h"
#include "game/server/maxplayers_server.h"
#include "game/server/maxplayers_matchrecord.h"
#include "game/server/ffa_targeting_server.h"
#include "game/server/hl2/hl2_player.h"
#include "game/server/ai_node.h"
#include "game/server/player.h"
#include "game/server/team.h"
#include "game/server/util_server.h"

static_assert(TEAM_COUNT_SDK > TEAM_ARRAY_STOCK);
static_assert(TEAM_COUNT_SDK <= 32, "m_spottedByTeams and its readers are 32-bit masks");
static_assert(TEAM_COUNT_SDK <= 127, "patched counts and bounds are sign-extended imm8 operands");

//-----------------------------------------------------------------------------
// Game layout
//-----------------------------------------------------------------------------
// CBaseEntity members.
constexpr ptrdiff_t SV_TEAMS_ENTITY_TEAM_OFFSET = 0x47C;          // m_iTeamNum
constexpr ptrdiff_t SV_TEAMS_ENTITY_SPOTTED_MASK_OFFSET = 0x5F0;  // m_spottedByTeams (uint32)
// CTeamSpawnPoint members.
constexpr ptrdiff_t SV_TEAMS_SPAWNPOINT_UPDATE_TIME_OFFSET = 0x668; // curtime of the last TeamData update
constexpr ptrdiff_t SV_TEAMS_SPAWNPOINT_TEAMDATA_OFFSET = 0x66C;    // TeamData[16]
// CTeamSpawnPoint virtual slot 244 (+0x7A0): the TeamData kind of the point
// (base 0x21CCE0 returns 0) [INFERENCE: meaning].
constexpr int SV_TEAMS_SPAWNPOINT_KIND_SLOT = 244;
// CBasePlayer members: a handle to the spawn point the player occupies
// [INFERENCE: meaning], the class indices (as player.cpp reads them).
constexpr ptrdiff_t SV_TEAMS_PLAYER_SPAWNPOINT_HANDLE_OFFSET = 0x1EEC;
constexpr ptrdiff_t SV_TEAMS_PLAYER_CLASS_OFFSET = 0x1380;
constexpr ptrdiff_t SV_TEAMS_PLAYER_DEFAULT_CLASS_OFFSET = 0x1370;
// CStaticClassRecord: TeamData kind of the class.
constexpr ptrdiff_t SV_TEAMS_CLASSRECORD_KIND_OFFSET = 0x43C;
// CTeamplayRules members.
constexpr ptrdiff_t SV_TEAMS_GAMERULES_NO_NEW_TEAMS_OFFSET = 0x6A; // bool: RecountTeams adds no player team names [INFERENCE: meaning]
constexpr ptrdiff_t SV_TEAMS_GAMERULES_TEAMLIST_OFFSET = 0x6B;     // char m_szTeamList[0x1000], ';' separated
constexpr size_t SV_TEAMS_TEAMLIST_LENGTH = 0x1000;
constexpr size_t SV_TEAMS_TEAMNAME_LENGTH = 0x100;
// ConVar: the value sits at +0x60 of the parent, which the stock code reads
// through the parent pointer.
constexpr ptrdiff_t SV_TEAMS_CONVAR_FLOAT_OFFSET = 0x60;
// Entity handle slots (the entity list has 0x4000 entries of 0x30 bytes).
constexpr int SV_TEAMS_ENTITY_ENTRIES = 0x4000;
// TeamData kinds the category table at 0x7AAF88 covers.
constexpr int SV_TEAMS_TEAMDATA_KINDS = 6;
constexpr int SV_TEAMS_TEAMDATA_CATEGORIES = 3;

// Data RVAs.
constexpr QWORD SV_TEAMS_STOCK_TABLE_RVA = 0xB29970;
constexpr QWORD SV_TEAMS_NUM_TEAMS_RVA = 0xC312DC;          // CTeamplayRules num_teams
constexpr QWORD SV_TEAMS_TEAMDATA_CATEGORY_RVA = 0x7AAF88;  // int[6]: TeamData kind -> category, -1 none
constexpr QWORD SV_TEAMS_AI_LIST_RVA = 0xD41C38;            // CAI_BaseNPC** of the AI manager
constexpr QWORD SV_TEAMS_AI_COUNT_RVA = 0xD41C50;           // its count
constexpr QWORD SV_TEAMS_TYPEDESC_BASEENTITY_RVA = 0xC17660;   // RTTI .?AVCBaseEntity@@
constexpr QWORD SV_TEAMS_TYPEDESC_SPAWNPOINT_RVA = 0xC20208;   // RTTI .?AVCTeamSpawnPoint@@
constexpr QWORD SV_TEAMS_CVAR_LOCKONTIME_RVA = 0xB459D0;       // teamSpot_lockOnTime parent pointer
constexpr QWORD SV_TEAMS_CVAR_FORGIVENESS_RVA = 0xB46A60;      // teamSpot_lockOnTimeForgiveness parent pointer
constexpr QWORD SV_TEAMS_CVAR_LOCKOFFTIME_RVA = 0xB46490;      // teamSpot_lockOffTime parent pointer

// FVisible trace mask of the spotting test (0x3C0A22).
constexpr unsigned int SV_TEAMS_SPOTTING_TRACE_MASK = 0x84001;
// Degrees to radians, as the stock constant at 0x9E9ED0.
constexpr float SV_TEAMS_DEG2RAD = 0.017453292f;

//-----------------------------------------------------------------------------
// Native bindings
//-----------------------------------------------------------------------------
static float(*v_SvTeams_Sin)(float flRadians);                          // CRT sinf
static float(*v_SvTeams_Cos)(float flRadians);                          // CRT cosf
static float(*v_SvTeams_HalfFovCos)(float flRadians);                   // [INFERENCE] cosine of the spotting half angle
static float(*v_SvTeams_GetPlayerFov)(CBaseEntity* pPlayer, float* pUnused);
static void(*v_SvTeams_TeamDataAccumulate)(int64 nUnused, int nCategory, float flDistSqr, float* pWeights, float* pNearestSqr);
static int(*v_SvTeams_TeamDataCategoryForClass)(const char* pszClass);
static void*(*v_SvTeams_RTDynamicCast)(void* pObject, long nVfDelta, void* pSrcType, void* pDstType, int bIsReference);
static void(*v_SvTeams_ScriptError)(const char* pszFormat, ...);

static int* s_pSvTeamsNumTeams;
static const int* s_pSvTeamsTeamDataCategory;
static CBaseEntity** const* s_ppSvTeamsAIs;
static const int* s_pnSvTeamsAIs;
static void* s_pSvTeamsTypeBaseEntity;
static void* s_pSvTeamsTypeSpawnPoint;
static uint8* const* s_ppSvTeamsCvarLockOnTime;
static uint8* const* s_ppSvTeamsCvarForgiveness;
static uint8* const* s_ppSvTeamsCvarLockOffTime;

static int SvTeams_GetTeam(const CBaseEntity* const pEntity)
{
	return *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(pEntity) + SV_TEAMS_ENTITY_TEAM_OFFSET);
}

static float SvTeams_ConVarFloat(uint8* const* const ppParent)
{
	return *reinterpret_cast<const float*>(*ppParent + SV_TEAMS_CONVAR_FLOAT_OFFSET);
}

//-----------------------------------------------------------------------------
// Purpose: the entity handle slot of an entity, or -1
//-----------------------------------------------------------------------------
static int SvTeams_EntitySlot(const CBaseEntity* const pEntity, int& nHandle)
{
	const CBaseHandle& handle = pEntity->GetRefEHandle();
	nHandle = handle.ToInt();

	const int nSlot = handle.GetEntryIndex();
	return (nSlot >= 0 && nSlot < SV_TEAMS_ENTITY_ENTRIES) ? nSlot : -1;
}

///////////////////////////////////////////////////////////////////////////////
// Team creation
///////////////////////////////////////////////////////////////////////////////
// One entry of the table CR1MPGameRules creates its teams from: the name
// passed to CTeam::Init and a byte the constructor copies to CTeam +0xB24.
struct SvTeamsTableEntry_t
{
	const char* m_pszName;
	uint8 m_nFlag;
	uint8 m_Pad[7];
};
static_assert(sizeof(SvTeamsTableEntry_t) == 16);
// The loop starts with rsi at the flag of entry 0 and reads the name at rsi-8.
constexpr ptrdiff_t SV_TEAMS_TABLE_CURSOR_OFFSET = offsetof(SvTeamsTableEntry_t, m_nFlag);

struct SvTeamsStockName_t
{
	QWORD m_nNameRVA;
	const char* m_pszName;
	uint8 m_nFlag;
};

// The stock table: names verified on disk, flags checked in the table.
static constexpr SvTeamsStockName_t s_SvTeamsStockNames[TEAM_COUNT_STOCK] =
{
	{ 0x7F71F8, "Unassigned", 0 },
	{ 0x9375C8, "Spectator", 0 },
	{ 0x9634C0, "#TEAM_IMC", 1 },
	{ 0x963378, "#TEAM_MCOR", 1 },
	{ 0x963384, "Both", 0 },
	{ 0x963390, "#TEAM_SPECTRE", 1 },
	{ 0x9633A0, "#TEAM_SURVIVAL0", 1 },
	{ 0x9633B0, "#TEAM_SURVIVAL1", 1 },
	{ 0x9633C0, "#TEAM_SURVIVAL2", 1 },
	{ 0x9633D0, "#TEAM_SURVIVAL3", 1 },
	{ 0x9633E0, "#TEAM_SURVIVAL4", 1 },
	{ 0x9632E0, "#TEAM_SURVIVAL5", 1 },
	{ 0x9632F0, "#TEAM_SURVIVAL6", 1 },
	{ 0x963300, "#TEAM_SURVIVAL7", 1 },
};
// Flag of the SDK's teams: the stock Survival value.
constexpr uint8 SV_TEAMS_SURVIVAL_FLAG = 1;
constexpr size_t SV_TEAMS_SURVIVAL_NAME_LENGTH = 24;

// Names of teams TEAM_COUNT_STOCK.., "#TEAM_SURVIVAL<team - TEAM_SURVIVAL_FIRST>".
static char s_szSvTeamsSurvivalNames[TEAM_COUNT_SDK - TEAM_COUNT_STOCK][SV_TEAMS_SURVIVAL_NAME_LENGTH];
static SvTeamsTableEntry_t* s_pSvTeamsTable = nullptr;

// 'lea rsi,[table + 8]' and 'cmp ebp,0Eh' of the constructor loop.
constexpr QWORD SV_TEAMS_TABLE_LEA_RVA = 0x5A6801;
static const uint8 s_SvTeamsTableLea[] = { 0x48, 0x8D, 0x35, 0x70, 0x31, 0x58, 0x00 };
constexpr size_t SV_TEAMS_TABLE_LEA_DISP = 3;

///////////////////////////////////////////////////////////////////////////////
// Patch sites
///////////////////////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
// Purpose: bits a SendPropInt needs for the values 0..nMax
//-----------------------------------------------------------------------------
constexpr int SvTeams_PropBits(const int nMax, const bool bUnsigned)
{
	int nBits = 0;

	while ((nMax >> nBits) != 0)
		nBits++;

	return nBits + (bUnsigned ? 0 : 1);
}

struct SvTeamsSite_t
{
	const char* pszName;
	SvMaxPlayersSite_t site;
	int64 nStock; // Operand of the stock bytes.
	int64 nSdk;   // Operand written.
};

#define SV_TEAMS_NBITS_SITE(rva, bits) { rva, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, bits, 0x00, 0x00, 0x00 } }

static constexpr SvTeamsSite_t s_SvTeamsSites[] =
{
	// CR1MPGameRules constructor: 'cmp ebp,0Eh', teams created.
	{ "CR1MPGameRules team count", { 0x5A692F, 3, 2, SV_OPERAND_S8, { 0x83, 0xFD, 0x0E } }, TEAM_COUNT_STOCK, TEAM_COUNT_SDK },
	// DT_Team builder 0x21B8B0: m_iTeamTeamNum, flags edi = 0 (signed).
	{ "DT_Team m_iTeamTeamNum bits", SV_TEAMS_NBITS_SITE(0x21B9B9, 0x05), SvTeams_PropBits(TEAM_ARRAY_STOCK - 1, false), SvTeams_PropBits(TEAM_COUNT_SDK - 1, false) },
	// DT_BaseEntity builder 0x3A2490: m_spottedByTeams, one bit per team, unsigned.
	{ "DT_BaseEntity m_spottedByTeams bits", SV_TEAMS_NBITS_SITE(0x3A2E3A, 0x10), TEAM_ARRAY_STOCK, TEAM_COUNT_SDK },
	// IsSpottedByTeam 0x3CC910: 'cmp edx,0Fh; ja' and the error message's maximum.
	{ "IsSpottedByTeam bound", { 0x3CC914, 3, 2, SV_OPERAND_S8, { 0x83, 0xFA, 0x0F } }, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1 },
	{ "IsSpottedByTeam message maximum", { 0x3CC92A, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x0F, 0x00, 0x00, 0x00 } }, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1 },
	// Minimap_CreatePingForTeam 0x2857F0: 'cmp ecx,0Fh; ja'; the team only
	// selects the recipients (CTeamRecipientFilter 0x1E80E0).
	{ "Minimap_CreatePingForTeam bound", { 0x285813, 3, 2, SV_OPERAND_S8, { 0x83, 0xF9, 0x0F } }, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1 },
	// CTeamSpawnPoint spawn 0x21DDB0: 'cmp eax,10h; jg remove' (team <= 16
	// stays, then needs a CTeam).
	{ "CTeamSpawnPoint spawn team bound", { 0x21E1FB, 3, 2, SV_OPERAND_S8, { 0x83, 0xF8, 0x10 } }, TEAM_ARRAY_STOCK, TEAM_COUNT_SDK },
	// 0x2210A0: 'dec eax; cmp eax,0Fh; jbe keep' (team 1..16 stays).
	{ "CTeamSpawnPoint team range", { 0x2210B6, 3, 2, SV_OPERAND_S8, { 0x83, 0xF8, 0x0F } }, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1 },
	// CAI_Cluster: allocation in the AIN loader, sized delete in its clear
	// 0x36AF80, and the two fields behind the per-team array.
	{ "CAI_Cluster allocation", { 0x365E01, 5, 1, SV_OPERAND_S32, { 0xB9, 0xA0, 0x00, 0x00, 0x00 } }, 0xA0, AI_CLUSTER_SIZE },
	{ "CAI_Cluster sized delete", { 0x36AFC1, 5, 1, SV_OPERAND_S32, { 0xBA, 0xA0, 0x00, 0x00, 0x00 } }, 0xA0, AI_CLUSTER_SIZE },
	{ "CAI_Cluster m_nSafety load", { 0x365FF8, 7, 3, SV_OPERAND_S32, { 0x41, 0x88, 0x86, 0x9C, 0x00, 0x00, 0x00 } }, 0x9C, AI_CLUSTER_SAFETY_OFFSET },
	{ "CAI_Cluster m_flSafetyCost load", { 0x36602C, 9, 5, SV_OPERAND_S32, { 0xF3, 0x41, 0x0F, 0x11, 0x86, 0x98, 0x00, 0x00, 0x00 } }, 0x98, AI_CLUSTER_SAFETY_COST_OFFSET },
	{ "CAI_Cluster m_nSafety default", { 0x366037, 8, 3, SV_OPERAND_S32, { 0x41, 0xC6, 0x86, 0x9C, 0x00, 0x00, 0x00, 0x0A } }, 0x9C, AI_CLUSTER_SAFETY_OFFSET },
	{ "CAI_Cluster m_flSafetyCost default", { 0x36603F, 7, 3, SV_OPERAND_S32, { 0x45, 0x89, 0xA6, 0x98, 0x00, 0x00, 0x00 } }, 0x98, AI_CLUSTER_SAFETY_COST_OFFSET },
	{ "CAI_Cluster m_flSafetyCost read", { 0x36ED66, 9, 5, SV_OPERAND_S32, { 0xF3, 0x41, 0x0F, 0x59, 0x81, 0x98, 0x00, 0x00, 0x00 } }, 0x98, AI_CLUSTER_SAFETY_COST_OFFSET },
};

// Checked only: the instructions around the patched ones that the patch
// relies on, and the props and natives that stay unchanged.
static constexpr SvTeamsSite_t s_SvTeamsCheckedSites[] =
{
	{ "DT_Team flags (edi)", { 0x21B9B2, 4, 0, SV_OPERAND_NONE, { 0x89, 0x7C, 0x24, 0x28 } }, 0, 0 },
	{ "DT_Team builder xor edi", { 0x21B8D0, 2, 0, SV_OPERAND_NONE, { 0x33, 0xFF } }, 0, 0 },
	{ "m_spottedByTeams flags (unsigned)", { 0x3A2E2C, 8, 0, SV_OPERAND_NONE, { 0xC7, 0x44, 0x24, 0x28, 0x01, 0x00, 0x00, 0x00 } }, 0, 0 },
	{ "m_spottedByTeams offset", { 0x3A2E34, 6, 0, SV_OPERAND_NONE, { 0x41, 0xB8, 0xF0, 0x05, 0x00, 0x00 } }, 0, 0 },
	// Team numbers on the wire that already hold TEAM_COUNT_SDK - 1.
	{ "DT_BaseEntity m_iTeamNum bits", SV_TEAMS_NBITS_SITE(0x3A2893, 0x0F), 15, 15 },
	{ "DT_HardPointEntity m_iTeamNum bits", SV_TEAMS_NBITS_SITE(0x214F70, 0x0F), 15, 15 },
	{ "m_iTeamNum bits (0x1A47D0)", SV_TEAMS_NBITS_SITE(0x1A4D25, 0x0F), 15, 15 },
	{ "DT_PlayerResource m_iTeam bits", SV_TEAMS_NBITS_SITE(0x51CB5D, 0x06), 6, 6 },
	{ "DT_PlayerResource m_iTeam flags (ebx)", { 0x51CB59, 4, 0, SV_OPERAND_NONE, { 0x89, 0x5C, 0x24, 0x28 } }, 0, 0 },
	{ "DT_PlayerResource builder xor ebx", { 0x51C919, 2, 0, SV_OPERAND_NONE, { 0x33, 0xDB } }, 0, 0 },
	// Minimap visibility natives: team bound 13 and player bit base 14.
	{ "Minimap_AlwaysShow team bound", { 0x3C1246, 3, 2, SV_OPERAND_S8, { 0x83, 0xFA, 0x0D } }, TEAM_COUNT_MINIMAP_MASK - 1, TEAM_COUNT_MINIMAP_MASK - 1 },
	{ "Minimap_Hide team bound", { 0x3C1376, 3, 2, SV_OPERAND_S8, { 0x83, 0xFA, 0x0D } }, TEAM_COUNT_MINIMAP_MASK - 1, TEAM_COUNT_MINIMAP_MASK - 1 },
	{ "Minimap_DisplayDefault team bound", { 0x3C149D, 3, 2, SV_OPERAND_S8, { 0x83, 0xFA, 0x0D } }, TEAM_COUNT_MINIMAP_MASK - 1, TEAM_COUNT_MINIMAP_MASK - 1 },
	{ "Minimap_AlwaysShow player bit base", { 0x3C12E0, 3, 2, SV_OPERAND_S8, { 0x83, 0xC1, 0x0E } }, TEAM_COUNT_MINIMAP_MASK, TEAM_COUNT_MINIMAP_MASK },
	{ "Minimap_Hide player bit base", { 0x3C1417, 3, 2, SV_OPERAND_S8, { 0x83, 0xC1, 0x0E } }, TEAM_COUNT_MINIMAP_MASK, TEAM_COUNT_MINIMAP_MASK },
	{ "Minimap_DisplayDefault player bit base", { 0x3C150E, 3, 2, SV_OPERAND_S8, { 0x83, 0xC1, 0x0E } }, TEAM_COUNT_MINIMAP_MASK, TEAM_COUNT_MINIMAP_MASK },
	// Readers of m_spottedByTeams that stay native (32-bit masks).
	{ "AI spotted test rol (0x3834E0)", { 0x3835C7, 2, 0, SV_OPERAND_NONE, { 0xD3, 0xC0 } }, 0, 0 },
	{ "AI spotted test (0x3834E0)", { 0x3836D1, 6, 0, SV_OPERAND_NONE, { 0x85, 0x83, 0xF0, 0x05, 0x00, 0x00 } }, 0, 0 },
	{ "AI spotted test rol (0x383830)", { 0x383947, 3, 0, SV_OPERAND_NONE, { 0x41, 0xD3, 0xC7 } }, 0, 0 },
	{ "AI spotted test (0x383830)", { 0x3839DC, 7, 0, SV_OPERAND_NONE, { 0x44, 0x85, 0xBB, 0xF0, 0x05, 0x00, 0x00 } }, 0, 0 },
	{ "IsSpottedByTeam mask read", { 0x3CC919, 6, 0, SV_OPERAND_NONE, { 0x8B, 0x81, 0xF0, 0x05, 0x00, 0x00 } }, 0, 0 },
	{ "spotted mask reset (0x3C05E0)", { 0x3C067F, 6, 0, SV_OPERAND_NONE, { 0x89, 0xAB, 0xF0, 0x05, 0x00, 0x00 } }, 0, 0 },
};

#undef SV_TEAMS_NBITS_SITE

//-----------------------------------------------------------------------------
// Purpose: every operand is its stock value and every new one fits
//-----------------------------------------------------------------------------
constexpr bool SvTeams_SitesAreConsistent()
{
	for (const SvTeamsSite_t& s : s_SvTeamsSites)
	{
		if (!SvMaxPlayers_SiteIsWellFormed(s.site) || s.site.eOperand == SV_OPERAND_NONE)
			return false;

		if (SvMaxPlayers_ReadOperand(s.site) != s.nStock || !SvMaxPlayers_OperandFits(s.site.eOperand, s.nSdk))
			return false;
	}

	for (const SvTeamsSite_t& s : s_SvTeamsCheckedSites)
	{
		if (!SvMaxPlayers_SiteIsWellFormed(s.site))
			return false;

		if (s.site.eOperand != SV_OPERAND_NONE && SvMaxPlayers_ReadOperand(s.site) != s.nStock)
			return false;
	}

	return true;
}
static_assert(SvTeams_SitesAreConsistent());

// Unchanged props hold every SDK team: signed 15 and 6 bits.
static_assert(SvTeams_PropBits(TEAM_COUNT_SDK - 1, false) <= 6);
static_assert(SvTeams_PropBits(TEAM_ARRAY_STOCK - 1, false) == 5);
static_assert(TEAM_COUNT_SDK == 32 ? SvTeams_PropBits(TEAM_COUNT_SDK - 1, false) == 6 : true);
// The stock CAI_Cluster layout the patches start from.
static_assert(0x58 + TEAM_ARRAY_STOCK * 4 == 0x98);
static_assert(AI_CLUSTER_TEAM_TIME_OFFSET == 0x58);

//-----------------------------------------------------------------------------
// Index patches of the two native TeamData readers that stay: both form
// 'team * 0x30' and add it to the object; the patch makes the index 0, so
// they read TeamData[0], which their hooks fill.
//-----------------------------------------------------------------------------
// Debug overlay text 0x21ECD0: 'lea r13,[rbx+rbx*2]' -> 'xor r13d,r13d; nop'
// (followed by 'shl r13,4; add r13,r14').
constexpr QWORD SV_TEAMS_DEBUGTEXT_INDEX_RVA = 0x21ED1C;
static const uint8 s_SvTeamsDebugTextIndex[] = { 0x4C, 0x8D, 0x2C, 0x5B };
static const uint8 s_SvTeamsDebugTextIndexSdk[] = { 0x45, 0x31, 0xED, 0x90 };
// CalculateRating 0x220710: 'lea rdx,[rdi+rdi*2]' -> 'xor edx,edx; xchg ax,ax'
// (followed by 'add rdx,rdx'; operands '[rbx+rdx*8+0x66C..]').
constexpr QWORD SV_TEAMS_RATING_INDEX_RVA = 0x22075A;
static const uint8 s_SvTeamsRatingIndex[] = { 0x48, 0x8D, 0x14, 0x7F };
static const uint8 s_SvTeamsRatingIndexSdk[] = { 0x31, 0xD2, 0x66, 0x90 };
static_assert(sizeof(s_SvTeamsDebugTextIndex) == sizeof(s_SvTeamsDebugTextIndexSdk));
static_assert(sizeof(s_SvTeamsRatingIndex) == sizeof(s_SvTeamsRatingIndexSdk));
// GetRatingData 0x220340 (TeamData of the team of the last CalculateRating,
// global 0xE2A9BC): 'lea rcx,[rax+rax*2]' -> 'xor ecx,ecx; xchg ax,ax'
// (followed by 'add rcx,rcx'; operands '[rdi+rcx*8+0x66C..]').
constexpr QWORD SV_TEAMS_RATINGDATA_INDEX_RVA = 0x2203BB;
static const uint8 s_SvTeamsRatingDataIndex[] = { 0x48, 0x8D, 0x0C, 0x40 };
static const uint8 s_SvTeamsRatingDataIndexSdk[] = { 0x31, 0xC9, 0x66, 0x90 };
static_assert(sizeof(s_SvTeamsRatingDataIndex) == sizeof(s_SvTeamsRatingDataIndexSdk));
// Team of the last CalculateRating (stored by 0x22078B).
constexpr QWORD SV_TEAMS_RATING_TEAM_RVA = 0xE2A9BC;
static const int* s_pSvTeamsRatingTeam;

//-----------------------------------------------------------------------------
// CAI_Cluster zeroing in the AIN loader: eight 'mov [r14+58h..90h],r12'
// (r12 = 0, r14 = the new cluster) clear float[16]. Replaced by a 'rep stosd'
// over float[TEAM_COUNT_SDK]; rax, rcx and the flags are dead here (the next
// instructions load them), rdi holds the file buffer and is saved.
//-----------------------------------------------------------------------------
constexpr QWORD SV_TEAMS_CLUSTER_ZERO_RVA = 0x365FB9;
static const uint8 s_SvTeamsClusterZero[] =
{
	0x4D, 0x89, 0x66, 0x58,                   // mov [r14+58h],r12
	0x4D, 0x89, 0x66, 0x60,                   // mov [r14+60h],r12
	0x4D, 0x89, 0x66, 0x68,                   // mov [r14+68h],r12
	0x4D, 0x89, 0x66, 0x70,                   // mov [r14+70h],r12
	0x4D, 0x89, 0x66, 0x78,                   // mov [r14+78h],r12
	0x4D, 0x89, 0xA6, 0x80, 0x00, 0x00, 0x00, // mov [r14+80h],r12
	0x4D, 0x89, 0xA6, 0x88, 0x00, 0x00, 0x00, // mov [r14+88h],r12
	0x4D, 0x89, 0xA6, 0x90, 0x00, 0x00, 0x00, // mov [r14+90h],r12
};
// 'mov r15,[rbp+67h]' that follows.
static const uint8 s_SvTeamsClusterZeroNext[] = { 0x4C, 0x8B, 0x7D, 0x67 };

static_assert(AI_CLUSTER_TEAM_TIME_OFFSET <= INT8_MAX);

static constexpr uint8 s_SvTeamsClusterZeroSdkCode[] =
{
	0x57,                                          // push rdi
	0x49, 0x8D, 0x7E, uint8(AI_CLUSTER_TEAM_TIME_OFFSET), // lea rdi,[r14+58h]
	0x31, 0xC0,                                    // xor eax,eax
	0xB9, uint8(TEAM_COUNT_SDK), 0x00, 0x00, 0x00, // mov ecx,TEAM_COUNT_SDK
	0xF3, 0xAB,                                    // rep stosd
	0x5F,                                          // pop rdi
	0xEB, 0x00,                                    // jmp past the block (rel8 set below)
};
static_assert(sizeof(s_SvTeamsClusterZeroSdkCode) <= sizeof(s_SvTeamsClusterZero));
static_assert(sizeof(s_SvTeamsClusterZero) - sizeof(s_SvTeamsClusterZeroSdkCode) <= INT8_MAX);

///////////////////////////////////////////////////////////////////////////////
// Team spotting (CBaseEntity 0x3C06C0)
///////////////////////////////////////////////////////////////////////////////
// Times the stock code keeps at CBaseEntity +0x570 (first) and +0x5B0
// (last), for the entity in one handle slot.
struct SvTeamSpotting_t
{
	bool m_bUsed;
	int m_nHandle;
	float m_flFirstSeen[TEAM_COUNT_SDK];
	float m_flLastSeen[TEAM_COUNT_SDK];
};

static SvTeamSpotting_t s_SvTeamSpotting[SV_TEAMS_ENTITY_ENTRIES];

//-----------------------------------------------------------------------------
// Purpose: the spotting times of an entity, zeroed for a new entity in the
//          slot (the stock arrays start zeroed with the object)
//-----------------------------------------------------------------------------
static SvTeamSpotting_t* SvTeams_GetSpotting(const CBaseEntity* const pEntity)
{
	int nHandle;
	const int nSlot = SvTeams_EntitySlot(pEntity, nHandle);

	if (nSlot < 0)
		return nullptr;

	SvTeamSpotting_t& spotting = s_SvTeamSpotting[nSlot];

	if (!spotting.m_bUsed || spotting.m_nHandle != nHandle)
	{
		memset(&spotting, 0, sizeof(spotting));
		spotting.m_bUsed = true;
		spotting.m_nHandle = nHandle;
	}

	return &spotting;
}

//-----------------------------------------------------------------------------
// Purpose: the stock spotting update with per-team times for TEAM_COUNT_SDK
//          teams. Every live enemy player of a playable team whose view cone
//          and line of sight reach the entity refreshes that team's last-seen
//          time; after teamSpot_lockOnTime of continuous sight (gaps up to
//          teamSpot_lockOnTimeForgiveness) the team's bit in m_spottedByTeams
//          is set, and teamSpot_lockOffTime without sight clears it.
// Output : the number of players tested against the view cone
//-----------------------------------------------------------------------------
static int SvTeams_UpdateTeamSpotting(CBaseEntity* const pThis)
{
	if (!pThis->IsAlive())
		return 0;

	const Vector vecCenter = pThis->WorldSpaceCenter();
	const int nMyTeam = SvTeams_GetTeam(pThis);

	if (nMyTeam == 0 || nMyTeam == 1)
		return 0;

	SvTeamSpotting_t* const pTimes = SvTeams_GetSpotting(pThis);

	if (!pTimes)
		return 0;

	const CGlobalVars* const pGlobals = *g_ppServerGameGlobals;
	const float flNow = pGlobals->curtime;
	uint32* const pnMask = reinterpret_cast<uint32*>(reinterpret_cast<uint8*>(pThis) + SV_TEAMS_ENTITY_SPOTTED_MASK_OFFSET);
	int nTested = 0;

	// The stock loop stops after player 16 (0x3C0A91) and so does this one.
	// Testing every client slot costs one FVisible trace per enemy player in
	// the view cone for every spotted entity, every update: with 63 players
	// that held the server at 8% of real time (Survival Trios on Kings
	// Canyon). Players 17 and up do not spot, as in the stock game.
	const int nLastSpotter = pGlobals->maxClients < MAX_PLAYERS_STOCK ? pGlobals->maxClients : MAX_PLAYERS_STOCK;
	for (int i = 1; i <= nLastSpotter; i++)
	{
		CBaseEntity* const pPlayer = SvMaxPlayers_PlayerByIndex(i);

		if (!pPlayer || !pPlayer->IsAlive() || pPlayer == pThis)
			continue;

		const int nTeam = SvTeams_GetTeam(pPlayer);

		// Stock: 'cmp r14d,esi(1); jbe skip' (unsigned); a team outside the
		// SDK storage is skipped too.
		if (nTeam == nMyTeam || static_cast<uint32>(nTeam) < static_cast<uint32>(SV_TEAMS_FIRST_PLAYABLE)
			|| static_cast<uint32>(nTeam) >= static_cast<uint32>(TEAM_COUNT_SDK))
			continue;

		if (flNow == pTimes->m_flLastSeen[nTeam])
			continue;

		const Vector vecEye = pPlayer->EyePosition();
		float flUnused;
		const float flFov = v_SvTeams_GetPlayerFov(pPlayer, &flUnused);
		const QAngle angEye = pPlayer->EyeAngles();

		// AngleVectors forward.
		const float flYaw = angEye.y * SV_TEAMS_DEG2RAD;
		const float flSinYaw = v_SvTeams_Sin(flYaw);
		const float flCosYaw = v_SvTeams_Cos(flYaw);
		const float flPitch = angEye.x * SV_TEAMS_DEG2RAD;
		const float flSinPitch = v_SvTeams_Sin(flPitch);
		const float flCosPitch = v_SvTeams_Cos(flPitch);
		const float flForwardX = flCosPitch * flCosYaw;
		const float flForwardY = flCosPitch * flSinYaw;
		const float flForwardZ = -flSinPitch;

		const float flConeCos = v_SvTeams_HalfFovCos(flFov * 0.5f * SV_TEAMS_DEG2RAD);

		const float flDeltaX = vecCenter.x - vecEye.x;
		const float flDeltaY = vecCenter.y - vecEye.y;
		const float flDeltaZ = vecCenter.z - vecEye.z;
		const float flDot = flDeltaY * flForwardY + flDeltaX * flForwardX + flDeltaZ * flForwardZ;
		const float flConeLengthSqr = (flDeltaY * flDeltaY + flDeltaX * flDeltaX + flDeltaZ * flDeltaZ) * flConeCos * flConeCos;

		nTested++;

		bool bInCone;
		if (flConeCos > 0.0f)
			bInCone = flDot >= 0.0f && flDot * flDot >= flConeLengthSqr;
		else
			bInCone = flDot > 0.0f || flConeLengthSqr >= flDot * flDot;

		if (!bInCone || !pPlayer->FVisible(pThis, SV_TEAMS_SPOTTING_TRACE_MASK, nullptr))
			continue;

		const uint32 nBit = 1u << nTeam;

		if (*pnMask & nBit)
		{
			pTimes->m_flLastSeen[nTeam] = flNow;
			continue;
		}

		if (flNow - pTimes->m_flLastSeen[nTeam] > SvTeams_ConVarFloat(s_ppSvTeamsCvarForgiveness))
			pTimes->m_flFirstSeen[nTeam] = flNow;

		pTimes->m_flLastSeen[nTeam] = flNow;

		if (flNow - pTimes->m_flFirstSeen[nTeam] >= SvTeams_ConVarFloat(s_ppSvTeamsCvarLockOnTime))
		{
			const uint32 nNewMask = *pnMask | nBit;

			if (*pnMask != nNewMask)
			{
				UTIL_NetworkStateChanged(pThis);
				*pnMask = nNewMask;
			}
		}
	}

	for (int nTeam = 0; nTeam < TEAM_COUNT_SDK; nTeam++)
	{
		const uint32 nBit = 1u << nTeam;

		if (!(*pnMask & nBit) || !(flNow - pTimes->m_flLastSeen[nTeam] >= SvTeams_ConVarFloat(s_ppSvTeamsCvarLockOffTime)))
			continue;

		const uint32 nNewMask = *pnMask & ~nBit;

		if (*pnMask != nNewMask)
		{
			UTIL_NetworkStateChanged(pThis);
			*pnMask = nNewMask;
		}
	}

	return nTested;
}

DECLARE_HOOK(VServerMaxTeamsUpdateTeamSpotting,
	"server_local.dll + 0x3C06C0 : 40 53 48 81 EC 30 01 00 00 48 8B 01 48 8B D9",
	[](auto&, CBaseEntity* const pThis) -> int
{
	return SvTeams_UpdateTeamSpotting(pThis);
});

///////////////////////////////////////////////////////////////////////////////
// CTeamSpawnPoint TeamData
///////////////////////////////////////////////////////////////////////////////
struct SvSpawnPointTeams_t
{
	int m_nHandle;
	SvSpawnPointTeamData_t m_Teams[TEAM_COUNT_SDK];
};

// Allocated on first use per handle slot, kept until the process exits.
static SvSpawnPointTeams_t* s_pSvSpawnPointTeams[SV_TEAMS_ENTITY_ENTRIES];

//-----------------------------------------------------------------------------
// Purpose: the TeamData of a spawn point, zeroed for a new entity in the slot
//          (the stock member array starts zeroed with the object)
//-----------------------------------------------------------------------------
SvSpawnPointTeamData_t* SvTeams_GetSpawnPointTeamData(CBaseEntity* const pSpawnPoint)
{
	int nHandle;
	const int nSlot = SvTeams_EntitySlot(pSpawnPoint, nHandle);

	if (nSlot < 0)
		return nullptr;

	SvSpawnPointTeams_t*& pTeams = s_pSvSpawnPointTeams[nSlot];

	if (!pTeams)
	{
		pTeams = new SvSpawnPointTeams_t;
		memset(pTeams, 0, sizeof(*pTeams));
		pTeams->m_nHandle = nHandle;
	}
	else if (pTeams->m_nHandle != nHandle)
	{
		memset(pTeams, 0, sizeof(*pTeams));
		pTeams->m_nHandle = nHandle;
	}

	return pTeams->m_Teams;
}

// Per team: the near-ally weights ([0..2]) and the enemy weights ([3..5])
// that 0x21F8F0 accumulates, per category.
struct SvSpawnPointWeights_t
{
	float m_flWeights[SV_TEAMS_TEAMDATA_CATEGORIES * 2];
};

//-----------------------------------------------------------------------------
// Purpose: adds one team member at 'vecPosition' with TeamData category
//          'nCategory' to the team's weights and nearest distances
//-----------------------------------------------------------------------------
static void SvTeams_AccumulateMember(const Vector& vecOrigin, const Vector& vecPosition, const int nTeam, const int nCategory,
	SvSpawnPointWeights_t& weights, float* const pNearestSqr)
{
	const float flDeltaY = vecPosition.y - vecOrigin.y;
	const float flDeltaX = vecPosition.x - vecOrigin.x;
	const float flDeltaZ = vecPosition.z - vecOrigin.z;
	const float flDistSqr = flDeltaY * flDeltaY + flDeltaX * flDeltaX + flDeltaZ * flDeltaZ;

	v_SvTeams_TeamDataAccumulate(int64(nTeam) * 3, nCategory, flDistSqr, weights.m_flWeights, pNearestSqr);
}

//-----------------------------------------------------------------------------
// Purpose: the TeamData category of a player of a team, or -1
//-----------------------------------------------------------------------------
static int SvTeams_PlayerCategory(CBaseEntity* const pPlayer, Vector& vecPosition)
{
	int nKind;
	uint8* const pPlayerBytes = reinterpret_cast<uint8*>(pPlayer);
	CBaseEntity* const pOccupied = static_cast<CBaseEntity*>(Server_EntityFromHandle(
		*reinterpret_cast<const uint32*>(pPlayerBytes + SV_TEAMS_PLAYER_SPAWNPOINT_HANDLE_OFFSET)));
	CBaseEntity* const pSpawnPoint = pOccupied
		? static_cast<CBaseEntity*>(v_SvTeams_RTDynamicCast(pOccupied, 0, s_pSvTeamsTypeBaseEntity, s_pSvTeamsTypeSpawnPoint, 0))
		: nullptr;

	if (pSpawnPoint)
	{
		using SpawnPointKindFn_t = int(*)(CBaseEntity*);
		nKind = (*reinterpret_cast<SpawnPointKindFn_t* const*>(pSpawnPoint))[SV_TEAMS_SPAWNPOINT_KIND_SLOT](pSpawnPoint);
		vecPosition = pSpawnPoint->GetAbsOrigin();
	}
	else
	{
		if (!pPlayer->IsAlive())
			return -1;

		int nClass = *reinterpret_cast<const int*>(pPlayerBytes + SV_TEAMS_PLAYER_CLASS_OFFSET);
		if (nClass < 0)
			nClass = *reinterpret_cast<const int*>(pPlayerBytes + SV_TEAMS_PLAYER_DEFAULT_CLASS_OFFSET);

		const CStaticClassRecord* const pRecord = (*g_ppServerStaticClassSystem)->GetClassRecord(nClass);
		nKind = *reinterpret_cast<const int*>(reinterpret_cast<const uint8*>(pRecord) + SV_TEAMS_CLASSRECORD_KIND_OFFSET);
		vecPosition = pPlayer->GetAbsOrigin();
	}

	if (nKind < 0 || nKind >= SV_TEAMS_TEAMDATA_KINDS)
		return -1;

	return s_pSvTeamsTeamDataCategory[nKind];
}

//-----------------------------------------------------------------------------
// Purpose: the stock TeamData update (0x21FA00) for TEAM_COUNT_SDK teams.
//          Once per frame: per playable team, the weights of its players
//          and NPCs near the point and their nearest distances; then per
//          team the sums and minimums over the other teams
//-----------------------------------------------------------------------------
static void SvTeams_UpdateSpawnPointTeamData(CBaseEntity* const pSpawnPoint)
{
	const CGlobalVars* const pGlobals = *g_ppServerGameGlobals;
	float* const pflUpdateTime = reinterpret_cast<float*>(reinterpret_cast<uint8*>(pSpawnPoint) + SV_TEAMS_SPAWNPOINT_UPDATE_TIME_OFFSET);

	if (pGlobals->curtime == *pflUpdateTime)
		return;

	*pflUpdateTime = pGlobals->curtime;

	SvSpawnPointTeamData_t* const pData = SvTeams_GetSpawnPointTeamData(pSpawnPoint);

	if (!pData)
		return;

	const Vector vecOrigin = pSpawnPoint->GetAbsOrigin();
	const int nTeams = *g_pnTeamCount < TEAM_COUNT_SDK ? *g_pnTeamCount : TEAM_COUNT_SDK;
	SvSpawnPointWeights_t weights[TEAM_COUNT_SDK] = {};

	for (int nTeam = SV_TEAMS_FIRST_PLAYABLE; nTeam < nTeams; nTeam++)
	{
		float flNearestSqr[SV_TEAMS_TEAMDATA_CATEGORIES] = { FLT_MAX, FLT_MAX, FLT_MAX };
		CTeam* const pTeam = (*g_ppTeams)[nTeam];

		if (pTeam)
		{
			const int nPlayers = pTeam->GetNumPlayers();

			for (int i = 0; i < nPlayers; i++)
			{
				CBaseEntity* const pPlayer = pTeam->GetPlayer(i);
				Vector vecPosition;
				const int nCategory = SvTeams_PlayerCategory(pPlayer, vecPosition);

				if (nCategory >= 0)
					SvTeams_AccumulateMember(vecOrigin, vecPosition, nTeam, nCategory, weights[nTeam], flNearestSqr);
			}
		}

		CBaseEntity* const* const ppAIs = *s_pnSvTeamsAIs != 0 ? *s_ppSvTeamsAIs : nullptr;

		for (int i = 0; i < *s_pnSvTeamsAIs; i++)
		{
			CBaseEntity* const pNPC = ppAIs[i];

			if (!pNPC->IsAlive() || SvTeams_GetTeam(pNPC) != nTeam)
				continue;

			// Category 0 for a Titan, 2 for any other NPC (0x21FE3A).
			const int nCategory = pNPC->IsTitan() ? 0 : 2;
			SvTeams_AccumulateMember(vecOrigin, pNPC->GetAbsOrigin(), nTeam, nCategory, weights[nTeam], flNearestSqr);
		}

		// A category without a member keeps its previous distance, as stock.
		for (int i = 0; i < SV_TEAMS_TEAMDATA_CATEGORIES; i++)
		{
			if (flNearestSqr[i] < FLT_MAX)
				pData[nTeam].m_flNearestAlly[i] = sqrtf(flNearestSqr[i]);
		}
	}

	for (int nTeam = SV_TEAMS_FIRST_PLAYABLE; nTeam < nTeams; nTeam++)
	{
		SvSpawnPointTeamData_t& data = pData[nTeam];

		for (int i = 0; i < SV_TEAMS_TEAMDATA_CATEGORIES; i++)
		{
			data.m_flAllyScore[i] = weights[nTeam].m_flWeights[i];
			data.m_flEnemyScore[i] = 0.0f;
			data.m_flNearestEnemy[i] = FLT_MAX;
		}

		for (int nOther = SV_TEAMS_FIRST_PLAYABLE; nOther < nTeams; nOther++)
		{
			if (nOther == nTeam)
				continue;

			for (int i = 0; i < SV_TEAMS_TEAMDATA_CATEGORIES; i++)
			{
				data.m_flEnemyScore[i] += weights[nOther].m_flWeights[SV_TEAMS_TEAMDATA_CATEGORIES + i];

				if (pData[nOther].m_flNearestAlly[i] < data.m_flNearestEnemy[i])
					data.m_flNearestEnemy[i] = pData[nOther].m_flNearestAlly[i];
			}
		}
	}
}

DECLARE_HOOK(VServerMaxTeamsSpawnPointUpdate,
	"server_local.dll + 0x21FA00 : 4C 8B DC 49 89 4B 08 57 48 81 EC 80 02 00 00",
	[](auto&, CBaseEntity* const pSpawnPoint) -> void
{
	SvTeams_UpdateSpawnPointTeamData(pSpawnPoint);
});

//-----------------------------------------------------------------------------
// Purpose: the four script getters: category of 'pszClass', then the value of
//          a team in range of g_Teams, otherwise a script error and 0
//-----------------------------------------------------------------------------
static float SvTeams_SpawnPointGetter(CBaseEntity* const pSpawnPoint, const int nTeam, const char* const pszClass,
	float(*const pfnField)(const SvSpawnPointTeamData_t&, int))
{
	const int nCategory = v_SvTeams_TeamDataCategoryForClass(pszClass);

	if (static_cast<uint32>(nTeam) >= static_cast<uint32>(*g_pnTeamCount) || nTeam >= TEAM_COUNT_SDK)
	{
		v_SvTeams_ScriptError("NumNearbyAllies: team %d is invalid", nTeam);
		return 0.0f;
	}

	SvTeams_UpdateSpawnPointTeamData(pSpawnPoint);
	const SvSpawnPointTeamData_t* const pData = SvTeams_GetSpawnPointTeamData(pSpawnPoint);

	if (!pData || nCategory < 0 || nCategory >= SV_TEAMS_TEAMDATA_CATEGORIES)
		return 0.0f;

	return pfnField(pData[nTeam], nCategory);
}

// NearbyEnemyScore (stock TeamData +0x0C).
DECLARE_HOOK(VServerMaxTeamsNearbyEnemyScore,
	"server_local.dll + 0x220140 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20",
	[](auto&, CBaseEntity* const pSpawnPoint, const int nTeam, const char* const pszClass) -> float
{
	return SvTeams_SpawnPointGetter(pSpawnPoint, nTeam, pszClass,
		[](const SvSpawnPointTeamData_t& data, const int i) -> float { return data.m_flEnemyScore[i]; });
});

// NearbyEnemyDistance (stock TeamData +0x24).
DECLARE_HOOK(VServerMaxTeamsNearbyEnemyDistance,
	"server_local.dll + 0x2201C0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20",
	[](auto&, CBaseEntity* const pSpawnPoint, const int nTeam, const char* const pszClass) -> float
{
	return SvTeams_SpawnPointGetter(pSpawnPoint, nTeam, pszClass,
		[](const SvSpawnPointTeamData_t& data, const int i) -> float { return data.m_flNearestEnemy[i]; });
});

// NearbyAllyScore (stock TeamData +0x00).
DECLARE_HOOK(VServerMaxTeamsNearbyAllyScore,
	"server_local.dll + 0x220240 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20",
	[](auto&, CBaseEntity* const pSpawnPoint, const int nTeam, const char* const pszClass) -> float
{
	return SvTeams_SpawnPointGetter(pSpawnPoint, nTeam, pszClass,
		[](const SvSpawnPointTeamData_t& data, const int i) -> float { return data.m_flAllyScore[i]; });
});

// NearbyAllyDistance (stock TeamData +0x18).
DECLARE_HOOK(VServerMaxTeamsNearbyAllyDistance,
	"server_local.dll + 0x2202C0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20",
	[](auto&, CBaseEntity* const pSpawnPoint, const int nTeam, const char* const pszClass) -> float
{
	return SvTeams_SpawnPointGetter(pSpawnPoint, nTeam, pszClass,
		[](const SvSpawnPointTeamData_t& data, const int i) -> float { return data.m_flNearestAlly[i]; });
});

//-----------------------------------------------------------------------------
// Purpose: copies a team's TeamData into the stock TeamData[0], which the
//          index-patched native readers use for every team (zeros for a team
//          outside the SDK storage)
//-----------------------------------------------------------------------------
static void SvTeams_StageTeamData(CBaseEntity* const pSpawnPoint, const int nTeam)
{
	SvSpawnPointTeamData_t* const pStock = reinterpret_cast<SvSpawnPointTeamData_t*>(
		reinterpret_cast<uint8*>(pSpawnPoint) + SV_TEAMS_SPAWNPOINT_TEAMDATA_OFFSET);
	const SvSpawnPointTeamData_t* const pData = SvTeams_GetSpawnPointTeamData(pSpawnPoint);

	if (pData && nTeam >= 0 && nTeam < TEAM_COUNT_SDK)
		*pStock = pData[nTeam];
	else
		memset(pStock, 0, sizeof(*pStock));
}

// CTeamSpawnPoint::CalculateRating (script 'CalculateRating'): class 'nClass'
// weights times the team's TeamData; reads TeamData[0] (0x22075A).
DECLARE_HOOK(VServerMaxTeamsCalculateRating,
	"server_local.dll + 0x220710 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40",
	[](auto& hook, CBaseEntity* const pSpawnPoint, const int nClass, const int nTeam, const float flScriptValue, const float flScriptValueEnemy) -> float
{
	SvTeams_UpdateSpawnPointTeamData(pSpawnPoint);
	SvTeams_StageTeamData(pSpawnPoint, nTeam);
	return hook.Original(pSpawnPoint, nClass, nTeam, flScriptValue, flScriptValueEnemy);
});

// CTeamSpawnPoint GetRatingData (script 'GetRatingData'): returns the parts of
// the last CalculateRating, with the TeamData of its team; reads TeamData[0]
// (0x2203BB).
DECLARE_HOOK(VServerMaxTeamsGetRatingData,
	"server_local.dll + 0x220340 : 48 89 5C 24 08 48 89 7C 24 10 55 48 8D 6C 24 C0",
	[](auto& hook, CBaseEntity* const pSpawnPoint, void* const pScriptVM) -> int
{
	SvTeams_StageTeamData(pSpawnPoint, *s_pSvTeamsRatingTeam);
	return hook.Original(pSpawnPoint, pScriptVM);
});

// Debug overlay text of a spawn point for one team (caller 0x21F370, which
// updates the TeamData first); reads TeamData[0] (0x21ED1C).
DECLARE_HOOK(VServerMaxTeamsSpawnPointDebugText,
	"server_local.dll + 0x21ECD0 : 48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57",
	[](auto& hook, CBaseEntity* const pSpawnPoint, const int nTeam, const int nLine, const int nAlpha) -> int
{
	SvTeams_StageTeamData(pSpawnPoint, nTeam);
	return hook.Original(pSpawnPoint, nTeam, nLine, nAlpha);
});

///////////////////////////////////////////////////////////////////////////////
// CTeamplayRules team names (RecountTeams 0x224490)
///////////////////////////////////////////////////////////////////////////////
static char s_szSvTeamsTeamNames[TEAM_COUNT_SDK][SV_TEAMS_TEAMNAME_LENGTH];
static int s_nSvTeamsTeamScores[TEAM_COUNT_SDK];

//-----------------------------------------------------------------------------
// Purpose: ASCII case-insensitive equality, as the stock comparison
//-----------------------------------------------------------------------------
static bool SvTeams_NamesEqual(const char* pszA, const char* pszB)
{
	for (;; pszA++, pszB++)
	{
		char a = *pszA;
		char b = *pszB;

		if (a >= 'A' && a <= 'Z')
			a = char(a + ('a' - 'A'));
		if (b >= 'A' && b <= 'Z')
			b = char(b + ('a' - 'A'));

		if (a != b)
			return false;
		if (a == '\0')
			return true;
	}
}

static int SvTeams_GetTeamIndex(const char* const pszName)
{
	if (!pszName || !*pszName)
		return -1;

	for (int i = 0; i < *s_pSvTeamsNumTeams; i++)
	{
		if (SvTeams_NamesEqual(s_szSvTeamsTeamNames[i], pszName))
			return i;
	}

	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: appends a team name; the stock code has no bound, names past
//          TEAM_COUNT_SDK are dropped
//-----------------------------------------------------------------------------
static void SvTeams_AppendTeamName(const char* const pszName)
{
	const int nIndex = *s_pSvTeamsNumTeams;

	if (nIndex >= TEAM_COUNT_SDK)
		return;

	*s_pSvTeamsNumTeams = nIndex + 1;
	s_nSvTeamsTeamScores[nIndex] = 0;
	strncpy(s_szSvTeamsTeamNames[nIndex], pszName, SV_TEAMS_TEAMNAME_LENGTH);
	s_szSvTeamsTeamNames[nIndex][SV_TEAMS_TEAMNAME_LENGTH - 1] = '\0';
}

DECLARE_HOOK(VServerMaxTeamsRecountTeams,
	"server_local.dll + 0x224490 : 48 89 5C 24 18 55 56 57 41 54 41 55 B8 20 10 00 00",
	[](auto&, void* const pGameRules) -> void
{
	uint8* const pRules = static_cast<uint8*>(pGameRules);
	bool& bNoNewTeams = *reinterpret_cast<bool*>(pRules + SV_TEAMS_GAMERULES_NO_NEW_TEAMS_OFFSET);

	*s_pSvTeamsNumTeams = 0;

	// Teams of the gamerules team list, ';' separated.
	char szTeamList[SV_TEAMS_TEAMLIST_LENGTH];
	strncpy(szTeamList, reinterpret_cast<const char*>(pRules + SV_TEAMS_GAMERULES_TEAMLIST_OFFSET), sizeof(szTeamList));
	szTeamList[sizeof(szTeamList) - 1] = '\0';

	char* pszContext = nullptr;

	for (char* pszToken = strtok_s(szTeamList, ";", &pszContext); pszToken && *pszToken; pszToken = strtok_s(nullptr, ";", &pszContext))
	{
		if (SvTeams_GetTeamIndex(pszToken) < 0)
			SvTeams_AppendTeamName(pszToken);
	}

	if (*s_pSvTeamsNumTeams < 2)
	{
		*s_pSvTeamsNumTeams = 0;
		bNoNewTeams = false;
	}

	memset(s_nSvTeamsTeamScores, 0, sizeof(s_nSvTeamsTeamScores));

	// Teams of the connected players.
	const CGlobalVars* const pGlobals = *g_ppServerGameGlobals;

	for (int i = 1; i <= pGlobals->maxClients; i++)
	{
		CBaseEntity* const pPlayer = SvMaxPlayers_PlayerByIndex(i);

		if (!pPlayer)
			continue;

		const int nTeam = SvTeams_GetTeam(pPlayer);
		const CTeam* const pTeam = (nTeam >= 0 && nTeam < *g_pnTeamCount) ? (*g_ppTeams)[nTeam] : nullptr;
		const char* const pszName = pTeam ? pTeam->GetName() : "";

		if (SvTeams_GetTeamIndex(pszName) < 0 && !bNoNewTeams)
			SvTeams_AppendTeamName(pszName);
	}
});

// CTeamplayRules::GetTeamIndex (gamerules vtable +0x300).
DECLARE_HOOK(VServerMaxTeamsGetTeamIndex,
	"server_local.dll + 0x224320 : 48 89 5C 24 08 48 89 7C 24 10 48 8B DA",
	[](auto&, void* const /*pGameRules*/, const char* const pszName) -> int
{
	return SvTeams_GetTeamIndex(pszName);
});

// CTeamplayRules::GetIndexedTeamName (gamerules vtable +0x308).
DECLARE_HOOK(VServerMaxTeamsGetIndexedTeamName,
	"server_local.dll + 0x224430 : 85 D2 78 1A 3B 15 A2 CE A0 00 7D 12",
	[](auto&, void* const /*pGameRules*/, const int nIndex) -> const char*
{
	if (nIndex < 0 || nIndex >= *s_pSvTeamsNumTeams)
		return "";

	return s_szSvTeamsTeamNames[nIndex];
});

///////////////////////////////////////////////////////////////////////////////
// GetTeamPlayerCount (script native, 0x28C870)
///////////////////////////////////////////////////////////////////////////////
DECLARE_HOOK(VServerMaxTeamsGetTeamPlayerCount,
	"server_local.dll + 0x28C870 : 48 83 EC 28 85 C9 78 18 3B 0D FA 0D 9E 00 7D 10",
	[](auto& hook, const int nTeam) -> int
{
	// The stock code dereferences a null CTeam for a team outside g_Teams.
	if (nTeam < 0 || nTeam >= *g_pnTeamCount)
	{
		v_SvTeams_ScriptError("Invalid team index: %d", nTeam);
		return 0;
	}

	return hook.Original(nTeam);
});

///////////////////////////////////////////////////////////////////////////////
// Team stats for the matchmaking report (0x5A6FF0, called at the end of a
// match from 0x5A7790)
///////////////////////////////////////////////////////////////////////////////
// Fills four stack arrays [TEAM_ARRAY_STOCK] (score +0x88C, +0x97C, +0x980,
// sample average) for every team in g_Teams, then passes them with the count
// to IVEngineServer::ReportTeamMatchmakingStats (slot 191), which reads none
// of them (engine/maxteams_engine.cpp). With TEAM_COUNT_SDK teams the loop
// overran the frame and the server died at the end of every match. The count
// it reads (once, 'mov edi,[g_Teams.m_Size]' at 0x5A7014) is held at the
// stock size for the call; teams past it are left out of the report.
DECLARE_HOOK(VServerMaxTeamsReportTeamStats,
	"server_local.dll + 0x5A6FF0 : 48 89 6C 24 10 48 89 74 24 18 57 48 81 EC 30 01 00 00",
	[](auto& hook) -> void
{
	const int nTeams = *g_pnTeamCount;

	if (nTeams > TEAM_ARRAY_STOCK)
		*g_pnTeamCount = TEAM_ARRAY_STOCK;

	hook.Original();
	*g_pnTeamCount = nTeams;
});

///////////////////////////////////////////////////////////////////////////////
// Minimap visibility natives: per-player bits (0x3C1110)
///////////////////////////////////////////////////////////////////////////////
// Minimap_AlwaysShow/Hide/DisplayDefault (0x3C1220, 0x3C1350, 0x3C1480, its
// only callers) set bit 'index + 14' of the 32-bit masks with 'shl r,cl'
// (0x3C12E0, 0x3C1417, 0x3C150E), index = entindex - 1. A player bit exists
// for entity indices 1..SV_TEAMS_MINIMAP_LAST_PLAYER only.
constexpr int SV_TEAMS_MINIMAP_MASK_BITS = 32;
// Bit (entindex - 1) + TEAM_COUNT_MINIMAP_MASK must be below 32.
constexpr int SV_TEAMS_MINIMAP_LAST_PLAYER = SV_TEAMS_MINIMAP_MASK_BITS - TEAM_COUNT_MINIMAP_MASK;
static_assert(TEAM_COUNT_MINIMAP_MASK != 14 || SV_TEAMS_MINIMAP_LAST_PLAYER == 18, "entindex 18 owns bit 31");

// Result of the resolver for a null or non-script handle; the natives skip
// the player bit without an error for any non-zero result.
constexpr int SV_TEAMS_MINIMAP_RESOLVE_NO_PLAYER = 1;

DECLARE_HOOK(VServerMaxTeamsMinimapPlayerIndex,
	"server_local.dll + 0x3C1110 : 48 89 74 24 10 57 48 83 EC 20 48 8B F2 48 8B D1",
	[](auto& hook, void* const hPlayer, int* const pnIndex) -> int
{
	const int nResult = hook.Original(hPlayer, pnIndex);

	if (nResult != 0)
		return nResult;

	const int nEntIndex = *pnIndex + 1;

	if (nEntIndex > SV_TEAMS_MINIMAP_LAST_PLAYER || nEntIndex < 1)
	{
		DevWarning(eDLL_T::SERVER, "MaxTeams: minimap visibility of player entity %d not set: the masks hold players 1..%d only\n",
			nEntIndex, SV_TEAMS_MINIMAP_LAST_PLAYER);
		return SV_TEAMS_MINIMAP_RESOLVE_NO_PLAYER;
	}

	return nResult;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxTeams, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x737840, "48 83 EC 68 83 3D 01 8F 4F 00 00 0F 85 8F 03 00 00").GetPtr(v_SvTeams_Sin);
	Module_CheckedRVA(g_ServerDll, 0x736010, "48 83 EC 68 83 3D 31 A7 4F 00 00 0F 85 CF 02 00 00").GetPtr(v_SvTeams_Cos);
	Module_CheckedRVA(g_ServerDll, 0x64F8C0, "F3 0F 11 44 24 08 48 83 EC 18 F3 0F 10 44 24 20").GetPtr(v_SvTeams_HalfFovCos);
	Module_CheckedRVA(g_ServerDll, 0x4DB940, "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 50").GetPtr(v_SvTeams_GetPlayerFov);
	Module_CheckedRVA(g_ServerDll, 0x21F8F0, "F3 0F 10 2D AC A7 7C 00 4C 63 C2 48 8D 15 FE 06 DE FF").GetPtr(v_SvTeams_TeamDataAccumulate);
	Module_CheckedRVA(g_ServerDll, 0x21DD50, "40 53 48 83 EC 20 48 8D 15 83 68 5B 00 48 8B D9").GetPtr(v_SvTeams_TeamDataCategoryForClass);
	Module_CheckedRVA(g_ServerDll, 0x734E30, "48 89 5C 24 10 48 89 74 24 18 57 41 54 41 55 41 56").GetPtr(v_SvTeams_RTDynamicCast);
	Module_CheckedRVA(g_ServerDll, 0x295F70, "48 8B C4 48 89 48 08 48 89 50 10 4C 89 40 18 4C 89 48").GetPtr(v_SvTeams_ScriptError);

	s_pSvTeamsNumTeams = g_ServerDll.Offset(SV_TEAMS_NUM_TEAMS_RVA).RCast<int*>();
	s_pSvTeamsRatingTeam = g_ServerDll.Offset(SV_TEAMS_RATING_TEAM_RVA).RCast<const int*>();
	s_pSvTeamsTeamDataCategory = Module_CheckedRVA(g_ServerDll, SV_TEAMS_TEAMDATA_CATEGORY_RVA,
		"FF FF FF FF 00 00 00 00 01 00 00 00 FF FF FF FF FF FF FF FF 00 00 00 00").RCast<const int*>();
	s_ppSvTeamsAIs = g_ServerDll.Offset(SV_TEAMS_AI_LIST_RVA).RCast<CBaseEntity** const*>();
	s_pnSvTeamsAIs = g_ServerDll.Offset(SV_TEAMS_AI_COUNT_RVA).RCast<const int*>();
	// RTTI type descriptors: vtable pointer, spare, then the decorated name.
	s_pSvTeamsTypeBaseEntity = Module_CheckedRVA(g_ServerDll, SV_TEAMS_TYPEDESC_BASEENTITY_RVA + 0x10,
		"2E 3F 41 56 43 42 61 73 65 45 6E 74 69 74 79 40 40 00").Offset(-0x10).RCast<void*>();
	s_pSvTeamsTypeSpawnPoint = Module_CheckedRVA(g_ServerDll, SV_TEAMS_TYPEDESC_SPAWNPOINT_RVA + 0x10,
		"2E 3F 41 56 43 54 65 61 6D 53 70 61 77 6E 50 6F 69 6E 74 40 40 00").Offset(-0x10).RCast<void*>();
	s_ppSvTeamsCvarLockOnTime = g_ServerDll.Offset(SV_TEAMS_CVAR_LOCKONTIME_RVA).RCast<uint8* const*>();
	s_ppSvTeamsCvarForgiveness = g_ServerDll.Offset(SV_TEAMS_CVAR_FORGIVENESS_RVA).RCast<uint8* const*>();
	s_ppSvTeamsCvarLockOffTime = g_ServerDll.Offset(SV_TEAMS_CVAR_LOCKOFFTIME_RVA).RCast<uint8* const*>();

	LogFunAdr("CRT sinf (server)", v_SvTeams_Sin);
	LogFunAdr("CRT cosf (server)", v_SvTeams_Cos);
	LogFunAdr("team spotting half-angle cosine", v_SvTeams_HalfFovCos);
	LogFunAdr("CBasePlayer::GetFOV", v_SvTeams_GetPlayerFov);
	LogFunAdr("CTeamSpawnPoint TeamData accumulate", v_SvTeams_TeamDataAccumulate);
	LogFunAdr("CTeamSpawnPoint TeamData category for class", v_SvTeams_TeamDataCategoryForClass);
	LogFunAdr("__RTDynamicCast (server)", v_SvTeams_RTDynamicCast);
	LogFunAdr("ScriptError (server)", v_SvTeams_ScriptError);
	LogVarAdr("CTeamplayRules num_teams", s_pSvTeamsNumTeams);
	LogVarAdr("TeamData category table", s_pSvTeamsTeamDataCategory);
	LogVarAdr("AI manager list", s_ppSvTeamsAIs);

	// Team table: stock names and flags verified, new Survival names.
	s_pSvTeamsTable = reinterpret_cast<SvTeamsTableEntry_t*>(
		MaxPlayers_AllocNearModule(g_ServerDll, sizeof(SvTeamsTableEntry_t) * TEAM_COUNT_SDK, PAGE_READWRITE));

	if (!s_pSvTeamsTable)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxTeams: no memory near server_local.dll for the team table\n");

	for (int i = 0; i < TEAM_COUNT_STOCK; i++)
	{
		const SvTeamsStockName_t& stock = s_SvTeamsStockNames[i];
		MaxPlayers_CheckBytes(g_ServerDll, stock.m_nNameRVA, reinterpret_cast<const uint8*>(stock.m_pszName), strlen(stock.m_pszName) + 1, "team table name");

		const uint8 flag[8] = { stock.m_nFlag };
		MaxPlayers_CheckBytes(g_ServerDll, SV_TEAMS_STOCK_TABLE_RVA + i * sizeof(SvTeamsTableEntry_t) + SV_TEAMS_TABLE_CURSOR_OFFSET,
			flag, sizeof(flag), "team table flag");

		s_pSvTeamsTable[i].m_pszName = reinterpret_cast<const char*>(g_ServerDll.GetModuleBase() + stock.m_nNameRVA);
		s_pSvTeamsTable[i].m_nFlag = stock.m_nFlag;
	}

	for (int i = TEAM_COUNT_STOCK; i < TEAM_COUNT_SDK; i++)
	{
		char* const pszName = s_szSvTeamsSurvivalNames[i - TEAM_COUNT_STOCK];
		snprintf(pszName, SV_TEAMS_SURVIVAL_NAME_LENGTH, "#TEAM_SURVIVAL%d", i - TEAM_SURVIVAL_FIRST);

		s_pSvTeamsTable[i].m_pszName = pszName;
		s_pSvTeamsTable[i].m_nFlag = SV_TEAMS_SURVIVAL_FLAG;
	}

	LogVarAdr("team table (SDK)", s_pSvTeamsTable);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VServerMaxTeamsPatches, VServerMaxTeams, [](CModule&)
{
	// Table layouts and bounds are the same in every process, so a client
	// and a server always agree.
	for (const SvTeamsSite_t& s : s_SvTeamsCheckedSites)
		SvMaxPlayers_CheckSite(s.site, s.pszName);

	for (const SvTeamsSite_t& s : s_SvTeamsSites)
		SvMaxPlayers_PatchSite(s.site, s.nSdk, s.pszName);

	// Team table cursor: 'lea rsi,[table + 8]'.
	{
		MaxPlayers_CheckBytes(g_ServerDll, SV_TEAMS_TABLE_LEA_RVA, s_SvTeamsTableLea, sizeof(s_SvTeamsTableLea), "team table lea");

		const int64 nTarget = int64(reinterpret_cast<uintp>(s_pSvTeamsTable)) + SV_TEAMS_TABLE_CURSOR_OFFSET;
		const int64 nNext = int64(g_ServerDll.GetModuleBase() + SV_TEAMS_TABLE_LEA_RVA + sizeof(s_SvTeamsTableLea));
		const int64 nDisp = nTarget - nNext;

		if (nDisp < INT32_MIN || nDisp > INT32_MAX)
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxTeams: the team table is out of range of server_local.dll+0x%llX\n", SV_TEAMS_TABLE_LEA_RVA);

		const int32 nDisp32 = int32(nDisp);
		MaxPlayers_WriteBytes(g_ServerDll, SV_TEAMS_TABLE_LEA_RVA + SV_TEAMS_TABLE_LEA_DISP, reinterpret_cast<const uint8*>(&nDisp32), sizeof(nDisp32));
	}

	// Native TeamData readers: team index 0.
	MaxPlayers_Patch(g_ServerDll, SV_TEAMS_DEBUGTEXT_INDEX_RVA, s_SvTeamsDebugTextIndex, s_SvTeamsDebugTextIndexSdk,
		sizeof(s_SvTeamsDebugTextIndex), "spawn point debug text team index");
	MaxPlayers_Patch(g_ServerDll, SV_TEAMS_RATING_INDEX_RVA, s_SvTeamsRatingIndex, s_SvTeamsRatingIndexSdk,
		sizeof(s_SvTeamsRatingIndex), "CalculateRating team index");
	MaxPlayers_Patch(g_ServerDll, SV_TEAMS_RATINGDATA_INDEX_RVA, s_SvTeamsRatingDataIndex, s_SvTeamsRatingDataIndexSdk,
		sizeof(s_SvTeamsRatingDataIndex), "GetRatingData team index");

	// CAI_Cluster per-team array zeroing.
	{
		MaxPlayers_CheckBytes(g_ServerDll, SV_TEAMS_CLUSTER_ZERO_RVA + sizeof(s_SvTeamsClusterZero), s_SvTeamsClusterZeroNext,
			sizeof(s_SvTeamsClusterZeroNext), "CAI_Cluster zeroing successor");

		uint8 code[sizeof(s_SvTeamsClusterZero)];
		memset(code, 0xCC, sizeof(code));
		memcpy(code, s_SvTeamsClusterZeroSdkCode, sizeof(s_SvTeamsClusterZeroSdkCode));
		code[sizeof(s_SvTeamsClusterZeroSdkCode) - 1] = uint8(sizeof(s_SvTeamsClusterZero) - sizeof(s_SvTeamsClusterZeroSdkCode));

		MaxPlayers_Patch(g_ServerDll, SV_TEAMS_CLUSTER_ZERO_RVA, s_SvTeamsClusterZero, code, sizeof(code), "CAI_Cluster zeroing");
	}
});
