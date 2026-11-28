//=============================================================================//
//
// Purpose: CTriggerCatapult refire delays for MAX_PLAYER_ARRAY_SDK entity
//          indices (docs/re/limits.md 1.5.5)
//
// The launch path (0x57CFD0) stores 'curtime + 0.1' at m_flRefireDelay[entity
// index] without a bound, StartTouch (0x57D0F0) maps indices >= 17 to 0 and
// compares against the element. All array uses move to the old object end;
// the networked prop keeps 17 elements, now read from the moved array.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/maxplayers_server.h"
#include "game/server/maxplayers_catapult.h"

//-----------------------------------------------------------------------------
// Layout
//-----------------------------------------------------------------------------
// Stock object (CEntityFactory<CTriggerCatapult>::GetEntitySize, 0x57BF90).
constexpr size_t SV_CATAPULT_STOCK_OBJECT_SIZE = 0x880;
// m_flRefireDelay[MAX_PLAYER_ARRAY_STOCK], followed by the networked
// m_flPlayerVelocity.
constexpr ptrdiff_t SV_CATAPULT_STOCK_REFIRE_OFFSET = 0x7C0;
constexpr ptrdiff_t SV_CATAPULT_PLAYER_VELOCITY_OFFSET = 0x804;
// Object sizes are kept a multiple of 16, as the stock one is.
constexpr size_t SV_CATAPULT_OBJECT_ALIGNMENT = 16;

static_assert(SV_CATAPULT_STOCK_REFIRE_OFFSET + static_cast<ptrdiff_t>(MAX_PLAYER_ARRAY_STOCK * sizeof(float)) == SV_CATAPULT_PLAYER_VELOCITY_OFFSET);

// The SDK array at the old object end; the factory allocates with calloc,
// so it starts zeroed.
constexpr ptrdiff_t SV_CATAPULT_SDK_REFIRE_OFFSET = static_cast<ptrdiff_t>(SV_CATAPULT_STOCK_OBJECT_SIZE);
constexpr size_t SV_CATAPULT_SDK_OBJECT_SIZE = SvMaxPlayers_AlignUp(
	static_cast<size_t>(SV_CATAPULT_SDK_REFIRE_OFFSET) + MAX_PLAYER_ARRAY_SDK * sizeof(float), SV_CATAPULT_OBJECT_ALIGNMENT);

static_assert(SV_CATAPULT_SDK_REFIRE_OFFSET % static_cast<ptrdiff_t>(alignof(float)) == 0);

// Elements on the wire (SendPropArray 0xF3E80 in the DT_TriggerCatapult
// builder 0x579F50) and zeroed by Spawn (0x57B6B0): the stock 17, so the
// client's RecvTable is unchanged.
constexpr int SV_CATAPULT_NETWORKED_REFIRE_COUNT = MAX_PLAYER_ARRAY_STOCK;

// typedescription fieldType of m_flRefireDelay (0x11, FIELD_TIME in this
// build [INFERENCE]); not a count.
constexpr int SV_CATAPULT_REFIRE_FIELD_TYPE = 0x11;

// CBaseEntity members that the CNetworkArray element setter (0x579260;
// callers 0x57D087, 0x57D6E3) addresses relative to the array base, besides
// the edict (SV_ENTITY_EDICT_OFFSET).
constexpr ptrdiff_t SV_ENTITY_NETWORK_DEFER_OFFSET = 0x70;         // bool: state changes are deferred [INFERENCE]
constexpr ptrdiff_t SV_ENTITY_NETWORK_DEFERRED_OFFSET = 0x78;      // byte, bit 0: a change was deferred [INFERENCE]

//-----------------------------------------------------------------------------
// Purpose: the layout for 64 players equals docs/re/limits.md 1.5.5
//-----------------------------------------------------------------------------
static_assert(MAX_PLAYERS_SDK != 64 || SV_CATAPULT_SDK_OBJECT_SIZE == 0x990);
static_assert(MAX_PLAYERS_SDK != 64 || SV_ENTITY_NETWORK_DEFER_OFFSET - SV_CATAPULT_SDK_REFIRE_OFFSET == -0x810);
static_assert(MAX_PLAYERS_SDK != 64 || SV_ENTITY_NETWORK_DEFERRED_OFFSET - SV_CATAPULT_SDK_REFIRE_OFFSET == -0x808);
static_assert(MAX_PLAYERS_SDK != 64 || SV_ENTITY_EDICT_OFFSET - SV_CATAPULT_SDK_REFIRE_OFFSET == -0x840);
static_assert(MAX_PLAYERS_SDK != 64 || MAX_PLAYER_ARRAY_SDK * sizeof(float) == size_t(0x104));

//-----------------------------------------------------------------------------
// Sites
//-----------------------------------------------------------------------------
enum ESvCatapultSite : uint8
{
	SV_CATAPULT_SITE_SIZE,            // Object size immediate.
	SV_CATAPULT_SITE_ARRAY,           // Offset of the array.
	SV_CATAPULT_SITE_MEMBER,          // Entity member addressed from the array base (member - array).
	SV_CATAPULT_SITE_INDEX_LIMIT,     // StartTouch: 'cmp edx,11h; cmovl r14d,edx' (r14d = 0).
	SV_CATAPULT_SITE_FIELD_COUNT,     // typedescription fieldSize (low word; the high word holds the flags).
	SV_CATAPULT_SITE_FIELD_BYTES,     // typedescription fieldSizeInBytes.
	// Checked, not patched.
	SV_CATAPULT_SITE_NETWORKED_COUNT, // SendPropArray element count.
	SV_CATAPULT_SITE_NETWORKED_BYTES, // Spawn: 'cmp rdi,44h' ends the loop that zeroes the networked elements.
	SV_CATAPULT_SITE_FIELD_TYPE,      // typedescription fieldType.
};

struct SvCatapultSite_t
{
	const char* pszName;
	SvMaxPlayersSite_t site;
	ESvCatapultSite eKind;
	ptrdiff_t nMember; // SV_CATAPULT_SITE_MEMBER only.
};

static constexpr SvCatapultSite_t s_CatapultSites[] =
{
	{ "CTriggerCatapult factory calloc",       { 0x57C1CB, 5, 1, SV_OPERAND_S32, { 0xBA, 0x80, 0x08, 0x00, 0x00 } }, SV_CATAPULT_SITE_SIZE, 0 },
	{ "CTriggerCatapult GetEntitySize",        { 0x57BF90, 5, 1, SV_OPERAND_S32, { 0xB8, 0x80, 0x08, 0x00, 0x00 } }, SV_CATAPULT_SITE_SIZE, 0 },
	{ "CTriggerCatapult sized delete",         { 0x57A546, 5, 1, SV_OPERAND_S32, { 0xBA, 0x80, 0x08, 0x00, 0x00 } }, SV_CATAPULT_SITE_SIZE, 0 },
	{ "m_flRefireDelay setter defer flag",     { 0x57926A, 7, 2, SV_OPERAND_S32, { 0x80, 0xB9, 0xB0, 0xF8, 0xFF, 0xFF, 0x00 } }, SV_CATAPULT_SITE_MEMBER, SV_ENTITY_NETWORK_DEFER_OFFSET },
	{ "m_flRefireDelay setter deferred bit",   { 0x579279, 7, 2, SV_OPERAND_S32, { 0x80, 0x89, 0xB8, 0xF8, 0xFF, 0xFF, 0x01 } }, SV_CATAPULT_SITE_MEMBER, SV_ENTITY_NETWORK_DEFERRED_OFFSET },
	{ "m_flRefireDelay setter edict",          { 0x579294, 7, 3, SV_OPERAND_S32, { 0x48, 0x8B, 0xB9, 0x80, 0xF8, 0xFF, 0xFF } }, SV_CATAPULT_SITE_MEMBER, SV_ENTITY_EDICT_OFFSET },
	{ "m_flRefireDelay launch (player)",       { 0x57D076, 7, 3, SV_OPERAND_S32, { 0x48, 0x8D, 0x8B, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay launch (element 0)",    { 0x57D0CE, 8, 4, SV_OPERAND_S32, { 0xF3, 0x0F, 0x11, 0x83, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay StartTouch limit",      { 0x57D174, 3, 2, SV_OPERAND_S8, { 0x83, 0xFA, 0x11 } }, SV_CATAPULT_SITE_INDEX_LIMIT, 0 },
	{ "m_flRefireDelay StartTouch test",       { 0x57D17E, 8, 4, SV_OPERAND_S32, { 0x0F, 0x2F, 0x84, 0x86, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay StartTouch store",      { 0x57D6CC, 7, 3, SV_OPERAND_S32, { 0x48, 0x8D, 0x8E, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay Spawn zero",            { 0x57B705, 7, 3, SV_OPERAND_S32, { 0x89, 0xAC, 0x1F, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay Spawn zero end",        { 0x57B710, 4, 3, SV_OPERAND_S8, { 0x48, 0x83, 0xFF, 0x44 } }, SV_CATAPULT_SITE_NETWORKED_BYTES, 0 },
	{ "DT_TriggerCatapult element offset",     { 0x57A04A, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "DT_TriggerCatapult element count",      { 0x57A06B, 8, 4, SV_OPERAND_S32, { 0xC7, 0x44, 0x24, 0x20, 0x11, 0x00, 0x00, 0x00 } }, SV_CATAPULT_SITE_NETWORKED_COUNT, 0 },
	{ "DT_TriggerCatapult array offset",       { 0x57A077, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay datamap fieldType",     { 0x579B71, 5, 1, SV_OPERAND_S32, { 0xB9, 0x11, 0x00, 0x00, 0x00 } }, SV_CATAPULT_SITE_FIELD_TYPE, 0 },
	{ "m_flRefireDelay datamap fieldOffset",   { 0x579B8A, 10, 6, SV_OPERAND_S32, { 0xC7, 0x05, 0x3C, 0x70, 0x8F, 0x00, 0xC0, 0x07, 0x00, 0x00 } }, SV_CATAPULT_SITE_ARRAY, 0 },
	{ "m_flRefireDelay datamap fieldSize",     { 0x579B94, 10, 6, SV_OPERAND_U16, { 0xC7, 0x05, 0x36, 0x70, 0x8F, 0x00, 0x11, 0x00, 0x02, 0x00 } }, SV_CATAPULT_SITE_FIELD_COUNT, 0 },
	{ "m_flRefireDelay datamap fieldSizeInBytes", { 0x579BBA, 10, 6, SV_OPERAND_S32, { 0xC7, 0x05, 0x34, 0x70, 0x8F, 0x00, 0x44, 0x00, 0x00, 0x00 } }, SV_CATAPULT_SITE_FIELD_BYTES, 0 },
};

//-----------------------------------------------------------------------------
// Purpose: operand value of a site in the stock layout or in the SDK layout
//-----------------------------------------------------------------------------
constexpr int64 SvCatapult_SiteValue(const SvCatapultSite_t& s, const bool bSdk)
{
	const ptrdiff_t nRefire = bSdk ? SV_CATAPULT_SDK_REFIRE_OFFSET : SV_CATAPULT_STOCK_REFIRE_OFFSET;
	const int nRefireCount = bSdk ? MAX_PLAYER_ARRAY_SDK : MAX_PLAYER_ARRAY_STOCK;

	switch (s.eKind)
	{
	case SV_CATAPULT_SITE_SIZE:
		return static_cast<int64>(bSdk ? SV_CATAPULT_SDK_OBJECT_SIZE : SV_CATAPULT_STOCK_OBJECT_SIZE);
	case SV_CATAPULT_SITE_ARRAY:
		return nRefire;
	case SV_CATAPULT_SITE_MEMBER:
		return s.nMember - nRefire;
	case SV_CATAPULT_SITE_INDEX_LIMIT:
	case SV_CATAPULT_SITE_FIELD_COUNT:
		return nRefireCount;
	case SV_CATAPULT_SITE_FIELD_BYTES:
		return static_cast<int64>(nRefireCount * sizeof(float));
	case SV_CATAPULT_SITE_NETWORKED_COUNT:
		return SV_CATAPULT_NETWORKED_REFIRE_COUNT;
	case SV_CATAPULT_SITE_NETWORKED_BYTES:
		return static_cast<int64>(SV_CATAPULT_NETWORKED_REFIRE_COUNT * sizeof(float));
	case SV_CATAPULT_SITE_FIELD_TYPE:
		return SV_CATAPULT_REFIRE_FIELD_TYPE;
	default:
		return INT64_MIN;
	}
}

constexpr bool SvCatapult_SiteIsPatched(const SvCatapultSite_t& s)
{
	return s.eKind < SV_CATAPULT_SITE_NETWORKED_COUNT;
}

//-----------------------------------------------------------------------------
// Purpose: every original operand is its stock layout value and every new one
//          fits its encoding
//-----------------------------------------------------------------------------
constexpr bool SvCatapult_SitesAreConsistent()
{
	for (const SvCatapultSite_t& s : s_CatapultSites)
	{
		if (!SvMaxPlayers_SiteIsWellFormed(s.site) || s.site.eOperand == SV_OPERAND_NONE)
			return false;

		if (SvMaxPlayers_ReadOperand(s.site) != SvCatapult_SiteValue(s, false))
			return false;

		if (SvCatapult_SiteIsPatched(s) && !SvMaxPlayers_OperandFits(s.site.eOperand, SvCatapult_SiteValue(s, true)))
			return false;
	}

	return true;
}
static_assert(SvCatapult_SitesAreConsistent());

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersCatapult, [](CModule&)
{
	// Unconditional: the object layout is the same in every process.
	for (const SvCatapultSite_t& s : s_CatapultSites)
	{
		if (SvCatapult_SiteIsPatched(s))
			SvMaxPlayers_PatchSite(s.site, SvCatapult_SiteValue(s, true), s.pszName);
		else
			SvMaxPlayers_CheckSite(s.site, s.pszName);
	}
});
