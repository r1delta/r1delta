//=============================================================================//
//
// Purpose: CPlayerResource with per-player arrays for MAX_PLAYER_ARRAY_SDK
//          entity indices (docs/re/limits.md 1.5.1, Appendix C)
//
// The site table is generated from Appendix C by
// r1delta-rewrite-scratch/players64/gen_playerresource.py, which checks every
// row against the on-disk server_local.dll. The new operands are computed
// here from the layout below; the doc's new bytes only cross-check them.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/maxplayers_server.h"
#include "game/server/maxplayers_playerresource.h"
#include "game/shared/maxplayers_playerresource_net.h"
#include "engine/host_transition_trace.h"
#include "dt_send.h"
#include <chrono>

//-----------------------------------------------------------------------------
// Layout
//-----------------------------------------------------------------------------
// The int arrays of the class, in member order.
enum ESvPlayerResourceArray : uint8
{
	SV_PR_PING,         // m_iPing
	SV_PR_SCORE,        // m_score
	SV_PR_KILLS,        // m_kills
	SV_PR_DEATHS,       // m_deaths
	SV_PR_CONNECTED,    // m_bConnected
	SV_PR_TEAM,         // m_iTeam
	SV_PR_ALIVE,        // m_bAlive
	SV_PR_HEALTH,       // m_iPRHealth
	SV_PR_TITANKILLS,   // m_titanKills
	SV_PR_NPCKILLS,     // m_npcKills
	SV_PR_ASSISTS,      // m_assists
	SV_PR_ASSAULTSCORE, // m_assaultScore
	SV_PR_DEFENSESCORE, // m_defenseScore

	SV_PR_ARRAY_COUNT,
	SV_PR_ARRAY_NONE = SV_PR_ARRAY_COUNT // Site that does not address an array.
};

static constexpr const char* s_pszPlayerResourceArrays[SV_PR_ARRAY_COUNT] =
{
	"m_iPing", "m_score", "m_kills", "m_deaths", "m_bConnected", "m_iTeam", "m_bAlive",
	"m_iPRHealth", "m_titanKills", "m_npcKills", "m_assists", "m_assaultScore", "m_defenseScore"
};

// Stock object (CEntityFactory<CPlayerResource>::GetEntitySize, 0x51D9B0):
// the arrays from +0x638 in member order, then m_nUpdateCounter.
constexpr ptrdiff_t SV_PR_STOCK_ARRAYS_OFFSET = 0x638;
constexpr ptrdiff_t SV_PR_UPDATE_COUNTER_OFFSET = 0x9AC;
constexpr size_t SV_PR_STOCK_OBJECT_SIZE = 0x9B0;
// Object sizes are kept a multiple of 16, as the stock one is.
constexpr size_t SV_PR_OBJECT_ALIGNMENT = 16;
constexpr size_t SV_PR_ELEMENT_SIZE = sizeof(int32);

constexpr ptrdiff_t SvPR_StockArrayOffset(const int nArray)
{
	return SV_PR_STOCK_ARRAYS_OFFSET + static_cast<ptrdiff_t>(nArray * MAX_PLAYER_ARRAY_STOCK * SV_PR_ELEMENT_SIZE);
}

// The SDK arrays follow the stock object in member order; the stock arrays
// stay in place, unused. The factory allocates with calloc, so the appended
// arrays start zeroed.
constexpr ptrdiff_t SV_PR_SDK_ARRAYS_OFFSET = static_cast<ptrdiff_t>(SV_PR_STOCK_OBJECT_SIZE);

constexpr ptrdiff_t SvPR_SdkArrayOffset(const int nArray)
{
	return SV_PR_SDK_ARRAYS_OFFSET + static_cast<ptrdiff_t>(nArray * MAX_PLAYER_ARRAY_SDK * SV_PR_ELEMENT_SIZE);
}

constexpr size_t SV_PR_SDK_OBJECT_SIZE = SvMaxPlayers_AlignUp(static_cast<size_t>(SvPR_SdkArrayOffset(SV_PR_ARRAY_COUNT)), SV_PR_OBJECT_ALIGNMENT);

// The stock formula reproduces the stock object.
static_assert(SvPR_StockArrayOffset(SV_PR_ARRAY_COUNT) == SV_PR_UPDATE_COUNTER_OFFSET);
static_assert(SvMaxPlayers_AlignUp(static_cast<size_t>(SV_PR_UPDATE_COUNTER_OFFSET) + sizeof(int32), SV_PR_OBJECT_ALIGNMENT) == SV_PR_STOCK_OBJECT_SIZE);

//-----------------------------------------------------------------------------
// Purpose: the layout for 64 players equals docs/re/limits.md 1.5.1
//-----------------------------------------------------------------------------
constexpr bool SvPR_LayoutMatchesPlan64()
{
	constexpr ptrdiff_t planOffsets[SV_PR_ARRAY_COUNT] =
		{ 0x9B0, 0xAB4, 0xBB8, 0xCBC, 0xDC0, 0xEC4, 0xFC8, 0x10CC, 0x11D0, 0x12D4, 0x13D8, 0x14DC, 0x15E0 };

	for (int i = 0; i < SV_PR_ARRAY_COUNT; i++)
	{
		if (SvPR_SdkArrayOffset(i) != planOffsets[i])
			return false;
	}

	return SvPR_SdkArrayOffset(SV_PR_ARRAY_COUNT) == 0x16E4 && SV_PR_SDK_OBJECT_SIZE == 0x16F0;
}
static_assert(MAX_PLAYERS_SDK != 64 || SvPR_LayoutMatchesPlan64());

//-----------------------------------------------------------------------------
// Sites (Appendix C)
//-----------------------------------------------------------------------------
enum ESvPlayerResourceSite : uint8
{
	SV_PR_SITE_FIELD,         // disp32 of an array access (Spawn 0x51D030, UpdatePlayerData 0x51D490).
	SV_PR_SITE_PROP_OFFSET,   // SendTable builder 0x51C8E0: offset of an array prop or of its element template.
	SV_PR_SITE_ELEMENT_COUNT, // SendTable builder: element count of the SendPropArray3-style helper 0xF3E80.
	SV_PR_SITE_OBJECT_SIZE,   // GetEntitySize, the factory's calloc and the destructor's sized delete.
	SV_PR_SITE_RESET_COUNT,   // Spawn: 'lea r14d,[r15+11h]' (r15d = 0) loads the reset loop count.

	SV_PR_SITE_KIND_COUNT
};

static constexpr const char* s_pszPlayerResourceSiteKinds[SV_PR_SITE_KIND_COUNT] =
{
	"CPlayerResource field", "DT_PlayerResource offset", "DT_PlayerResource count", "CPlayerResource size", "CPlayerResource::Spawn count"
};

struct SvPlayerResourceSite_t
{
	SvMaxPlayersSite_t site;
	ESvPlayerResourceSite eKind;
	ESvPlayerResourceArray eArray;
};

static constexpr SvPlayerResourceSite_t s_PlayerResourceSites[] =
{
	// C.1 Field references (operand displacement).
	{ { 0x51D060, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D090, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D098, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_SCORE },
	{ { 0x51D0C5, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_SCORE },
	{ { 0x51D0CD, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_KILLS },
	{ { 0x51D0FA, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_KILLS },
	{ { 0x51D102, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEATHS },
	{ { 0x51D12F, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEATHS },
	{ { 0x51D137, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },
	{ { 0x51D164, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },
	{ { 0x51D16C, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TEAM },
	{ { 0x51D199, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TEAM },
	{ { 0x51D1A1, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ALIVE },
	{ { 0x51D1CE, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ALIVE },
	{ { 0x51D1D6, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TITANKILLS },
	{ { 0x51D203, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TITANKILLS },
	{ { 0x51D20B, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_NPCKILLS },
	{ { 0x51D238, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_NPCKILLS },
	{ { 0x51D240, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSISTS },
	{ { 0x51D26D, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSISTS },
	{ { 0x51D275, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSAULTSCORE },
	{ { 0x51D2A2, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSAULTSCORE },
	{ { 0x51D2AA, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xBC, 0x2B, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEFENSESCORE },
	{ { 0x51D2D7, 8, 4, SV_OPERAND_S32, { 0x44, 0x89, 0xBC, 0x1E, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEFENSESCORE },
	{ { 0x51D569, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_SCORE },
	{ { 0x51D596, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_SCORE },
	{ { 0x51D5A4, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_KILLS },
	{ { 0x51D5D1, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_KILLS },
	{ { 0x51D5DF, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEATHS },
	{ { 0x51D60C, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEATHS },
	{ { 0x51D614, 9, 4, SV_OPERAND_S32, { 0x42, 0x83, 0xBC, 0xBB, 0x48, 0x07, 0x00, 0x00, 0x01 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },
	{ { 0x51D642, 12, 4, SV_OPERAND_S32, { 0x42, 0xC7, 0x84, 0xB3, 0x48, 0x07, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },
	{ { 0x51D654, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TEAM },
	{ { 0x51D681, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TEAM },
	{ { 0x51D6B6, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ALIVE },
	{ { 0x51D6E3, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ALIVE },
	{ { 0x51D6F7, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x14, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_HEALTH },
	{ { 0x51D724, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x14, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_HEALTH },
	{ { 0x51D732, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TITANKILLS },
	{ { 0x51D75F, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_TITANKILLS },
	{ { 0x51D76D, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_NPCKILLS },
	{ { 0x51D79A, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_NPCKILLS },
	{ { 0x51D7A8, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSISTS },
	{ { 0x51D7D5, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSISTS },
	{ { 0x51D7E3, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xAC, 0xBB, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSAULTSCORE },
	{ { 0x51D810, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xAC, 0xB3, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_ASSAULTSCORE },
	{ { 0x51D81E, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xB4, 0xBB, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEFENSESCORE },
	{ { 0x51D84B, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xB4, 0xB3, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_DEFENSESCORE },
	{ { 0x51D899, 10, 6, SV_OPERAND_S32, { 0x66, 0x42, 0x0F, 0x6E, 0x8C, 0xB3, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D8C0, 8, 4, SV_OPERAND_S32, { 0x42, 0x39, 0xB4, 0xBB, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D8D4, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xB4, 0xB3, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D8F8, 8, 4, SV_OPERAND_S32, { 0x42, 0x89, 0xB4, 0xB3, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_PING },
	{ { 0x51D905, 8, 4, SV_OPERAND_S32, { 0x44, 0x39, 0xAC, 0x83, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },
	{ { 0x51D932, 8, 4, SV_OPERAND_S32, { 0x46, 0x89, 0xAC, 0xB3, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_FIELD, SV_PR_CONNECTED },

	// C.2 SendTable construction (0x51C8E0). The element template offset is
	// cosmetic: the helper recomputes the child offsets as i * 4.
	{ { 0x51C996, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_PING },
	{ { 0x51C9B7, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_PING },
	{ { 0x51C9BF, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x38, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_PING },
	{ { 0x51C9F3, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_SCORE },
	{ { 0x51CA13, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_SCORE },
	{ { 0x51CA1B, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x7C, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_SCORE },
	{ { 0x51CA4F, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_KILLS },
	{ { 0x51CA70, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_KILLS },
	{ { 0x51CA78, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xC0, 0x06, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_KILLS },
	{ { 0x51CAAC, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_DEATHS },
	{ { 0x51CACC, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_DEATHS },
	{ { 0x51CAD4, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x04, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_DEATHS },
	{ { 0x51CB0C, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_CONNECTED },
	{ { 0x51CB2D, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_CONNECTED },
	{ { 0x51CB35, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x48, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_CONNECTED },
	{ { 0x51CB69, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_TEAM },
	{ { 0x51CB89, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_TEAM },
	{ { 0x51CB91, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x8C, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_TEAM },
	{ { 0x51CBC9, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ALIVE },
	{ { 0x51CBEA, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_ALIVE },
	{ { 0x51CBF2, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xD0, 0x07, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ALIVE },
	{ { 0x51CC26, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x14, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_HEALTH },
	{ { 0x51CC46, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_HEALTH },
	{ { 0x51CC4E, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x14, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_HEALTH },
	{ { 0x51CC82, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_TITANKILLS },
	{ { 0x51CCA3, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_TITANKILLS },
	{ { 0x51CCAB, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x58, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_TITANKILLS },
	{ { 0x51CCDF, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_NPCKILLS },
	{ { 0x51CCFF, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_NPCKILLS },
	{ { 0x51CD07, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x9C, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_NPCKILLS },
	{ { 0x51CD3B, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ASSISTS },
	{ { 0x51CD5C, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_ASSISTS },
	{ { 0x51CD64, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xE0, 0x08, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ASSISTS },
	{ { 0x51CD98, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ASSAULTSCORE },
	{ { 0x51CDB8, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_ASSAULTSCORE },
	{ { 0x51CDC0, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x24, 0x09, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_ASSAULTSCORE },
	{ { 0x51CDF4, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_DEFENSESCORE },
	{ { 0x51CE15, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_PR_SITE_ELEMENT_COUNT, SV_PR_DEFENSESCORE },
	{ { 0x51CE1D, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x68, 0x09, 0x00, 0x00 } }, SV_PR_SITE_PROP_OFFSET, SV_PR_DEFENSESCORE },

	// C.3 Object size and reset loop.
	{ { 0x51D9B0, 5, 1, SV_OPERAND_S32, { 0xB8, 0xB0, 0x09, 0x00, 0x00 } }, SV_PR_SITE_OBJECT_SIZE, SV_PR_ARRAY_NONE },
	{ { 0x51DADB, 5, 1, SV_OPERAND_S32, { 0xBA, 0xB0, 0x09, 0x00, 0x00 } }, SV_PR_SITE_OBJECT_SIZE, SV_PR_ARRAY_NONE },
	{ { 0x51DB86, 5, 1, SV_OPERAND_S32, { 0xBA, 0xB0, 0x09, 0x00, 0x00 } }, SV_PR_SITE_OBJECT_SIZE, SV_PR_ARRAY_NONE },
	{ { 0x51D054, 4, 3, SV_OPERAND_S8, { 0x45, 0x8D, 0x77, 0x11 } }, SV_PR_SITE_RESET_COUNT, SV_PR_ARRAY_NONE },
};

//-----------------------------------------------------------------------------
// Purpose: operand value of a site in the stock layout or in the SDK layout
//-----------------------------------------------------------------------------
constexpr int64 SvPR_SiteValue(const SvPlayerResourceSite_t& s, const bool bSdk)
{
	switch (s.eKind)
	{
	case SV_PR_SITE_FIELD:
	case SV_PR_SITE_PROP_OFFSET:
		return bSdk ? SvPR_SdkArrayOffset(s.eArray) : SvPR_StockArrayOffset(s.eArray);
	case SV_PR_SITE_ELEMENT_COUNT:
	case SV_PR_SITE_RESET_COUNT:
		return bSdk ? MAX_PLAYER_ARRAY_SDK : MAX_PLAYER_ARRAY_STOCK;
	case SV_PR_SITE_OBJECT_SIZE:
		return static_cast<int64>(bSdk ? SV_PR_SDK_OBJECT_SIZE : SV_PR_STOCK_OBJECT_SIZE);
	default:
		return INT64_MIN;
	}
}

//-----------------------------------------------------------------------------
// Purpose: every original operand is the stock layout value of its kind,
//          every new one fits its encoding, and the table has the rows of
//          Appendix C: 54 field references, 26 prop offsets (array and
//          element template per array), 13 element counts, 3 size immediates
//          and the reset count
//-----------------------------------------------------------------------------
constexpr bool SvPR_SitesAreConsistent()
{
	constexpr int expectedKinds[SV_PR_SITE_KIND_COUNT] = { 54, 26, 13, 3, 1 };
	int nKinds[SV_PR_SITE_KIND_COUNT] = {};
	int nPropOffsets[SV_PR_ARRAY_COUNT] = {};
	int nElementCounts[SV_PR_ARRAY_COUNT] = {};

	for (const SvPlayerResourceSite_t& s : s_PlayerResourceSites)
	{
		if (s.eKind >= SV_PR_SITE_KIND_COUNT || !SvMaxPlayers_SiteIsWellFormed(s.site) || s.site.eOperand == SV_OPERAND_NONE)
			return false;

		const bool bArraySite = s.eKind == SV_PR_SITE_FIELD || s.eKind == SV_PR_SITE_PROP_OFFSET || s.eKind == SV_PR_SITE_ELEMENT_COUNT;

		if (bArraySite != (s.eArray < SV_PR_ARRAY_COUNT))
			return false;

		if (SvMaxPlayers_ReadOperand(s.site) != SvPR_SiteValue(s, false) || !SvMaxPlayers_OperandFits(s.site.eOperand, SvPR_SiteValue(s, true)))
			return false;

		nKinds[s.eKind]++;

		if (s.eKind == SV_PR_SITE_PROP_OFFSET)
			nPropOffsets[s.eArray]++;
		else if (s.eKind == SV_PR_SITE_ELEMENT_COUNT)
			nElementCounts[s.eArray]++;
	}

	for (int i = 0; i < SV_PR_SITE_KIND_COUNT; i++)
	{
		if (nKinds[i] != expectedKinds[i])
			return false;
	}

	for (int i = 0; i < SV_PR_ARRAY_COUNT; i++)
	{
		if (nPropOffsets[i] != 2 || nElementCounts[i] != 1)
			return false;
	}

	return true;
}
static_assert(std::size(s_PlayerResourceSites) == 97);
static_assert(SvPR_SitesAreConsistent());

//-----------------------------------------------------------------------------
// DT_PlayerResource on the wire (game/shared/maxplayers_playerresource_net.h)
//-----------------------------------------------------------------------------
// The table ServerClassInit<DT_PlayerResource> (0x51C8E0) builds.
constexpr QWORD SV_PR_SENDTABLE_RVA = 0xE04A90;

static_assert(PR_NET_ARRAY_COUNT_STOCK == SV_PR_ARRAY_COUNT);

// Body of the stock element proxies of the arrays (0xF32B0 signed, 0xF3300
// unsigned): mov eax, [r8]; mov [r9], eax; ret (pOut->m_Int = *(int32*)pData).
static constexpr uint8 s_SvPRIntProxyBody[] = { 0x41, 0x8B, 0x00, 0x41, 0x89, 0x01, 0xC3 };

// Storage offset of a DataTable SendProp; the bits above it are tags (the
// engine copies the offset masked, engine.dll 0x1DDDD0).
constexpr int SV_PR_SENDPROP_OFFSET_MASK = 0xFFFFF;

// Bytes from a carrier element to the same element of each field's array.
static ptrdiff_t s_SvPRFieldDisplacement[PR_NET_CARRIER_COUNT][PR_NET_FIELDS_MAX];

//-----------------------------------------------------------------------------
// Purpose: element proxy of a carrier array: packs the element's fields
// Input  : *pData - the carrier element (CPlayerResource array entry)
//-----------------------------------------------------------------------------
template <int nCarrier>
static void SvPR_SendProxyPacked(const SendProp*, const void*, const void* const pData, DVariant* const pOut, int, int)
{
	const PRNetCarrier_t& carrier = PR_NET_CARRIERS[nCarrier];
	const uint8* const pElement = static_cast<const uint8*>(pData);
	uint32 nPacked = 0;
	int nShift = 0;

	for (int i = 0; i < carrier.nFields; i++)
	{
		const int32 nValue = *reinterpret_cast<const int32*>(pElement + s_SvPRFieldDisplacement[nCarrier][i]);
		nPacked |= PR_NetPackField(carrier.fields[i], nShift, nValue);
		nShift += carrier.fields[i].nBits;
	}

	pOut->m_Int = static_cast<int>(nPacked);
}

static constexpr SendVarProxyFn s_SvPRPackedProxies[] = { &SvPR_SendProxyPacked<0>, &SvPR_SendProxyPacked<1> };
static_assert(std::size(s_SvPRPackedProxies) == PR_NET_CARRIER_COUNT);

//-----------------------------------------------------------------------------
// Purpose: member-order index of a DT_PlayerResource array
//-----------------------------------------------------------------------------
static int SvPR_FindArray(const char* const pszArray)
{
	for (int i = 0; i < SV_PR_ARRAY_COUNT; i++)
	{
		if (!strcmp(s_pszPlayerResourceArrays[i], pszArray))
			return i;
	}

	Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource has no array '%s'\n", pszArray);
	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: fatal unless every element of the array prop is the stock int
//          prop the wire layout expects for 'field'
//-----------------------------------------------------------------------------
static void SvPR_CheckFieldElements(const SendProp& arrayProp, const PRNetField_t& field)
{
	const SendTable* const pElements = arrayProp.m_pDataTable;

	for (int i = 0; i < pElements->m_nProps; i++)
	{
		const SendProp& element = pElements->m_pProps[i];
		const bool bSigned = !(element.m_Flags & SPROP_UNSIGNED);
		const bool bStockProxy = element.m_ProxyFn &&
			!memcmp(reinterpret_cast<const void*>(element.m_ProxyFn), s_SvPRIntProxyBody, sizeof(s_SvPRIntProxyBody));

		if (element.m_Type != DPT_Int || element.m_nBits != field.nBits || bSigned != field.bSigned || !bStockProxy ||
			element.m_Offset != i * static_cast<int>(SV_PR_ELEMENT_SIZE))
		{
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE,
				"MaxPlayers: DT_PlayerResource %s[%d] is type %d, %d bits, flags 0x%X, offset %d (the wire layout expects a %s %d-bit int)\n",
				field.pszArray, i, element.m_Type, element.m_nBits, element.m_Flags, element.m_Offset,
				field.bSigned ? "signed" : "unsigned", field.nBits);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: networks DT_PlayerResource with PR_NET_ARRAY_COUNT array props:
//          the carrier elements send the packed fields and the carried
//          arrays leave the table (the client's RecvTable matches)
//-----------------------------------------------------------------------------
static void SvPR_PackSendTable()
{
	static bool s_bPacked = false;
	SendTable* const pTable = g_ServerDll.Offset(SV_PR_SENDTABLE_RVA).RCast<SendTable*>();

	// The builder rewrites the prop count on every call.
	if (s_bPacked)
	{
		pTable->m_nProps = PR_NET_ARRAY_COUNT;
		return;
	}

	if (pTable->m_nProps != SV_PR_ARRAY_COUNT)
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource has %d props, expected %d\n",
			pTable->m_nProps, SV_PR_ARRAY_COUNT);
	}

	for (int i = 0; i < SV_PR_ARRAY_COUNT; i++)
	{
		const SendProp& prop = pTable->m_pProps[i];

		if (prop.m_Type != DPT_DataTable || !prop.m_pVarName || strcmp(prop.m_pVarName, s_pszPlayerResourceArrays[i]) ||
			!prop.m_pDataTable || prop.m_pDataTable->m_nProps != MAX_PLAYER_ARRAY_SDK)
		{
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource prop %d is not the %d-element array %s\n",
				i, MAX_PLAYER_ARRAY_SDK, s_pszPlayerResourceArrays[i]);
		}
	}

	bool bCarried[SV_PR_ARRAY_COUNT] = {}; // Travels inside a carrier's elements.
	bool bCarrier[SV_PR_ARRAY_COUNT] = {};

	for (int c = 0; c < PR_NET_CARRIER_COUNT; c++)
	{
		const PRNetCarrier_t& carrier = PR_NET_CARRIERS[c];
		const int nCarrierArray = SvPR_FindArray(carrier.fields[0].pszArray);
		SendProp& carrierProp = pTable->m_pProps[nCarrierArray];
		const int nCarrierOffset = carrierProp.m_Offset & SV_PR_SENDPROP_OFFSET_MASK;

		for (int f = 0; f < carrier.nFields; f++)
		{
			const int nArray = SvPR_FindArray(carrier.fields[f].pszArray);
			const SendProp& prop = pTable->m_pProps[nArray];
			const ptrdiff_t nDisplacement = (prop.m_Offset & SV_PR_SENDPROP_OFFSET_MASK) - nCarrierOffset;

			SvPR_CheckFieldElements(prop, carrier.fields[f]);

			// Each array travels once: in its own prop, as a carrier or inside one carrier.
			const bool bTaken = bCarried[nArray] || (f > 0 && bCarrier[nArray]);

			if (nDisplacement != SvPR_SdkArrayOffset(nArray) - SvPR_SdkArrayOffset(nCarrierArray) || bTaken)
			{
				Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource %s cannot travel in %s (offset %d)\n",
					carrier.fields[f].pszArray, carrier.fields[0].pszArray, prop.m_Offset);
			}

			s_SvPRFieldDisplacement[c][f] = nDisplacement;
			(f > 0 ? bCarried : bCarrier)[nArray] = true;
		}

		SendTable* const pElements = carrierProp.m_pDataTable;

		for (int i = 0; i < pElements->m_nProps; i++)
		{
			SendProp& element = pElements->m_pProps[i];
			element.m_nBits = PR_NetCarrierBits(carrier);
			element.m_Flags |= SPROP_UNSIGNED;
			element.m_ProxyFn = s_SvPRPackedProxies[c];
		}
	}

	// The carried arrays leave the table; the others keep their order.
	int nProps = 0;

	for (int i = 0; i < SV_PR_ARRAY_COUNT; i++)
	{
		if (bCarried[i])
			continue;

		if (nProps != i)
			pTable->m_pProps[nProps] = pTable->m_pProps[i];

		nProps++;
	}

	if (nProps != PR_NET_ARRAY_COUNT)
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource keeps %d arrays, the client expects %d\n",
			nProps, PR_NET_ARRAY_COUNT);
	}

	pTable->m_nProps = nProps;
	s_bPacked = true;
}

//-----------------------------------------------------------------------------
// Purpose: builds DT_PlayerResource (a CRT initializer of server_local.dll),
//          then shrinks it to the props the engine networks
//-----------------------------------------------------------------------------
DECLARE_HOOK(ServerClassInit_DT_PlayerResource,
	"server_local.dll + 0x51C8E0 : 48 8B C4 55 48 8D 68 98 48 81 EC 60 01 00 00 48 C7 44 24 40 FE FF FF FF",
	[](auto& hook) -> int
{
	const int nResult = hook.Original();
	SvPR_PackSendTable();
	return nResult;
});

// Per-frame CPlayerResource::UpdatePlayerData runs on the server frame; log
// an outlier when profiling is on. No work is added while the convar is off.
constexpr double PLAYER_RESOURCE_HITCH_MS = 0.5;

DECLARE_HOOK(VPerf_CPlayerResource__UpdatePlayerData,
	"server_local.dll + 0x51D490 : 4C 8B DC 53 41 54 48 83 EC 68 48 8B 05 1F 3C 71 00 48 8B D9 41 BC 01 00 00 00 8B 48 20 41 3B CC",
	[](auto& hook, void* pPlayerResource) -> int64
{
	if (!HostTransition_ProfileEnabled())
		return hook.Original(pPlayerResource);

	const auto start = std::chrono::steady_clock::now();
	const int64 nResult = hook.Original(pPlayerResource);
	const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	if (flMs >= PLAYER_RESOURCE_HITCH_MS)
		HostTransition_ProfileMarkMs("player-resource-update", flMs, nullptr);

	return nResult;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersPlayerResource, [](CModule&)
{
	// Unconditional: DT_PlayerResource must have the same arrays in every
	// process, the client's C_PlayerResource receives 65-element arrays.
	for (const SvPlayerResourceSite_t& s : s_PlayerResourceSites)
	{
		char szSite[64];
		snprintf(szSite, sizeof(szSite), "%s %s", s_pszPlayerResourceSiteKinds[s.eKind],
			s.eArray < SV_PR_ARRAY_COUNT ? s_pszPlayerResourceArrays[s.eArray] : "");

		SvMaxPlayers_PatchSite(s.site, SvPR_SiteValue(s, true), szSite);
	}
});
