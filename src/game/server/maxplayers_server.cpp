//=============================================================================//
//
// Purpose: 64 players in server_local.dll: the player cap reported to the
//          engine, the networked team player list and the SendProps that
//          carry a player count or index (docs/re/limits.md 1.5.2, 1.5.6,
//          1.5.7; docs/re/limits_impl.md)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/maxplayers_server.h"

//-----------------------------------------------------------------------------
// IServerGameClients::GetPlayerLimits (0x81540, slot 0 of the vtable at
// 0x8070D8): 'mov dword ptr [r8],10h' stores the maximum player count the
// engine clamps 'maxplayers' to: MaxPlayers_GetGameMaxPlayers(), the players
// of the engine's enlarged slot array.
//-----------------------------------------------------------------------------
static constexpr SvMaxPlayersSite_t s_GetPlayerLimitsMax =
	{ 0x8154D, 7, 3, SV_OPERAND_S32, { 0x41, 0xC7, 0x00, 0x10, 0x00, 0x00, 0x00 } };

static_assert(SvMaxPlayers_SiteIsWellFormed(s_GetPlayerLimitsMax));
static_assert(SvMaxPlayers_ReadOperand(s_GetPlayerLimitsMax) == MAX_PLAYERS_STOCK);
static_assert(SvMaxPlayers_OperandFits(SV_OPERAND_S32, MAX_PLAYERS_SDK));

//-----------------------------------------------------------------------------
// DT_Team (0x21B8B0) "player_array": the SendPropArray2-style call 0xF46C0
// takes the maximum element count in edx, loaded by 'lea edx,[r8+10h]' after
// 'xor r8d,r8d'. The players themselves live in a CUtlVector, so only the
// networked maximum changes; the client's RecvPropArray2 changes with it.
//-----------------------------------------------------------------------------
static constexpr SvMaxPlayersSite_t s_TeamPlayerArrayZero =
	{ 0x21BC70, 3, 0, SV_OPERAND_NONE, { 0x45, 0x33, 0xC0 } };
static constexpr SvMaxPlayersSite_t s_TeamPlayerArrayCount =
	{ 0x21BC8D, 4, 3, SV_OPERAND_S8, { 0x41, 0x8D, 0x50, 0x10 } };

static_assert(SvMaxPlayers_SiteIsWellFormed(s_TeamPlayerArrayZero));
static_assert(SvMaxPlayers_SiteIsWellFormed(s_TeamPlayerArrayCount));
static_assert(SvMaxPlayers_ReadOperand(s_TeamPlayerArrayCount) == MAX_PLAYERS_STOCK);
static_assert(SvMaxPlayers_OperandFits(SV_OPERAND_S8, MAX_PLAYERS_SDK));

//-----------------------------------------------------------------------------
// SendPropInt (0xF3CA0) props that hold a player count or a player entity
// index: 'mov dword ptr [rsp+20h],nBits'. An unsigned prop (flags argument
// [rsp+28h] = SPROP_UNSIGNED) needs the bits of its largest value, a signed
// prop one bit more. The DT_HardPointEntity props (0x214E00) pass edi as the
// flags, zeroed once at 0x214E20.
//-----------------------------------------------------------------------------
constexpr uint8 SV_SPROP_UNSIGNED = 1 << 0;

//-----------------------------------------------------------------------------
// Purpose: bits an unsigned SendPropInt needs for the values 0..nMax
//-----------------------------------------------------------------------------
constexpr int SvMaxPlayers_UnsignedBits(const int nMax)
{
	int nBits = 0;

	while ((nMax >> nBits) != 0)
		nBits++;

	return nBits;
}

constexpr int SvMaxPlayers_PropBits(const int nMax, const bool bUnsigned)
{
	return SvMaxPlayers_UnsignedBits(nMax) + (bUnsigned ? 0 : 1);
}

// Plan cross-check (docs/re/limits.md 1.5.6 says 7 for every prop; a signed
// 7-bit prop holds -64..63, so 64 needs 8).
static_assert(MAX_PLAYERS_SDK != 64 || SvMaxPlayers_PropBits(MAX_PLAYERS_SDK, true) == 7);
static_assert(MAX_PLAYERS_SDK != 64 || SvMaxPlayers_PropBits(MAX_PLAYERS_SDK, false) == 8);

struct SvPlayerCountProp_t
{
	const char* pszName;
	SvMaxPlayersSite_t bitsSite;  // 'mov dword ptr [rsp+20h],nBits'
	SvMaxPlayersSite_t flagsSite; // The instruction that stores the flags argument (checked only).
	bool bUnsigned;               // What the flags argument holds.
	int nMaxValue;                // Largest value the prop carries.
};

#define SV_NBITS_SITE(rva, bits) { rva, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, bits, 0x00, 0x00, 0x00 } }
#define SV_FLAGS_EDI_SITE(rva)   { rva, 4, 0, SV_OPERAND_NONE, { 0x89, 0x7C, 0x24, 0x28 } }
#define SV_FLAGS_UNSIGNED_SITE(rva) { rva, 8, 0, SV_OPERAND_NONE, { 0xC7, 0x44, 0x24, 0x28, SV_SPROP_UNSIGNED, 0x00, 0x00, 0x00 } }

static constexpr SvPlayerCountProp_t s_PlayerCountProps[] =
{
	// DT_HardPointEntity: the AI counts sit in the same block; widened with
	// the player counts (plan: optional).
	{ "DT_HardPointEntity::m_teamMilitiaAICount",          SV_NBITS_SITE(0x21504E, 0x06), SV_FLAGS_EDI_SITE(0x21503E), false, MAX_PLAYERS_SDK },
	{ "DT_HardPointEntity::m_teamIMCAICount",              SV_NBITS_SITE(0x21507D, 0x06), SV_FLAGS_EDI_SITE(0x215073), false, MAX_PLAYERS_SDK },
	{ "DT_HardPointEntity::m_teamMilitiaPlayerCount",      SV_NBITS_SITE(0x2150AC, 0x06), SV_FLAGS_EDI_SITE(0x21509B), false, MAX_PLAYERS_SDK },
	{ "DT_HardPointEntity::m_teamIMCPlayerCount",          SV_NBITS_SITE(0x2150DB, 0x06), SV_FLAGS_EDI_SITE(0x2150D1), false, MAX_PLAYERS_SDK },
	{ "DT_HardPointEntity::m_teamMilitiaPlayerTitanCount", SV_NBITS_SITE(0x21510A, 0x06), SV_FLAGS_EDI_SITE(0x215100), false, MAX_PLAYERS_SDK },
	{ "DT_HardPointEntity::m_teamIMCPlayerTitanCount",     SV_NBITS_SITE(0x215139, 0x06), SV_FLAGS_EDI_SITE(0x21512F), false, MAX_PLAYERS_SDK },
	// DT_Team (0x21B8B0).
	{ "DT_Team::m_reservedPlayerCount",                    SV_NBITS_SITE(0x21BB0A, 0x05), SV_FLAGS_UNSIGNED_SITE(0x21BAFC), true, MAX_PLAYERS_SDK },
	{ "DT_Team::m_connectingPlayerCount",                  SV_NBITS_SITE(0x21BB29, 0x05), SV_FLAGS_UNSIGNED_SITE(0x21BB21), true, MAX_PLAYERS_SDK },
	{ "DT_Team::m_loadingPlayerCount",                     SV_NBITS_SITE(0x21BB70, 0x05), SV_FLAGS_UNSIGNED_SITE(0x21BB62), true, MAX_PLAYERS_SDK },
	// DT_TEKillPlayerAttachments (0x625020): an entity index of any client slot.
	{ "DT_TEKillPlayerAttachments::m_nPlayer",             SV_NBITS_SITE(0x625153, 0x05), SV_FLAGS_UNSIGNED_SITE(0x625140), true, MAX_CLIENTS_SDK },
};

#undef SV_NBITS_SITE
#undef SV_FLAGS_EDI_SITE
#undef SV_FLAGS_UNSIGNED_SITE

// 'xor edi,edi' at the top of the DT_HardPointEntity builder: the flags of
// its props are 0 (signed).
static constexpr SvMaxPlayersSite_t s_HardPointFlagsZero =
	{ 0x214E20, 2, 0, SV_OPERAND_NONE, { 0x33, 0xFF } };

//-----------------------------------------------------------------------------
// Purpose: every width is computed, encodable and never below the stock one
//-----------------------------------------------------------------------------
constexpr bool SvMaxPlayers_PlayerCountPropsAreValid()
{
	for (const SvPlayerCountProp_t& prop : s_PlayerCountProps)
	{
		if (!SvMaxPlayers_SiteIsWellFormed(prop.bitsSite) || !SvMaxPlayers_SiteIsWellFormed(prop.flagsSite))
			return false;

		const int nBits = SvMaxPlayers_PropBits(prop.nMaxValue, prop.bUnsigned);

		if (!SvMaxPlayers_OperandFits(prop.bitsSite.eOperand, nBits) || nBits < SvMaxPlayers_ReadOperand(prop.bitsSite))
			return false;
	}

	return true;
}
static_assert(SvMaxPlayers_PlayerCountPropsAreValid());
static_assert(SvMaxPlayers_SiteIsWellFormed(s_HardPointFlagsZero));

//-----------------------------------------------------------------------------
// Purpose: fatal unless the site holds its original bytes
//-----------------------------------------------------------------------------
void SvMaxPlayers_CheckSite(const SvMaxPlayersSite_t& site, const char* const pszSite)
{
	if (!SvMaxPlayers_SiteIsWellFormed(site))
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: malformed site server_local.dll+0x%llX (%s)\n",
			static_cast<unsigned long long>(site.nRVA), pszSite);
	}

	MaxPlayers_CheckBytes(g_ServerDll, site.nRVA, site.original, site.nLength, pszSite);
}

//-----------------------------------------------------------------------------
// Purpose: checks the site, then writes 'nValue' (little endian) into its
//          operand
//-----------------------------------------------------------------------------
void SvMaxPlayers_PatchSite(const SvMaxPlayersSite_t& site, const int64 nValue, const char* const pszSite)
{
	if (site.eOperand == SV_OPERAND_NONE || !SvMaxPlayers_SiteIsWellFormed(site) || !SvMaxPlayers_OperandFits(site.eOperand, nValue))
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: %lld does not fit the operand of server_local.dll+0x%llX (%s)\n",
			static_cast<long long>(nValue), static_cast<unsigned long long>(site.nRVA), pszSite);
	}

	uint8 patched[SV_MAXPLAYERS_SITE_MAX_LENGTH];
	memcpy(patched, site.original, site.nLength);

	uint64 nBytes = static_cast<uint64>(nValue);

	for (int i = 0; i < static_cast<int>(site.eOperand); i++, nBytes >>= 8)
		patched[site.nOperand + i] = static_cast<uint8>(nBytes);

	MaxPlayers_Patch(g_ServerDll, site.nRVA, site.original, patched, site.nLength, pszSite);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayers, [](CModule&)
{
	g_ppServerGameGlobals = g_ServerDll.Offset(0xC310C0).RCast<CGlobalVars**>();
	LogVarAdr("gpGlobals", g_ppServerGameGlobals);
});

ON_DLL_LOAD("server_local.dll", VServerMaxPlayersPatches, [](CModule&)
{
	// The player cap: 64, the players of the engine's enlarged slot array.
	SvMaxPlayers_PatchSite(s_GetPlayerLimitsMax, MaxPlayers_GetGameMaxPlayers(), "IServerGameClients::GetPlayerLimits max");

	// Table layouts below are the same in every process, so a client and a
	// server always agree.
	SvMaxPlayers_CheckSite(s_TeamPlayerArrayZero, "DT_Team player_array r8d");
	SvMaxPlayers_PatchSite(s_TeamPlayerArrayCount, MAX_PLAYERS_SDK, "DT_Team player_array count");

	SvMaxPlayers_CheckSite(s_HardPointFlagsZero, "DT_HardPointEntity flags");

	for (const SvPlayerCountProp_t& prop : s_PlayerCountProps)
	{
		SvMaxPlayers_CheckSite(prop.flagsSite, prop.pszName);
		SvMaxPlayers_PatchSite(prop.bitsSite, SvMaxPlayers_PropBits(prop.nMaxValue, prop.bUnsigned), prop.pszName);
	}
});
