//=============================================================================//
//
// Purpose: The 194 client.dll C_PlayerResource patch sites of
//          docs/re/limits.md Appendix B, by meaning: each row names the
//          member and the base its operand is relative to, and the new
//          operand is computed from the layout in
//          maxplayers_playerresource_layout.h.
//
// The rows were generated from Appendix B (operand offsets from a
// disassembly of each original instruction) and are checked at compile time:
// the layout formulas must reproduce every original instruction from the
// stock layout, and for 64 players every computed replacement must equal the
// doc's new bytes (PR_DOC_NEW_BYTES, used for nothing else).
//
//=============================================================================//
#ifndef MAXPLAYERS_PLAYERRESOURCE_SITES_H
#define MAXPLAYERS_PLAYERRESOURCE_SITES_H

#include "tier0/platform.h"
#include "game/client/maxplayers_codegen.h"
#include "game/client/maxplayers_playerresource_layout.h"

// What the patched operand of a site holds.
enum class EPRSite : uint8
{
	ObjectOffset,          // Member offset from the C_PlayerResource object.
	GameResourcesOffset,   // Member offset from the IGameResources sub-object.
	SnapshotOffset,        // Member offset from the snapshot start (frozen copy).
	SnapshotSlotLoad,      // 'lea reg, [rip+static]' -> 'mov reg, [rip+slot]': pointer table slot of the member.
	ArrayCount,            // Elements per player array.
	DatamapFieldSize,      // Datamap 'fieldSize' dword: element count | flags.
	ArrayBytes,            // Datamap 'fieldSizeInBytes' of the member.
	ObjectSize,            // sizeof(C_PlayerResource).
	IntArrayBlockBytes,    // Constructor memset of the int arrays.
	SnapshotBlockCount,    // 128-byte blocks of the snapshot copy.
	UpdatePlayerNameBlock, // m_bConnected test in UpdatePlayerName, rewritten (1.6.1.5).
};

struct PRPatchSite_t
{
	QWORD nRVA;
	const char* pszOriginal; // Whole original instruction(s).
	uint8 nOperand;        // Offset of the patched operand in the instruction.
	uint8 nWidth;          // 1 (sign-extended imm8) or 4 (imm32/disp32).
	EPRSite kind;
	EPRField field;
	const char* pszWhat;
};

inline constexpr PRPatchSite_t PR_PATCH_SITES[] =
{
	{ 0x12134A, "4C 8D 0D 7F C0 B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetPing: frozen-snapshot base via pointer slot 0" },
	{ 0x12135C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetPing: frozen m_bConnected (snapshot-relative)" },
	{ 0x121367, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetPing: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12137F, "41 8B 84 81 88 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Ping, "Script_GetPing: frozen m_iPing (snapshot-relative)" },
	{ 0x121388, "8B 84 82 90 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Ping, "Script_GetPing: live m_iPing (IGameResources-relative, this+6944)" },
	{ 0x1213AA, "4C 8D 0D 1F C0 B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetKills: frozen-snapshot base via pointer slot 0" },
	{ 0x1213BC, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x1213C7, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1213DF, "41 8B 84 81 10 01 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Kills, "Script_GetKills: frozen m_kills (snapshot-relative)" },
	{ 0x1213E8, "8B 84 82 18 01 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Kills, "Script_GetKills: live m_kills (IGameResources-relative, this+6944)" },
	{ 0x12140A, "4C 8D 0D BF BF B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetDeaths: frozen-snapshot base via pointer slot 0" },
	{ 0x12141C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetDeaths: frozen m_bConnected (snapshot-relative)" },
	{ 0x121427, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetDeaths: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12143F, "41 8B 84 81 54 01 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Deaths, "Script_GetDeaths: frozen m_deaths (snapshot-relative)" },
	{ 0x121448, "8B 84 82 5C 01 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Deaths, "Script_GetDeaths: live m_deaths (IGameResources-relative, this+6944)" },
	{ 0x12146A, "4C 8D 0D 5F BF B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetScore: frozen-snapshot base via pointer slot 0" },
	{ 0x12147C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x121487, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12149F, "41 8B 84 81 CC 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Score, "Script_GetScore: frozen m_score (snapshot-relative)" },
	{ 0x1214A8, "8B 84 82 D4 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Score, "Script_GetScore: live m_score (IGameResources-relative, this+6944)" },
	{ 0x1214CA, "4C 8D 0D FF BE B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetTitanKills: frozen-snapshot base via pointer slot 0" },
	{ 0x1214DC, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetTitanKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x1214E7, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetTitanKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1214FF, "41 8B 84 81 E8 02 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::TitanKills, "Script_GetTitanKills: frozen m_titanKills (snapshot-relative)" },
	{ 0x121508, "8B 84 82 F0 02 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::TitanKills, "Script_GetTitanKills: live m_titanKills (IGameResources-relative, this+6944)" },
	{ 0x12152A, "4C 8D 0D 9F BE B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetNPCKills: frozen-snapshot base via pointer slot 0" },
	{ 0x12153C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetNPCKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x121547, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetNPCKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12155F, "41 8B 84 81 2C 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::NpcKills, "Script_GetNPCKills: frozen m_npcKills (snapshot-relative)" },
	{ 0x121568, "8B 84 82 34 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::NpcKills, "Script_GetNPCKills: live m_npcKills (IGameResources-relative, this+6944)" },
	{ 0x12158A, "4C 8D 0D 3F BE B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetAssists: frozen-snapshot base via pointer slot 0" },
	{ 0x12159C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetAssists: frozen m_bConnected (snapshot-relative)" },
	{ 0x1215A7, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetAssists: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1215BF, "41 8B 84 81 70 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Assists, "Script_GetAssists: frozen m_assists (snapshot-relative)" },
	{ 0x1215C8, "8B 84 82 78 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Assists, "Script_GetAssists: live m_assists (IGameResources-relative, this+6944)" },
	{ 0x1215EA, "4C 8D 0D DF BD B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetAssaultScore: frozen-snapshot base via pointer slot 0" },
	{ 0x1215FC, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetAssaultScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x121607, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetAssaultScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12161F, "41 8B 84 81 B4 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::AssaultScore, "Script_GetAssaultScore: frozen m_assaultScore (snapshot-relative)" },
	{ 0x121628, "8B 84 82 BC 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::AssaultScore, "Script_GetAssaultScore: live m_assaultScore (IGameResources-relative, this+6944)" },
	{ 0x12164A, "4C 8D 0D 7F BD B6 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "Script_GetDefenseScore: frozen-snapshot base via pointer slot 0" },
	{ 0x12165C, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "Script_GetDefenseScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x121667, "83 BC 82 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "Script_GetDefenseScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x12167F, "41 8B 84 81 F8 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::DefenseScore, "Script_GetDefenseScore: frozen m_defenseScore (snapshot-relative)" },
	{ 0x121688, "8B 84 82 00 04 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::DefenseScore, "Script_GetDefenseScore: live m_defenseScore (IGameResources-relative, this+6944)" },
	{ 0x157554, "48 8D 05 75 5E B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "snapshot copy: destination = SDK snapshot buffer (pointer slot 0)" },
	{ 0x15755B, "BA 08 00 00 00", 1, 4, EPRSite::SnapshotBlockCount, EPRField::None, "snapshot copy: 128-byte block count 8 -> 35 (35*128+64 = 4544 = 0x11C0 bytes = new object size - 6952)" },
	{ 0x15769D, "B9 68 1F 00 00", 1, 4, EPRSite::ObjectSize, EPRField::None, "factory: malloc size 0x1F68 -> 0x2CE8" },
	{ 0x1576AC, "41 B8 68 1F 00 00", 2, 4, EPRSite::ObjectSize, EPRField::None, "factory: memset size" },
	{ 0x157817, "C7 45 88 B0 1B 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Ping, "DT_PlayerResource: m_iPing[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x15786C, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157879, "41 B8 B0 1B 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Ping, "DT_PlayerResource: m_iPing array prop offset" },
	{ 0x1578C9, "C7 45 88 F4 1B 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Score, "DT_PlayerResource: m_score[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157917, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157924, "41 B8 F4 1B 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Score, "DT_PlayerResource: m_score array prop offset" },
	{ 0x157978, "C7 45 88 38 1C 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Kills, "DT_PlayerResource: m_kills[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x1579C6, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x1579D3, "41 B8 38 1C 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Kills, "DT_PlayerResource: m_kills array prop offset" },
	{ 0x157A27, "C7 45 88 7C 1C 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Deaths, "DT_PlayerResource: m_deaths[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157A75, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157A82, "41 B8 7C 1C 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Deaths, "DT_PlayerResource: m_deaths array prop offset" },
	{ 0x157AD6, "C7 45 88 C0 1C 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Connected, "DT_PlayerResource: m_bConnected[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157B24, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157B31, "41 B8 C0 1C 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Connected, "DT_PlayerResource: m_bConnected array prop offset" },
	{ 0x157B85, "C7 45 88 04 1D 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Team, "DT_PlayerResource: m_iTeam[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157BDA, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157BE7, "41 B8 04 1D 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Team, "DT_PlayerResource: m_iTeam array prop offset" },
	{ 0x157C3B, "C7 45 88 48 1D 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Alive, "DT_PlayerResource: m_bAlive[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157C89, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157C96, "41 B8 48 1D 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Alive, "DT_PlayerResource: m_bAlive array prop offset" },
	{ 0x157CEA, "C7 45 88 8C 1D 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::PRHealth, "DT_PlayerResource: m_iPRHealth[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157D38, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157D45, "41 B8 8C 1D 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::PRHealth, "DT_PlayerResource: m_iPRHealth array prop offset" },
	{ 0x157D99, "C7 45 88 10 1E 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::TitanKills, "DT_PlayerResource: m_titanKills[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157DE7, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157DF4, "41 B8 10 1E 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::TitanKills, "DT_PlayerResource: m_titanKills array prop offset" },
	{ 0x157E48, "C7 45 88 54 1E 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::NpcKills, "DT_PlayerResource: m_npcKills[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157E96, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157EA3, "41 B8 54 1E 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::NpcKills, "DT_PlayerResource: m_npcKills array prop offset" },
	{ 0x157EF7, "C7 45 88 98 1E 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Assists, "DT_PlayerResource: m_assists[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157F45, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x157F52, "41 B8 98 1E 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::Assists, "DT_PlayerResource: m_assists array prop offset" },
	{ 0x157FA6, "C7 45 88 DC 1E 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::AssaultScore, "DT_PlayerResource: m_assaultScore[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x157FF4, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x158001, "41 B8 DC 1E 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::AssaultScore, "DT_PlayerResource: m_assaultScore array prop offset" },
	{ 0x158055, "C7 45 88 20 1F 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::DefenseScore, "DT_PlayerResource: m_defenseScore[0] template prop offset (overwritten per element by the helper; consistency only)" },
	{ 0x1580A3, "48 C7 44 24 20 11 00 00 00", 5, 4, EPRSite::ArrayCount, EPRField::None, "DT_PlayerResource: RecvPropArray3 element count 17 -> 65" },
	{ 0x1580B0, "41 B8 20 1F 00 00", 2, 4, EPRSite::ObjectOffset, EPRField::DefenseScore, "DT_PlayerResource: m_defenseScore array prop offset" },
	{ 0x1581BF, "C7 05 8B 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Name, "pred datamap[0] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x158279, "C7 05 F5 9C A5 00 88 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Name, "pred datamap[0] m_szName fieldSizeInBytes 136 -> 520" },
	{ 0x15829B, "C7 05 0B 9D A5 00 B0 1B 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Ping, "pred datamap[1] m_iPing fieldOffset" },
	{ 0x1582A5, "C7 05 05 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Ping, "pred datamap[1] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x1582CB, "C7 05 03 9D A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Ping, "pred datamap[1] fieldSizeInBytes 68 -> 260" },
	{ 0x1582ED, "C7 05 19 9D A5 00 F4 1B 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Score, "pred datamap[2] m_score fieldOffset" },
	{ 0x1582F7, "C7 05 13 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Score, "pred datamap[2] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x15831D, "C7 05 11 9D A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Score, "pred datamap[2] fieldSizeInBytes 68 -> 260" },
	{ 0x15833F, "C7 05 27 9D A5 00 38 1C 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Kills, "pred datamap[3] m_kills fieldOffset" },
	{ 0x158349, "C7 05 21 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Kills, "pred datamap[3] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x15836F, "C7 05 1F 9D A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Kills, "pred datamap[3] fieldSizeInBytes 68 -> 260" },
	{ 0x158391, "C7 05 35 9D A5 00 7C 1C 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Deaths, "pred datamap[4] m_deaths fieldOffset" },
	{ 0x15839B, "C7 05 2F 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Deaths, "pred datamap[4] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x1583C1, "C7 05 2D 9D A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Deaths, "pred datamap[4] fieldSizeInBytes 68 -> 260" },
	{ 0x1583E3, "C7 05 43 9D A5 00 C0 1C 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Connected, "pred datamap[5] m_bConnected fieldOffset" },
	{ 0x1583ED, "C7 05 3D 9D A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Connected, "pred datamap[5] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x1584B2, "C7 05 9C 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Connected, "pred datamap[5] fieldSizeInBytes 68 -> 260" },
	{ 0x1584D4, "C7 05 B2 9C A5 00 04 1D 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Team, "pred datamap[6] m_iTeam fieldOffset" },
	{ 0x1584DE, "C7 05 AC 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Team, "pred datamap[6] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x158504, "C7 05 AA 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Team, "pred datamap[6] fieldSizeInBytes 68 -> 260" },
	{ 0x158526, "C7 05 C0 9C A5 00 48 1D 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Alive, "pred datamap[7] m_bAlive fieldOffset" },
	{ 0x158530, "C7 05 BA 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Alive, "pred datamap[7] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x158556, "C7 05 B8 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Alive, "pred datamap[7] fieldSizeInBytes 68 -> 260" },
	{ 0x1585CA, "C7 05 DC 9C A5 00 10 1E 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::TitanKills, "pred datamap[9] m_titanKills fieldOffset" },
	{ 0x1585D4, "C7 05 D6 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::TitanKills, "pred datamap[9] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x1585FA, "C7 05 D4 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::TitanKills, "pred datamap[9] fieldSizeInBytes 68 -> 260" },
	{ 0x15861C, "C7 05 EA 9C A5 00 54 1E 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::NpcKills, "pred datamap[10] m_npcKills fieldOffset" },
	{ 0x158626, "C7 05 E4 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::NpcKills, "pred datamap[10] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x15864C, "C7 05 E2 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::NpcKills, "pred datamap[10] fieldSizeInBytes 68 -> 260" },
	{ 0x1586D6, "C7 05 90 9C A5 00 98 1E 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::Assists, "pred datamap[11] m_assists fieldOffset" },
	{ 0x1586E0, "C7 05 8A 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::Assists, "pred datamap[11] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x158706, "C7 05 88 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::Assists, "pred datamap[11] fieldSizeInBytes 68 -> 260" },
	{ 0x158728, "C7 05 9E 9C A5 00 DC 1E 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::AssaultScore, "pred datamap[12] m_assaultScore fieldOffset" },
	{ 0x158732, "C7 05 98 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::AssaultScore, "pred datamap[12] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x158758, "C7 05 96 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::AssaultScore, "pred datamap[12] fieldSizeInBytes 68 -> 260" },
	{ 0x15877A, "C7 05 AC 9C A5 00 20 1F 00 00", 6, 4, EPRSite::ObjectOffset, EPRField::DefenseScore, "pred datamap[13] m_defenseScore fieldOffset" },
	{ 0x158784, "C7 05 A6 9C A5 00 11 00 00 02", 6, 4, EPRSite::DatamapFieldSize, EPRField::DefenseScore, "pred datamap[13] fieldSize 17 -> 65 (low word; high word = flags)" },
	{ 0x1587AA, "C7 05 A4 9C A5 00 44 00 00 00", 6, 4, EPRSite::ArrayBytes, EPRField::DefenseScore, "pred datamap[13] fieldSizeInBytes 68 -> 260" },
	{ 0x1588B4, "83 FF 11", 2, 1, EPRSite::ArrayCount, EPRField::None, "ctor: m_szName init loop bound 17 -> 65" },
	{ 0x1588B9, "48 8D 8E B0 1B 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Ping, "ctor: memset start, old m_iPing..m_iPRHealth block -> new int-array block" },
	{ 0x1588C2, "41 B8 20 02 00 00", 2, 4, EPRSite::IntArrayBlockBytes, EPRField::None, "ctor: memset length 0x220 (8*68) -> 0xD34 (13*260); must change, old range now holds m_szName[17..64]" },
	{ 0x1589E5, "BA 68 1F 00 00", 1, 4, EPRSite::ObjectSize, EPRField::None, "scalar deleting dtor: sized-delete size (callee is a nullsub; cosmetic)" },
	{ 0x158AA3, "74 0B 41 83 BC B4 68 D5 C8 00 00 EB 08 83 BC B5 C0 1C 00 00 00", 0, 0, EPRSite::UpdatePlayerNameBlock, EPRField::Connected, "UpdatePlayerName: m_bConnected test; stock uses image-base-relative [r12+rsi*4+RVA 0xC8D568] for the frozen copy, so the 21-byte block 0x158AA3..0x158AB7 is rewritten (rcx is dead here)" },
	{ 0x158C4C, "48 8D 0D 15 49 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Connected, "IGameResources::GetPlayerName: frozen m_bConnected via pointer slot (buf+0x850)" },
	{ 0x158C59, "83 BC B1 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetPlayerName: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x158CCC, "48 8D 0D 1D 49 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Alive, "IGameResources::IsAlive: frozen m_bAlive via pointer slot (buf+0xA58)" },
	{ 0x158CDB, "83 BC 81 28 02 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Alive, "IGameResources::IsAlive: live m_bAlive (IGameResources-relative, this+6944)" },
	{ 0x158CFC, "48 8D 0D A9 48 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Team, "IGameResources::GetTeam: frozen m_iTeam via pointer slot (buf+0x954)" },
	{ 0x158D07, "8B 84 81 E4 01 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Team, "IGameResources::GetTeam: live m_iTeam (IGameResources-relative, this+6944)" },
	{ 0x158E73, "48 8D 0D EE 46 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Connected, "C_PlayerResource vfunc 209 (IsFakePlayer-like, this-relative): frozen m_bConnected via pointer slot (buf+0x850)" },
	{ 0x158E80, "83 BC 81 C0 1C 00 00 00", 3, 4, EPRSite::ObjectOffset, EPRField::Connected, "C_PlayerResource vfunc 209 (IsFakePlayer-like, this-relative): live m_bConnected (object-relative)" },
	{ 0x158EE3, "48 8D 0D 7E 46 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Connected, "IGameResources vfunc 6 (IsFakePlayer-like): frozen m_bConnected via pointer slot (buf+0x850)" },
	{ 0x158EF0, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources vfunc 6 (IsFakePlayer-like): live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x158F48, "4C 8D 0D 81 44 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetPing: frozen-snapshot base via pointer slot 0" },
	{ 0x158F57, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetPing: frozen m_bConnected (snapshot-relative)" },
	{ 0x158F62, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetPing: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x158F79, "41 8B 84 81 88 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Ping, "IGameResources::GetPing: frozen m_iPing (snapshot-relative)" },
	{ 0x158F82, "8B 84 81 90 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Ping, "IGameResources::GetPing: live m_iPing (IGameResources-relative, this+6944)" },
	{ 0x158F98, "4C 8D 0D 31 44 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetPlayerScore: frozen-snapshot base via pointer slot 0" },
	{ 0x158FA7, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetPlayerScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x158FB2, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetPlayerScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x158FC9, "41 8B 84 81 CC 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Score, "IGameResources::GetPlayerScore: frozen m_score (snapshot-relative)" },
	{ 0x158FD2, "8B 84 81 D4 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Score, "IGameResources::GetPlayerScore: live m_score (IGameResources-relative, this+6944)" },
	{ 0x158FE8, "4C 8D 0D E1 43 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetKills: frozen-snapshot base via pointer slot 0" },
	{ 0x158FF7, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x159002, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x159019, "41 8B 84 81 10 01 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Kills, "IGameResources::GetKills: frozen m_kills (snapshot-relative)" },
	{ 0x159022, "8B 84 81 18 01 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Kills, "IGameResources::GetKills: live m_kills (IGameResources-relative, this+6944)" },
	{ 0x159038, "4C 8D 0D 91 43 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetDeaths: frozen-snapshot base via pointer slot 0" },
	{ 0x159047, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetDeaths: frozen m_bConnected (snapshot-relative)" },
	{ 0x159052, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetDeaths: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x159069, "41 8B 84 81 54 01 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Deaths, "IGameResources::GetDeaths: frozen m_deaths (snapshot-relative)" },
	{ 0x159072, "8B 84 81 5C 01 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Deaths, "IGameResources::GetDeaths: live m_deaths (IGameResources-relative, this+6944)" },
	{ 0x159088, "4C 8D 0D 41 43 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetHealth: frozen-snapshot base via pointer slot 0" },
	{ 0x159097, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetHealth: frozen m_bConnected (snapshot-relative)" },
	{ 0x1590A2, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetHealth: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1590B9, "41 8B 84 81 64 02 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::PRHealth, "IGameResources::GetHealth: frozen m_iPRHealth (snapshot-relative)" },
	{ 0x1590C2, "8B 84 81 6C 02 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::PRHealth, "IGameResources::GetHealth: live m_iPRHealth (IGameResources-relative, this+6944)" },
	{ 0x1590D8, "4C 8D 0D F1 42 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetTitanKills: frozen-snapshot base via pointer slot 0" },
	{ 0x1590E7, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetTitanKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x1590F2, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetTitanKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x159109, "41 8B 84 81 E8 02 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::TitanKills, "IGameResources::GetTitanKills: frozen m_titanKills (snapshot-relative)" },
	{ 0x159112, "8B 84 81 F0 02 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::TitanKills, "IGameResources::GetTitanKills: live m_titanKills (IGameResources-relative, this+6944)" },
	{ 0x159128, "4C 8D 0D A1 42 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetNPCKills: frozen-snapshot base via pointer slot 0" },
	{ 0x159137, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetNPCKills: frozen m_bConnected (snapshot-relative)" },
	{ 0x159142, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetNPCKills: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x159159, "41 8B 84 81 2C 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::NpcKills, "IGameResources::GetNPCKills: frozen m_npcKills (snapshot-relative)" },
	{ 0x159162, "8B 84 81 34 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::NpcKills, "IGameResources::GetNPCKills: live m_npcKills (IGameResources-relative, this+6944)" },
	{ 0x159178, "4C 8D 0D 51 42 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetAssists: frozen-snapshot base via pointer slot 0" },
	{ 0x159187, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetAssists: frozen m_bConnected (snapshot-relative)" },
	{ 0x159192, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetAssists: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1591A9, "41 8B 84 81 70 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Assists, "IGameResources::GetAssists: frozen m_assists (snapshot-relative)" },
	{ 0x1591B2, "8B 84 81 78 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Assists, "IGameResources::GetAssists: live m_assists (IGameResources-relative, this+6944)" },
	{ 0x1591C8, "4C 8D 0D 01 42 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetAssaultScore: frozen-snapshot base via pointer slot 0" },
	{ 0x1591D7, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetAssaultScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x1591E2, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetAssaultScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x1591F9, "41 8B 84 81 B4 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::AssaultScore, "IGameResources::GetAssaultScore: frozen m_assaultScore (snapshot-relative)" },
	{ 0x159202, "8B 84 81 BC 03 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::AssaultScore, "IGameResources::GetAssaultScore: live m_assaultScore (IGameResources-relative, this+6944)" },
	{ 0x159218, "4C 8D 0D B1 41 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Name, "IGameResources::GetDefenseScore: frozen-snapshot base via pointer slot 0" },
	{ 0x159227, "41 83 BC 81 98 01 00 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::Connected, "IGameResources::GetDefenseScore: frozen m_bConnected (snapshot-relative)" },
	{ 0x159232, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::GetDefenseScore: live m_bConnected (IGameResources-relative, this+6944)" },
	{ 0x159249, "41 8B 84 81 F8 03 00 00", 4, 4, EPRSite::SnapshotOffset, EPRField::DefenseScore, "IGameResources::GetDefenseScore: frozen m_defenseScore (snapshot-relative)" },
	{ 0x159252, "8B 84 81 00 04 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::DefenseScore, "IGameResources::GetDefenseScore: live m_defenseScore (IGameResources-relative, this+6944)" },
	{ 0x159271, "48 8D 0D 00 44 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Colors, "IGameResources::GetTeamColor: frozen m_Colors via pointer slot (buf+0x2A8)" },
	{ 0x15929C, "48 8D 0D C5 42 B3 00", 3, 4, EPRSite::SnapshotSlotLoad, EPRField::Connected, "IGameResources::IsConnected: frozen m_bConnected via pointer slot (buf+0x850)" },
	{ 0x1592AB, "83 BC 81 A0 01 00 00 00", 3, 4, EPRSite::GameResourcesOffset, EPRField::Connected, "IGameResources::IsConnected: live m_bConnected (IGameResources-relative, this+6944)" },
};
constexpr size_t PR_PATCH_SITE_COUNT = sizeof(PR_PATCH_SITES) / sizeof(PR_PATCH_SITES[0]);
static_assert(PR_PATCH_SITE_COUNT == 194, "docs/re/limits.md Appendix B has 194 rows");

// Instruction encoding of the rewritten forms.
constexpr size_t PR_LEA_OPCODE_OFFSET = 1;     // REX.W 8D /r: the opcode follows the REX prefix.
constexpr uint8 OPCODE_LEA = 0x8D;
constexpr uint8 OPCODE_MOV_R64_RM64 = 0x8B;
constexpr uint8 PREFIX_REX_W = 0x48;
constexpr uint8 MODRM_RCX_RBP_DISP32 = 0x8D;  // mod 10, reg rcx, rm rbp.
constexpr uint8 MODRM_RCX_RIP_DISP32 = 0x0D;  // mod 00, reg rcx, rm 101 (RIP).
constexpr uint8 OPCODE_JE_REL8 = 0x74;
constexpr uint8 OPCODE_GRP1_RM32_IMM8 = 0x83;
constexpr uint8 MODRM_CMP_SIB = 0x3C;         // mod 00, /7 (cmp), rm 100 (SIB).
constexpr uint8 SIB_RCX_RSI_SCALE4 = 0xB1;    // scale 4, index rsi, base rcx.
constexpr uint8 OPCODE_NOP = 0x90;
constexpr size_t REL8_SIZE = 1;
constexpr size_t DISP32_SIZE = 4;

//-----------------------------------------------------------------------------
// Purpose: UpdatePlayerName (+0x158A60) m_bConnected test, 21 bytes at
//          +0x158AA3. Stock:
//            je   live
//            cmp  dword [r12 + rsi*4 + 0xC8D568], 0   ; frozen, image base relative
//            jmp  done
//          live:
//            cmp  dword [rbp + rsi*4 + 0x1CC0], 0
//          done: (setne al)
//          The flags of 'je' come from 'cmp byte [snapshot flag], r15b' at
//          +0x158A8F; lea and mov leave them alone. rcx is dead here.
//          Replacement:
//            lea  rcx, [rbp + m_bConnected]
//            je   test
//            mov  rcx, [rip + slot(m_bConnected)]
//          test:
//            cmp  dword [rcx + rsi*4], 0
//            nop padding
//-----------------------------------------------------------------------------
constexpr MaxPlayersBytes_t PR_BuildUpdatePlayerNameBlock(const QWORD nRVA, const size_t nSize)
{
	MaxPlayersBytes_t code;

	code.Emit({ PREFIX_REX_W, OPCODE_LEA, MODRM_RCX_RBP_DISP32 });
	code.EmitValue(DISP32_SIZE, PR_FieldOffset(EPRField::Connected, true));

	code.Emit(OPCODE_JE_REL8);
	const size_t nJeOperand = code.size;
	code.EmitValue(REL8_SIZE, 0);

	code.Emit({ PREFIX_REX_W, OPCODE_MOV_R64_RM64, MODRM_RCX_RIP_DISP32 });
	code.EmitValue(DISP32_SIZE, 0);
	code.Store(code.size - DISP32_SIZE, DISP32_SIZE, MaxPlayers_RelativeTo(PR_SnapshotSlotRVA(EPRField::Connected), nRVA + code.size));

	code.Store(nJeOperand, REL8_SIZE, int64(code.size) - int64(nJeOperand + REL8_SIZE));

	code.Emit({ OPCODE_GRP1_RM32_IMM8, MODRM_CMP_SIB, SIB_RCX_RSI_SCALE4, 0 });

	if (code.size > nSize)
		code.bValid = false;

	while (code.size < nSize)
		code.Emit(OPCODE_NOP);

	return code;
}

//-----------------------------------------------------------------------------
// Purpose: operand value of a site in the stock or the SDK layout
//-----------------------------------------------------------------------------
constexpr int64 PR_SiteOperand(const PRPatchSite_t& site, const size_t nLength, const bool bSdk)
{
	const int64 nCount = PR_ArrayCount(bSdk);

	switch (site.kind)
	{
	case EPRSite::ObjectOffset:
		return PR_FieldOffset(site.field, bSdk);
	case EPRSite::GameResourcesOffset:
		return PR_FieldOffset(site.field, bSdk) - PR_GAMERESOURCES_OFFSET;
	case EPRSite::SnapshotOffset:
		return PR_FieldOffset(site.field, bSdk) - PR_SNAPSHOT_SOURCE_OFFSET;
	case EPRSite::SnapshotSlotLoad:
		return MaxPlayers_RelativeTo(bSdk ? PR_SnapshotSlotRVA(site.field) : PR_StockSnapshotFieldRVA(site.field), site.nRVA + nLength);
	case EPRSite::ArrayCount:
		return nCount;
	case EPRSite::DatamapFieldSize:
		return nCount | (int64(PR_DATAMAP_ARRAY_FLAGS) << PR_DATAMAP_FLAGS_SHIFT);
	case EPRSite::ArrayBytes:
		return nCount * int64(PR_ElementSize(site.field));
	case EPRSite::ObjectSize:
		return int64(PR_ObjectSize(bSdk));
	case EPRSite::IntArrayBlockBytes:
		return int64(PR_CtorIntBlockBytes(bSdk));
	case EPRSite::SnapshotBlockCount:
		return PR_SnapshotBlocks(bSdk);
	default:
		return INT64_MIN;
	}
}

//-----------------------------------------------------------------------------
// Purpose: bytes of a site in the stock or the SDK layout
//-----------------------------------------------------------------------------
constexpr MaxPlayersBytes_t PR_SiteBytes(const PRPatchSite_t& site, const bool bSdk)
{
	MaxPlayersBytes_t bytes = MaxPlayers_ParseHex(site.pszOriginal);

	if (site.kind == EPRSite::UpdatePlayerNameBlock)
		return bSdk ? PR_BuildUpdatePlayerNameBlock(site.nRVA, bytes.size) : bytes;

	if (site.kind == EPRSite::SnapshotSlotLoad && bSdk)
	{
		if (bytes.data[PR_LEA_OPCODE_OFFSET] != OPCODE_LEA)
			bytes.bValid = false;
		bytes.data[PR_LEA_OPCODE_OFFSET] = OPCODE_MOV_R64_RM64;
	}

	bytes.Store(site.nOperand, site.nWidth, PR_SiteOperand(site, bytes.size, bSdk));
	return bytes;
}

// docs/re/limits.md Appendix B "new bytes" column; verification only.
struct PRDocBytes_t
{
	QWORD nRVA;
	const char* pszNew;
};

inline constexpr PRDocBytes_t PR_DOC_NEW_BYTES[] =
{
	{ 0x12134A, "4C 8B 0D 7F C0 B6 00" },
	{ 0x12135C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121367, "83 BC 82 58 08 00 00 00" },
	{ 0x12137F, "41 8B 84 81 40 04 00 00" },
	{ 0x121388, "8B 84 82 48 04 00 00" },
	{ 0x1213AA, "4C 8B 0D 1F C0 B6 00" },
	{ 0x1213BC, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1213C7, "83 BC 82 58 08 00 00 00" },
	{ 0x1213DF, "41 8B 84 81 48 06 00 00" },
	{ 0x1213E8, "8B 84 82 50 06 00 00" },
	{ 0x12140A, "4C 8B 0D BF BF B6 00" },
	{ 0x12141C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121427, "83 BC 82 58 08 00 00 00" },
	{ 0x12143F, "41 8B 84 81 4C 07 00 00" },
	{ 0x121448, "8B 84 82 54 07 00 00" },
	{ 0x12146A, "4C 8B 0D 5F BF B6 00" },
	{ 0x12147C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121487, "83 BC 82 58 08 00 00 00" },
	{ 0x12149F, "41 8B 84 81 44 05 00 00" },
	{ 0x1214A8, "8B 84 82 4C 05 00 00" },
	{ 0x1214CA, "4C 8B 0D FF BE B6 00" },
	{ 0x1214DC, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1214E7, "83 BC 82 58 08 00 00 00" },
	{ 0x1214FF, "41 8B 84 81 60 0C 00 00" },
	{ 0x121508, "8B 84 82 68 0C 00 00" },
	{ 0x12152A, "4C 8B 0D 9F BE B6 00" },
	{ 0x12153C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121547, "83 BC 82 58 08 00 00 00" },
	{ 0x12155F, "41 8B 84 81 64 0D 00 00" },
	{ 0x121568, "8B 84 82 6C 0D 00 00" },
	{ 0x12158A, "4C 8B 0D 3F BE B6 00" },
	{ 0x12159C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1215A7, "83 BC 82 58 08 00 00 00" },
	{ 0x1215BF, "41 8B 84 81 68 0E 00 00" },
	{ 0x1215C8, "8B 84 82 70 0E 00 00" },
	{ 0x1215EA, "4C 8B 0D DF BD B6 00" },
	{ 0x1215FC, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121607, "83 BC 82 58 08 00 00 00" },
	{ 0x12161F, "41 8B 84 81 6C 0F 00 00" },
	{ 0x121628, "8B 84 82 74 0F 00 00" },
	{ 0x12164A, "4C 8B 0D 7F BD B6 00" },
	{ 0x12165C, "41 83 BC 81 50 08 00 00 00" },
	{ 0x121667, "83 BC 82 58 08 00 00 00" },
	{ 0x12167F, "41 8B 84 81 70 10 00 00" },
	{ 0x121688, "8B 84 82 78 10 00 00" },
	{ 0x157554, "48 8B 05 75 5E B3 00" },
	{ 0x15755B, "BA 23 00 00 00" },
	{ 0x15769D, "B9 E8 2C 00 00" },
	{ 0x1576AC, "41 B8 E8 2C 00 00" },
	{ 0x157817, "C7 45 88 68 1F 00 00" },
	{ 0x15786C, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157879, "41 B8 68 1F 00 00" },
	{ 0x1578C9, "C7 45 88 6C 20 00 00" },
	{ 0x157917, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157924, "41 B8 6C 20 00 00" },
	{ 0x157978, "C7 45 88 70 21 00 00" },
	{ 0x1579C6, "48 C7 44 24 20 41 00 00 00" },
	{ 0x1579D3, "41 B8 70 21 00 00" },
	{ 0x157A27, "C7 45 88 74 22 00 00" },
	{ 0x157A75, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157A82, "41 B8 74 22 00 00" },
	{ 0x157AD6, "C7 45 88 78 23 00 00" },
	{ 0x157B24, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157B31, "41 B8 78 23 00 00" },
	{ 0x157B85, "C7 45 88 7C 24 00 00" },
	{ 0x157BDA, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157BE7, "41 B8 7C 24 00 00" },
	{ 0x157C3B, "C7 45 88 80 25 00 00" },
	{ 0x157C89, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157C96, "41 B8 80 25 00 00" },
	{ 0x157CEA, "C7 45 88 84 26 00 00" },
	{ 0x157D38, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157D45, "41 B8 84 26 00 00" },
	{ 0x157D99, "C7 45 88 88 27 00 00" },
	{ 0x157DE7, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157DF4, "41 B8 88 27 00 00" },
	{ 0x157E48, "C7 45 88 8C 28 00 00" },
	{ 0x157E96, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157EA3, "41 B8 8C 28 00 00" },
	{ 0x157EF7, "C7 45 88 90 29 00 00" },
	{ 0x157F45, "48 C7 44 24 20 41 00 00 00" },
	{ 0x157F52, "41 B8 90 29 00 00" },
	{ 0x157FA6, "C7 45 88 94 2A 00 00" },
	{ 0x157FF4, "48 C7 44 24 20 41 00 00 00" },
	{ 0x158001, "41 B8 94 2A 00 00" },
	{ 0x158055, "C7 45 88 98 2B 00 00" },
	{ 0x1580A3, "48 C7 44 24 20 41 00 00 00" },
	{ 0x1580B0, "41 B8 98 2B 00 00" },
	{ 0x1581BF, "C7 05 8B 9D A5 00 41 00 00 02" },
	{ 0x158279, "C7 05 F5 9C A5 00 08 02 00 00" },
	{ 0x15829B, "C7 05 0B 9D A5 00 68 1F 00 00" },
	{ 0x1582A5, "C7 05 05 9D A5 00 41 00 00 02" },
	{ 0x1582CB, "C7 05 03 9D A5 00 04 01 00 00" },
	{ 0x1582ED, "C7 05 19 9D A5 00 6C 20 00 00" },
	{ 0x1582F7, "C7 05 13 9D A5 00 41 00 00 02" },
	{ 0x15831D, "C7 05 11 9D A5 00 04 01 00 00" },
	{ 0x15833F, "C7 05 27 9D A5 00 70 21 00 00" },
	{ 0x158349, "C7 05 21 9D A5 00 41 00 00 02" },
	{ 0x15836F, "C7 05 1F 9D A5 00 04 01 00 00" },
	{ 0x158391, "C7 05 35 9D A5 00 74 22 00 00" },
	{ 0x15839B, "C7 05 2F 9D A5 00 41 00 00 02" },
	{ 0x1583C1, "C7 05 2D 9D A5 00 04 01 00 00" },
	{ 0x1583E3, "C7 05 43 9D A5 00 78 23 00 00" },
	{ 0x1583ED, "C7 05 3D 9D A5 00 41 00 00 02" },
	{ 0x1584B2, "C7 05 9C 9C A5 00 04 01 00 00" },
	{ 0x1584D4, "C7 05 B2 9C A5 00 7C 24 00 00" },
	{ 0x1584DE, "C7 05 AC 9C A5 00 41 00 00 02" },
	{ 0x158504, "C7 05 AA 9C A5 00 04 01 00 00" },
	{ 0x158526, "C7 05 C0 9C A5 00 80 25 00 00" },
	{ 0x158530, "C7 05 BA 9C A5 00 41 00 00 02" },
	{ 0x158556, "C7 05 B8 9C A5 00 04 01 00 00" },
	{ 0x1585CA, "C7 05 DC 9C A5 00 88 27 00 00" },
	{ 0x1585D4, "C7 05 D6 9C A5 00 41 00 00 02" },
	{ 0x1585FA, "C7 05 D4 9C A5 00 04 01 00 00" },
	{ 0x15861C, "C7 05 EA 9C A5 00 8C 28 00 00" },
	{ 0x158626, "C7 05 E4 9C A5 00 41 00 00 02" },
	{ 0x15864C, "C7 05 E2 9C A5 00 04 01 00 00" },
	{ 0x1586D6, "C7 05 90 9C A5 00 90 29 00 00" },
	{ 0x1586E0, "C7 05 8A 9C A5 00 41 00 00 02" },
	{ 0x158706, "C7 05 88 9C A5 00 04 01 00 00" },
	{ 0x158728, "C7 05 9E 9C A5 00 94 2A 00 00" },
	{ 0x158732, "C7 05 98 9C A5 00 41 00 00 02" },
	{ 0x158758, "C7 05 96 9C A5 00 04 01 00 00" },
	{ 0x15877A, "C7 05 AC 9C A5 00 98 2B 00 00" },
	{ 0x158784, "C7 05 A6 9C A5 00 41 00 00 02" },
	{ 0x1587AA, "C7 05 A4 9C A5 00 04 01 00 00" },
	{ 0x1588B4, "83 FF 41" },
	{ 0x1588B9, "48 8D 8E 68 1F 00 00" },
	{ 0x1588C2, "41 B8 34 0D 00 00" },
	{ 0x1589E5, "BA E8 2C 00 00" },
	{ 0x158AA3, "48 8D 8D 78 23 00 00 74 07 48 8B 0D 25 49 B3 00 83 3C B1 00 90" },
	{ 0x158C4C, "48 8B 0D 85 47 B3 00" },
	{ 0x158C59, "83 BC B1 58 08 00 00 00" },
	{ 0x158CCC, "48 8B 0D 15 47 B3 00" },
	{ 0x158CDB, "83 BC 81 60 0A 00 00 00" },
	{ 0x158CFC, "48 8B 0D DD 46 B3 00" },
	{ 0x158D07, "8B 84 81 5C 09 00 00" },
	{ 0x158E73, "48 8B 0D 5E 45 B3 00" },
	{ 0x158E80, "83 BC 81 78 23 00 00 00" },
	{ 0x158EE3, "48 8B 0D EE 44 B3 00" },
	{ 0x158EF0, "83 BC 81 58 08 00 00 00" },
	{ 0x158F48, "4C 8B 0D 81 44 B3 00" },
	{ 0x158F57, "41 83 BC 81 50 08 00 00 00" },
	{ 0x158F62, "83 BC 81 58 08 00 00 00" },
	{ 0x158F79, "41 8B 84 81 40 04 00 00" },
	{ 0x158F82, "8B 84 81 48 04 00 00" },
	{ 0x158F98, "4C 8B 0D 31 44 B3 00" },
	{ 0x158FA7, "41 83 BC 81 50 08 00 00 00" },
	{ 0x158FB2, "83 BC 81 58 08 00 00 00" },
	{ 0x158FC9, "41 8B 84 81 44 05 00 00" },
	{ 0x158FD2, "8B 84 81 4C 05 00 00" },
	{ 0x158FE8, "4C 8B 0D E1 43 B3 00" },
	{ 0x158FF7, "41 83 BC 81 50 08 00 00 00" },
	{ 0x159002, "83 BC 81 58 08 00 00 00" },
	{ 0x159019, "41 8B 84 81 48 06 00 00" },
	{ 0x159022, "8B 84 81 50 06 00 00" },
	{ 0x159038, "4C 8B 0D 91 43 B3 00" },
	{ 0x159047, "41 83 BC 81 50 08 00 00 00" },
	{ 0x159052, "83 BC 81 58 08 00 00 00" },
	{ 0x159069, "41 8B 84 81 4C 07 00 00" },
	{ 0x159072, "8B 84 81 54 07 00 00" },
	{ 0x159088, "4C 8B 0D 41 43 B3 00" },
	{ 0x159097, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1590A2, "83 BC 81 58 08 00 00 00" },
	{ 0x1590B9, "41 8B 84 81 5C 0B 00 00" },
	{ 0x1590C2, "8B 84 81 64 0B 00 00" },
	{ 0x1590D8, "4C 8B 0D F1 42 B3 00" },
	{ 0x1590E7, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1590F2, "83 BC 81 58 08 00 00 00" },
	{ 0x159109, "41 8B 84 81 60 0C 00 00" },
	{ 0x159112, "8B 84 81 68 0C 00 00" },
	{ 0x159128, "4C 8B 0D A1 42 B3 00" },
	{ 0x159137, "41 83 BC 81 50 08 00 00 00" },
	{ 0x159142, "83 BC 81 58 08 00 00 00" },
	{ 0x159159, "41 8B 84 81 64 0D 00 00" },
	{ 0x159162, "8B 84 81 6C 0D 00 00" },
	{ 0x159178, "4C 8B 0D 51 42 B3 00" },
	{ 0x159187, "41 83 BC 81 50 08 00 00 00" },
	{ 0x159192, "83 BC 81 58 08 00 00 00" },
	{ 0x1591A9, "41 8B 84 81 68 0E 00 00" },
	{ 0x1591B2, "8B 84 81 70 0E 00 00" },
	{ 0x1591C8, "4C 8B 0D 01 42 B3 00" },
	{ 0x1591D7, "41 83 BC 81 50 08 00 00 00" },
	{ 0x1591E2, "83 BC 81 58 08 00 00 00" },
	{ 0x1591F9, "41 8B 84 81 6C 0F 00 00" },
	{ 0x159202, "8B 84 81 74 0F 00 00" },
	{ 0x159218, "4C 8B 0D B1 41 B3 00" },
	{ 0x159227, "41 83 BC 81 50 08 00 00 00" },
	{ 0x159232, "83 BC 81 58 08 00 00 00" },
	{ 0x159249, "41 8B 84 81 70 10 00 00" },
	{ 0x159252, "8B 84 81 78 10 00 00" },
	{ 0x159271, "48 8B 0D 78 41 B3 00" },
	{ 0x15929C, "48 8B 0D 35 41 B3 00" },
	{ 0x1592AB, "83 BC 81 58 08 00 00 00" },
};
static_assert(sizeof(PR_DOC_NEW_BYTES) / sizeof(PR_DOC_NEW_BYTES[0]) == PR_PATCH_SITE_COUNT);

//-----------------------------------------------------------------------------
// Purpose: the stock formulas reproduce every original instruction, every
//          replacement fits its encoding, and for 64 players every
//          replacement equals the doc
//-----------------------------------------------------------------------------
constexpr bool PR_VerifySite(const size_t i)
{
	const PRPatchSite_t& site = PR_PATCH_SITES[i];
	const MaxPlayersBytes_t original = MaxPlayers_ParseHex(site.pszOriginal);
	const MaxPlayersBytes_t stock = PR_SiteBytes(site, false);
	const MaxPlayersBytes_t sdk = PR_SiteBytes(site, true);

	if (!original.bValid || !(stock == original) || !sdk.bValid || sdk.size != original.size)
		return false;

	if constexpr (MAX_PLAYERS_SDK == 64)
	{
		if (PR_DOC_NEW_BYTES[i].nRVA != site.nRVA || !(MaxPlayers_ParseHex(PR_DOC_NEW_BYTES[i].pszNew) == sdk))
			return false;
	}

	return true;
}

constexpr bool PR_VerifySites()
{
	for (size_t i = 0; i < PR_PATCH_SITE_COUNT; i++)
	{
		if (!PR_VerifySite(i))
			return false;
	}
	return true;
}
static_assert(PR_VerifySites(), "a C_PlayerResource site does not match the layout or docs/re/limits.md Appendix B");

#endif // MAXPLAYERS_PLAYERRESOURCE_SITES_H
