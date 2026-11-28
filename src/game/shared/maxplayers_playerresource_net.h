//=============================================================================//
//
// Purpose: DT_PlayerResource wire layout of the 64-player patches, shared by
//          server_local.dll (SendTable) and client.dll (RecvTable)
//          (docs/re/limits_impl.md 1.8).
//
// The TFO 2017 engine networks at most ENGINE_SENDTABLE_FLAT_PROPS_MAX
// flattened props per class: SV_PackEntity, SV_WriteEnterPVS and the client
// delta writer stop comparing at flat prop 600 (SendTable_CalcDelta's last
// argument) and every changed-prop list, the per-prop bit sizes of a packed
// entity and the prop cull output hold 600 entries. With 13 int arrays of
// MAX_PLAYER_ARRAY_SDK elements DT_PlayerResource flattens to 845 props, so
// everything past flat prop 601 (m_npcKills from entindex 17 on, m_assists,
// m_assaultScore, m_defenseScore) never reached a client.
//
// The table is therefore networked with fewer arrays: the elements of a
// carrier array hold its own value and the values of other arrays, each in
// its stock width; the carried arrays leave the table on both sides. Every
// field keeps the width and signedness of its stock SendProp, and the server
// verifies them against the built table before packing.
//
//=============================================================================//
#ifndef GAME_SHARED_MAXPLAYERS_PLAYERRESOURCE_NET_H
#define GAME_SHARED_MAXPLAYERS_PLAYERRESOURCE_NET_H
#include "tier0/platform.h"
#include "public/engine/maxplayers.h"

// Flattened props of one send table the engine networks (engine.dll:
// SendTable_CalcDelta 'last prop' 600 at 0x154D30, 0x145C33, 0x1EC25A,
// 0x1EC2A7; CDeltaCalculator capacity 0x1EBDF0; PackedEntity prop sizes
// 0x4B0 bytes at +0x1A; CPropCullStack 0x1EBB58).
constexpr int ENGINE_SENDTABLE_FLAT_PROPS_MAX = 600;

// DT_PlayerResource int arrays of the stock table (m_iPing .. m_defenseScore).
constexpr int PR_NET_ARRAY_COUNT_STOCK = 13;

constexpr int PR_NET_FIELDS_MAX = 4;

//-----------------------------------------------------------------------------
// Purpose: one array value inside a packed element; bits are counted from
//          bit 0 of the element in field order
//-----------------------------------------------------------------------------
struct PRNetField_t
{
	const char* pszArray; // DT_PlayerResource array prop (the member name).
	int nBits;            // Width of the stock element SendProp.
	bool bSigned;         // The stock element SendProp has no SPROP_UNSIGNED.
};

//-----------------------------------------------------------------------------
// Purpose: an array whose elements carry the values of 'fields' (field 0 is
//          the carrier's own value)
//-----------------------------------------------------------------------------
struct PRNetCarrier_t
{
	int nFields;
	PRNetField_t fields[PR_NET_FIELDS_MAX];
};

constexpr PRNetCarrier_t PR_NET_CARRIERS[] =
{
	{ 4, { { "m_iPing", 10, false }, { "m_bConnected", 1, false }, { "m_bAlive", 1, false }, { "m_iTeam", 6, true } } },
	{ 2, { { "m_kills", 12, true }, { "m_deaths", 12, true } } },
};
constexpr int PR_NET_CARRIER_COUNT = static_cast<int>(sizeof(PR_NET_CARRIERS) / sizeof(PR_NET_CARRIERS[0]));

//-----------------------------------------------------------------------------
// Purpose: bits of a packed element
//-----------------------------------------------------------------------------
constexpr int PR_NetCarrierBits(const PRNetCarrier_t& carrier)
{
	int nBits = 0;

	for (int i = 0; i < carrier.nFields; i++)
		nBits += carrier.fields[i].nBits;

	return nBits;
}

//-----------------------------------------------------------------------------
// Purpose: arrays that travel inside a carrier instead of as table props
//-----------------------------------------------------------------------------
constexpr int PR_NetCarriedArrayCount()
{
	int nCarried = 0;

	for (const PRNetCarrier_t& carrier : PR_NET_CARRIERS)
		nCarried += carrier.nFields - 1;

	return nCarried;
}

// DT_PlayerResource array props on the wire.
constexpr int PR_NET_ARRAY_COUNT = PR_NET_ARRAY_COUNT_STOCK - PR_NetCarriedArrayCount();

constexpr bool PR_NetCarriersFit()
{
	for (const PRNetCarrier_t& carrier : PR_NET_CARRIERS)
	{
		if (carrier.nFields < 2 || carrier.nFields > PR_NET_FIELDS_MAX || PR_NetCarrierBits(carrier) > 32)
			return false;
	}

	return true;
}

static_assert(PR_NetCarriersFit(), "a packed DT_PlayerResource element must fit an int prop");
static_assert(PR_NET_ARRAY_COUNT * MAX_PLAYER_ARRAY_SDK <= ENGINE_SENDTABLE_FLAT_PROPS_MAX,
	"DT_PlayerResource flattens to more props than the engine networks");

//-----------------------------------------------------------------------------
// Purpose: the field's value in the element ('nShift' = bits of the fields
//          before it); a value outside the field's range keeps its low bits,
//          as the engine's int encoders do for in-range values
//-----------------------------------------------------------------------------
constexpr uint32 PR_NetPackField(const PRNetField_t& field, const int nShift, const int32 nValue)
{
	const uint32 nMask = (field.nBits >= 32) ? 0xFFFFFFFFu : ((1u << field.nBits) - 1);
	return (static_cast<uint32>(nValue) & nMask) << nShift;
}

//-----------------------------------------------------------------------------
// Purpose: the field's value out of the element, sign extended for a signed
//          field as the engine's int decoder does
//-----------------------------------------------------------------------------
constexpr int32 PR_NetUnpackField(const PRNetField_t& field, const int nShift, const uint32 nElement)
{
	const uint32 nMask = (field.nBits >= 32) ? 0xFFFFFFFFu : ((1u << field.nBits) - 1);
	const uint32 nValue = (nElement >> nShift) & nMask;

	if (!field.bSigned || field.nBits >= 32)
		return static_cast<int32>(nValue);

	const uint32 nSignBit = 1u << (field.nBits - 1);
	return static_cast<int32>(nValue ^ nSignBit) - static_cast<int32>(nSignBit);
}

static_assert(PR_NetUnpackField({ "", 6, true }, 12, PR_NetPackField({ "", 6, true }, 12, -1)) == -1);
static_assert(PR_NetUnpackField({ "", 6, true }, 12, PR_NetPackField({ "", 6, true }, 12, 31)) == 31);
static_assert(PR_NetUnpackField({ "", 12, true }, 0, PR_NetPackField({ "", 12, true }, 0, -2048)) == -2048);
static_assert(PR_NetUnpackField({ "", 10, false }, 0, PR_NetPackField({ "", 10, false }, 0, 999)) == 999);

#endif // GAME_SHARED_MAXPLAYERS_PLAYERRESOURCE_NET_H
