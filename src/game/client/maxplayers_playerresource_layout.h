//=============================================================================//
//
// Purpose: C_PlayerResource object layout of the TFO 2017 client.dll, stock
//          (17 elements per player array) and with MAX_PLAYER_ARRAY_SDK
//          elements (docs/re/limits.md 1.6.1.2 and 1.6.1.5).
//
// Every offset the 64-player patches write is computed here. m_szName is the
// first member of the networked tail block and grows in place, m_Colors (per
// team, not per player) stays where it is (maxteams_client.cpp grows it in
// place to TEAM_COUNT_SDK entries over the stock int arrays that follow it),
// and the 13 int arrays move behind the stock end of the object. The frozen
// snapshot (kill replay) is a byte copy of the tail block into an SDK buffer
// reached through a pointer table written over the old snapshot static.
//
//=============================================================================//
#ifndef MAXPLAYERS_PLAYERRESOURCE_LAYOUT_H
#define MAXPLAYERS_PLAYERRESOURCE_LAYOUT_H

#include "tier0/platform.h"
#include "public/engine/maxplayers.h"

// Members of C_PlayerResource. The int arrays are listed in object order
// (stock and SDK); m_Colors sits between m_iPRHealth and m_titanKills in the
// stock object.
enum class EPRField : uint8
{
	None,
	Name,         // m_szName: const char*[players]
	Ping,         // m_iPing
	Score,        // m_score
	Kills,        // m_kills
	Deaths,       // m_deaths
	Connected,    // m_bConnected (4-byte bool)
	Team,         // m_iTeam
	Alive,        // m_bAlive (4-byte bool)
	PRHealth,     // m_iPRHealth
	Colors,       // m_Colors: Color[teams]
	TitanKills,   // m_titanKills
	NpcKills,     // m_npcKills
	Assists,      // m_assists
	AssaultScore, // m_assaultScore
	DefenseScore, // m_defenseScore
};

// IGameResources sub-object (vptr) of C_PlayerResource; every accessor gets
// 'this' = object + this offset.
constexpr ptrdiff_t PR_GAMERESOURCES_OFFSET = 6944;

// m_szName, the first member of the tail block the snapshot copies.
constexpr ptrdiff_t PR_NAME_OFFSET = 6952;
constexpr ptrdiff_t PR_SNAPSHOT_SOURCE_OFFSET = PR_NAME_OFFSET;

constexpr size_t PR_NAME_ELEMENT_SIZE = sizeof(uint64); // Pooled string pointer.
constexpr size_t PR_INT_ELEMENT_SIZE = sizeof(int32);
constexpr size_t PR_COLOR_ELEMENT_SIZE = sizeof(uint32);
constexpr int PR_TEAM_COLOR_COUNT = 16;                   // m_Colors is indexed by team.
constexpr int PR_INT_ARRAY_COUNT = 13;
constexpr int PR_INT_ARRAYS_BEFORE_COLORS_STOCK = 8;      // m_iPing .. m_iPRHealth.
constexpr size_t PR_OBJECT_ALIGNMENT = 8;

// Snapshot copy routine (+0x157530): 'blocks' 128-byte blocks, then a fixed
// 64-byte tail.
constexpr size_t PR_SNAPSHOT_BLOCK_SIZE = 128;
constexpr size_t PR_SNAPSHOT_TAIL_SIZE = 64;

// High word of the datamap 'fieldSize' dword of the array entries (flags).
constexpr uint32 PR_DATAMAP_ARRAY_FLAGS = 0x0200;
constexpr int PR_DATAMAP_FLAGS_SHIFT = 16;

constexpr size_t PR_AlignUp(const size_t nValue, const size_t nAlign)
{
	return (nValue + nAlign - 1) / nAlign * nAlign;
}

//-----------------------------------------------------------------------------
// Purpose: position of an int array in object order (m_iPing = 0)
//-----------------------------------------------------------------------------
constexpr int PR_IntArrayIndex(const EPRField field)
{
	switch (field)
	{
	case EPRField::Ping:         return 0;
	case EPRField::Score:        return 1;
	case EPRField::Kills:        return 2;
	case EPRField::Deaths:       return 3;
	case EPRField::Connected:    return 4;
	case EPRField::Team:         return 5;
	case EPRField::Alive:        return 6;
	case EPRField::PRHealth:     return 7;
	case EPRField::TitanKills:   return 8;
	case EPRField::NpcKills:     return 9;
	case EPRField::Assists:      return 10;
	case EPRField::AssaultScore: return 11;
	case EPRField::DefenseScore: return 12;
	default:                     return -1;
	}
}

constexpr size_t PR_ElementSize(const EPRField field)
{
	return field == EPRField::Name ? PR_NAME_ELEMENT_SIZE : field == EPRField::Colors ? PR_COLOR_ELEMENT_SIZE : PR_INT_ELEMENT_SIZE;
}

// Elements per player array.
constexpr int PR_ArrayCount(const bool bSdk)
{
	return bSdk ? MAX_PLAYER_ARRAY_SDK : MAX_PLAYER_ARRAY_STOCK;
}

constexpr size_t PR_IntArrayBytes(const bool bSdk)
{
	return size_t(PR_ArrayCount(bSdk)) * PR_INT_ELEMENT_SIZE;
}

// m_Colors, behind the stock m_szName and the first 8 int arrays; it does not
// move.
constexpr ptrdiff_t PR_COLORS_OFFSET = PR_NAME_OFFSET + ptrdiff_t(MAX_PLAYER_ARRAY_STOCK * PR_NAME_ELEMENT_SIZE + PR_INT_ARRAYS_BEFORE_COLORS_STOCK * PR_IntArrayBytes(false));
constexpr size_t PR_COLORS_BYTES = PR_TEAM_COLOR_COUNT * PR_COLOR_ELEMENT_SIZE;

// Stock object: the last 5 int arrays follow m_Colors.
constexpr ptrdiff_t PR_STOCK_DATA_END = PR_COLORS_OFFSET + ptrdiff_t(PR_COLORS_BYTES + (PR_INT_ARRAY_COUNT - PR_INT_ARRAYS_BEFORE_COLORS_STOCK) * PR_IntArrayBytes(false));
constexpr size_t PR_STOCK_OBJECT_SIZE = PR_AlignUp(size_t(PR_STOCK_DATA_END), PR_OBJECT_ALIGNMENT);

// SDK object: the 13 int arrays are appended at the stock end.
constexpr ptrdiff_t PR_SDK_INT_ARRAYS_OFFSET = ptrdiff_t(PR_STOCK_OBJECT_SIZE);
constexpr ptrdiff_t PR_SDK_DATA_END = PR_SDK_INT_ARRAYS_OFFSET + ptrdiff_t(PR_INT_ARRAY_COUNT * PR_IntArrayBytes(true));

//-----------------------------------------------------------------------------
// Purpose: object offset of a member
//-----------------------------------------------------------------------------
constexpr ptrdiff_t PR_FieldOffset(const EPRField field, const bool bSdk)
{
	if (field == EPRField::Name)
		return PR_NAME_OFFSET;
	if (field == EPRField::Colors)
		return PR_COLORS_OFFSET;

	const int nIndex = PR_IntArrayIndex(field);

	if (bSdk)
		return PR_SDK_INT_ARRAYS_OFFSET + ptrdiff_t(nIndex * PR_IntArrayBytes(true));

	const ptrdiff_t nFirst = PR_NAME_OFFSET + ptrdiff_t(MAX_PLAYER_ARRAY_STOCK * PR_NAME_ELEMENT_SIZE);

	if (nIndex < PR_INT_ARRAYS_BEFORE_COLORS_STOCK)
		return nFirst + ptrdiff_t(nIndex * PR_IntArrayBytes(false));

	return PR_COLORS_OFFSET + ptrdiff_t(PR_COLORS_BYTES + (nIndex - PR_INT_ARRAYS_BEFORE_COLORS_STOCK) * PR_IntArrayBytes(false));
}

//-----------------------------------------------------------------------------
// Purpose: snapshot copy: the fewest whole blocks that, with the fixed tail,
//          cover the data from the snapshot source to the data end; the
//          object is sized so that the copy reads exactly to its end
//-----------------------------------------------------------------------------
constexpr ptrdiff_t PR_DataEnd(const bool bSdk)
{
	return bSdk ? PR_SDK_DATA_END : PR_STOCK_DATA_END;
}

constexpr int PR_SnapshotBlocks(const bool bSdk)
{
	const size_t nData = size_t(PR_DataEnd(bSdk) - PR_SNAPSHOT_SOURCE_OFFSET);
	return int((nData - PR_SNAPSHOT_TAIL_SIZE + PR_SNAPSHOT_BLOCK_SIZE - 1) / PR_SNAPSHOT_BLOCK_SIZE);
}

constexpr size_t PR_SnapshotSize(const bool bSdk)
{
	return size_t(PR_SnapshotBlocks(bSdk)) * PR_SNAPSHOT_BLOCK_SIZE + PR_SNAPSHOT_TAIL_SIZE;
}

constexpr size_t PR_ObjectSize(const bool bSdk)
{
	return size_t(PR_SNAPSHOT_SOURCE_OFFSET) + PR_SnapshotSize(bSdk);
}

// Bytes the constructor clears from the first int array: the 8 contiguous
// stock arrays before m_Colors, all 13 in the SDK layout.
constexpr size_t PR_CtorIntBlockBytes(const bool bSdk)
{
	return size_t(bSdk ? PR_INT_ARRAY_COUNT : PR_INT_ARRAYS_BEFORE_COLORS_STOCK) * PR_IntArrayBytes(bSdk);
}

// Stock layout, as on disk (1.6.1.2).
static_assert(PR_FieldOffset(EPRField::Ping, false) == 0x1BB0 && PR_FieldOffset(EPRField::PRHealth, false) == 0x1D8C);
static_assert(PR_COLORS_OFFSET == 0x1DD0 && PR_FieldOffset(EPRField::TitanKills, false) == 0x1E10);
static_assert(PR_FieldOffset(EPRField::DefenseScore, false) == 0x1F20 && PR_STOCK_OBJECT_SIZE == 0x1F68);
static_assert(PR_SnapshotBlocks(false) == 8 && PR_ObjectSize(false) == PR_STOCK_OBJECT_SIZE);

// SDK layout.
static_assert(PR_NAME_OFFSET + ptrdiff_t(MAX_PLAYER_ARRAY_SDK * PR_NAME_ELEMENT_SIZE) <= PR_COLORS_OFFSET,
	"m_szName grows in place and must end before m_Colors");
static_assert(PR_ObjectSize(true) >= size_t(PR_SDK_DATA_END) && PR_ObjectSize(true) >= PR_STOCK_OBJECT_SIZE);
static_assert(PR_ObjectSize(true) - size_t(PR_SDK_DATA_END) < PR_SNAPSHOT_BLOCK_SIZE);

// 1.6.1.5, for 64 players: N = 35, object 0x2CE8, snapshot 0x11C0.
static_assert(MAX_PLAYERS_SDK != 64 || (PR_FieldOffset(EPRField::Ping, true) == 0x1F68 && PR_FieldOffset(EPRField::Connected, true) == 0x2378
	&& PR_FieldOffset(EPRField::DefenseScore, true) == 0x2B98 && PR_SDK_DATA_END == 11420));
static_assert(MAX_PLAYERS_SDK != 64 || (PR_SnapshotBlocks(true) == 35 && PR_ObjectSize(true) == 0x2CE8 && PR_SnapshotSize(true) == 0x11C0));

//-----------------------------------------------------------------------------
// Snapshot pointer table, written over the first bytes of the stock snapshot
// static (.bss, nothing but the patched readers references it): slot k holds
// the SDK snapshot buffer + the snapshot-relative offset of member k.
//-----------------------------------------------------------------------------
constexpr QWORD PR_SNAPSHOT_STATIC_RVA = 0xC8D3D0;
constexpr EPRField PR_SNAPSHOT_SLOTS[] = { EPRField::Name, EPRField::Connected, EPRField::Team, EPRField::Alive, EPRField::Colors };
constexpr size_t PR_SNAPSHOT_SLOT_COUNT = sizeof(PR_SNAPSHOT_SLOTS) / sizeof(PR_SNAPSHOT_SLOTS[0]);
constexpr size_t PR_SNAPSHOT_SLOT_SIZE = sizeof(uint64);
static_assert(PR_SNAPSHOT_SLOT_COUNT * PR_SNAPSHOT_SLOT_SIZE <= PR_SnapshotSize(false), "the pointer table must fit the stock static");

constexpr int PR_SnapshotSlot(const EPRField field)
{
	for (size_t i = 0; i < PR_SNAPSHOT_SLOT_COUNT; i++)
	{
		if (PR_SNAPSHOT_SLOTS[i] == field)
			return int(i);
	}
	return -1;
}

constexpr QWORD PR_SnapshotSlotRVA(const EPRField field)
{
	return PR_SNAPSHOT_STATIC_RVA + QWORD(PR_SnapshotSlot(field)) * PR_SNAPSHOT_SLOT_SIZE;
}

// Address the stock code loads for a frozen member: inside the static.
constexpr QWORD PR_StockSnapshotFieldRVA(const EPRField field)
{
	return PR_SNAPSHOT_STATIC_RVA + QWORD(PR_FieldOffset(field, false) - PR_SNAPSHOT_SOURCE_OFFSET);
}

#endif // MAXPLAYERS_PLAYERRESOURCE_LAYOUT_H
