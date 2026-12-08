//=============================================================================//
//
// Purpose: SDK decoded-message and native storage bounds policy; engine-free.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"
#include "dt_common.h"
#include "security/message_reader.h"

//
// Purpose: Bounds rules of the script native guards (script class and entity-list guards). Engine-free (the unit tests compile them).
//

// SQClass member indexes are 24 bits wide (masked with 0xFFFFFF in
// SQClass::NewSlot, launcher.dll+0x5B250; flag bits 0x1000000/0x2000000
// above them): a class with that many default values or methods would make
// the next index collide with the flag bits (CVE-2021-41556).
constexpr uint32 SQCLASS_MEMBER_MAX_COUNT = 0x00FFFFFF;

// True when a member can be added to a class with these counts.
bool SecSq_ClassHasRoom(uint32 nDefaultValues, uint32 nMethods);

// Client entity list: NUM_ENT_ENTRIES 0x4000 (handles masked with 0x3FFF,
// client.dll+0xDBE70); GetEntByIndex (client+0x1B3960) maps an index
// below -1 to the client-only entry '4094 - index'.
constexpr int CLIENT_NUM_ENT_ENTRIES = 0x4000;
constexpr int CLIENT_ONLY_INDEX_BASE = 4094;

// True when GetEntByIndex reads an entry inside the list for this index
// (-1 is "no entity" and reads nothing).
bool SecEnt_IsListIndex(int nIndex);

//
// Purpose: Clamp of a client's CUserCmd after server_local's ReadUsercmd
//          (server_local.dll+0x2576F0). Layout read from the reader's
//          stores and the random seed MD5 (+0x25A570, which hashes +0x98,
//          +0x28 (move, 12 bytes), +0x08, +0x0C (view angles, 12 bytes),
//          +0x9C): 32-bit raw float fields at +0x08..+0x14 (command time and
//          view angles) and +0x1C..+0x3C, the camera block at +0x7C..+0x90,
//          and two 72-byte records at +0xA4 whose count (+0xA8, +0xF0) is
//          read unclamped and followed by 8 + 8 slots (intake G3).
//          Engine-free (the unit tests compile it). Intake G3, R13, N5.
//

// Size of the fields the reader writes (two records end at +0x134).
constexpr size_t USERCMD_READ_SIZE = 0x134;

// Raw 32-bit float field ranges [first, last] (inclusive, step 4).
constexpr size_t USERCMD_FLOATS_A_FIRST = 0x08;
constexpr size_t USERCMD_FLOATS_A_LAST = 0x14;
constexpr size_t USERCMD_FLOATS_B_FIRST = 0x1C;
constexpr size_t USERCMD_FLOATS_B_LAST = 0x3C;
constexpr size_t USERCMD_FLOATS_C_FIRST = 0x7C;
constexpr size_t USERCMD_FLOATS_C_LAST = 0x90;
// A declared zero frame time uses interval_per_tick; negative/non-finite is invalid.
constexpr size_t USERCMD_CLAMP_FRAMETIME_OFFSET = 0xA0;

// Target records: count field and the slots each count indexes.
constexpr size_t USERCMD_TARGET_COUNT_0 = 0xA8;
constexpr size_t USERCMD_TARGET_COUNT_1 = 0xF0;
constexpr int32 USERCMD_TARGET_MAX = 8;

// Replaces non-finite floats and negative declared frame time by 0, clamps the
// target counts to 0..8, and returns the number of fields changed.
int SecUsercmd_Clamp(uint8* pUserCmd);

//
// Purpose: Deterministic bounds decisions for engine/dt_encode.cpp.
//
// Engine free: tests/security compiles this file.
//

// Shared with the native decoder; dt_common.h has no engine dependencies.

// True when a send table may carry a prop of this type.
bool Sec_SendPropTypeValid(int nType);

// True when a prop of this type can be decoded or skipped.
bool Sec_DecodablePropType(int nType);

//
// Purpose: Engine-free bounded playlist message parsing, shared by native
//          message serialization and engine/playlists_parse.cpp.
//
// Engine free: tests/security compiles this file.
//

// Largest playlist text, compressed or not: 12 times the stock 166 KB
// playlists.txt (r1delta content), far below the stock reader's 2 GB.
constexpr int32 SEC_PLAYLISTS_MAX_BYTES = 0x200000;

// SVC_PlaylistOverrides fields (engine.dll+0x1A1350): 8-bit count of at
// most 64 records, 8-bit name length below 128, 8-bit value length below 64.
constexpr int SEC_PLAYLIST_OVERRIDE_FIELD_BITS = 8;
constexpr uint32 SEC_PLAYLIST_OVERRIDE_MAX_COUNT = 64;
constexpr uint32 SEC_PLAYLIST_OVERRIDE_NAME_LIMIT = 128;
constexpr uint32 SEC_PLAYLIST_OVERRIDE_VALUE_LIMIT = 64;

// SVC_Playlists: 'nCompressedSize' bytes follow in the message (raw text
// when not compressed), 'nUncompressedSize' is the text size when
// compressed (the stock reader requires uncompressed >= compressed either
// way). nullptr when the sizes are acceptable, else the reason.
const char* Sec_CheckPlaylistSizes(int32 nCompressedSize, int32 nUncompressedSize, size_t nBitsLeft);

// Reads an SVC_PlaylistOverrides payload as the engine does; nullptr when
// it is well formed, else the reason (the engine raises a fatal Error for
// each of these).
const char* Sec_CheckPlaylistOverrides(CSecBitReader& reader);

//
// Purpose: NET_SignonState pre-read (engine.dll+0x211110 reads it, both
//          directions): 8-bit state, 32-bit spawn count, 32-bit player
//          count, 32-bit byte count of the player id block and the bytes,
//          the map and the game mode name (each a 32-bit byte count and the
//          bytes), an 8-bit flag, the playlist type string, the 32-bit
//          playlist version, the playlist name string and the 32-bit sound
//          script checksum. The stock reader stops the game with a fatal
//          Error for a name of more than 32 bytes and resizes its buffers to
//          a negative count.
//
// Engine free: tests/security compiles this file.
//
constexpr int SEC_SIGNONSTATE_STATE_BITS = 8;
constexpr int SEC_SIGNONSTATE_FIELD_BITS = 32;
constexpr int SEC_SIGNONSTATE_FLAG_BITS = 8;
constexpr int32 SEC_SIGNONSTATE_MAX_ID_BYTES = 0x500;
constexpr int32 SEC_SIGNONSTATE_MAX_NAME_BYTES = 32;

// Reads a NET_SignonState payload to its end as the engine does; nullptr when
// the engine reads it without a fatal Error, else the reason. A payload
// cut short is left to the engine, which drops it.
const char* Sec_CheckSignonState(CSecBitReader& reader);

//
// Purpose: Decision functions of the string table message guards
//          (networkstringtable.cpp): SVC_CreateStringTable fields and sizes,
//          and a pre-read of a string table update before the engine's
//          CNetworkStringTable::ParseUpdate runs it.
//
// Engine free: tests/security compiles this file.
//

// Tables a client holds (CNetworkStringTableContainer::CreateStringTable
// raises a fatal Sys_Error at the 33rd).
constexpr int SEC_STRINGTABLE_MAX_TABLES = 32;

// A compressed SVC_CreateStringTable payload starts with two 32-bit sizes.
constexpr int SEC_STRINGTABLE_SIZE_FIELD_BITS = 32;
constexpr int SEC_STRINGTABLE_COMPRESSED_HEADER_BITS = 2 * SEC_STRINGTABLE_SIZE_FIELD_BITS;

// Largest uncompressed table: the payload length field has 21 bits (256 KB)
// and LZSS expands at most 8 times (a 2-byte match yields up to 16 bytes),
// so no real table exceeds 2 MB. Bounds the client's allocation and keeps
// the engine's 32-bit '(size + 3) & ~3' from wrapping to 0.
constexpr uint32 SEC_STRINGTABLE_MAX_UNCOMPRESSED_BYTES = 0x200000;

// ParseUpdate: entry history, substring fields, user data length bits.
constexpr int SEC_STRINGTABLE_HISTORY_SIZE = 32;
constexpr int SEC_STRINGTABLE_SUBSTRING_INDEX_BITS = 5;
constexpr int SEC_STRINGTABLE_SUBSTRING_LENGTH_BITS = 5;
constexpr int SEC_STRINGTABLE_USERDATA_LENGTH_BITS = 14;

//-----------------------------------------------------------------------------
// The fields of a received SVC_CreateStringTable the guard decides on
//-----------------------------------------------------------------------------
struct SecCreateStringTable_t
{
	const char* m_pszName;
	int m_nMaxEntries;          // 16 bits
	int m_nNumEntries;          // log2(max) + 1 bits
	int m_nPayloadBits;         // 21 bits
	bool m_bCompressed;
	uint32 m_nUncompressedSize; // first 32 bits of a compressed payload
	uint32 m_nCompressedSize;   // next 32 bits
	int m_nTableCount;          // tables the client already holds
	bool m_bNameExists;         // a table of this name exists already
};

// Largest entry count the stock server creates the named table with
// (server_local.dll+0x1469D0, CServerGameDLL::CreateNetworkStringTables);
// -1 for names without a cap (engine tables, unknown names).
int Sec_StringTableEntryCap(const char* pszName);

// nullptr when the message may run, else the reason to refuse it.
const char* Sec_CheckCreateStringTable(const SecCreateStringTable_t& msg);

//-----------------------------------------------------------------------------
// The table a ParseUpdate call writes into
//-----------------------------------------------------------------------------
struct SecStringTableInfo_t
{
	int m_nMaxEntries;
	int m_nEntryBits;           // bits of an explicit entry index
	bool m_bFixedUserData;
	int m_nUserDataSizeBits;    // bits of fixed-size user data
	int m_nDictionaryBits;      // bits of an explicit dictionary index
};

// Reads an update of 'nEntries' entries as ParseUpdate would (the reader
// is a copy; the engine's own read follows when this passes). nullptr when
// it is well formed, else the reason: entry count above the table's
// maximum, entry index outside the table, substring reference to a history
// entry that does not exist, or a read past the end of the message.
const char* Sec_CheckStringTableUpdate(CSecBitReader& reader, const SecStringTableInfo_t& table, int nEntries);

