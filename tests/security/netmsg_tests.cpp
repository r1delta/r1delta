//===========================================================================//
//
// Purpose: Tests of the net message guards' decision functions: the bit
//          reader, SVC_CreateStringTable checks, the string table update
//          pre-read, SVC_Playlists sizes, SVC_PlaylistOverrides, the
//          NET_SignonState pre-read and the delta decoding helpers
//          (engine/*_bounds.cpp).
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "security/message_reader.h"
#include "security/message_policy.h"
#include "security_tests.h"

//-----------------------------------------------------------------------------
// Purpose: LSB-first bit writer (the engine's bf_write order)
//-----------------------------------------------------------------------------
class CTestBitWriter
{
public:
	CTestBitWriter& Bits(const uint32 nValue, const int nBits)
	{
		for (int i = 0; i < nBits; i++)
		{
			if (m_nBits % SEC_BITS_PER_BYTE == 0)
				m_Bytes.push_back(0);
			if ((nValue >> i) & 1)
				m_Bytes.back() |= static_cast<uint8>(1u << (m_nBits % SEC_BITS_PER_BYTE));
			m_nBits++;
		}
		return *this;
	}

	CTestBitWriter& String(const char* const pszText)
	{
		for (const char* p = pszText; ; p++)
		{
			Bits(static_cast<uint8>(*p), SEC_BITS_PER_BYTE);
			if (!*p)
				break;
		}
		return *this;
	}

	CSecBitReader Reader(void) const { return CSecBitReader(m_Bytes.data(), m_nBits); }
	size_t NumBits(void) const { return m_nBits; }

private:
	std::vector<uint8> m_Bytes;
	size_t m_nBits = 0;
};

//-----------------------------------------------------------------------------
// Purpose: the bit reader matches the writer and overflows at the end
//-----------------------------------------------------------------------------
static void NetMsg_TestBitReader()
{
	CTestBitWriter writer;
	writer.Bits(5, 3).Bits(0xDEADBEEF, 32).String("ab").Bits(1, 1);

	CSecBitReader reader = writer.Reader();
	Check(reader.ReadUBits(3) == 5, "bitread: 3 bits");
	Check(reader.ReadUBits(32) == 0xDEADBEEF, "bitread: 32 bits across bytes");
	reader.SkipString();
	Check(reader.ReadBit(), "bitread: bit after a skipped string");
	Check(!reader.IsOverflowed(), "bitread: no overflow inside the data");
	Check(reader.ReadUBits(8) == 0 && reader.IsOverflowed(), "bitread: overflow past the end reads zero");

	CSecBitReader skip = writer.Reader();
	skip.SkipBits(writer.NumBits() + 1);
	Check(skip.IsOverflowed(), "bitread: skipping past the end overflows");
}

static void NetMsg_TestNativeBitView()
{
	alignas(4) const uint8 data[] = { 0xD6, 0x79, 0xA5 };
	bf_read native(data, sizeof(data), 19);
	native.StartReading(data, sizeof(data), 5, 19);

	CSecBitReader view(native, 9);
	Check(view.ReadUBits(9) == 0x1CE && view.GetNumBitsRead() == 14,
		"bitview: bounded view starts at an unaligned native cursor");
	Check(!view.ReadBit() && view.IsOverflowed(),
		"bitview: view cannot read beyond its own limit");
	Check(native.GetNumBitsRead() == 5 && !native.IsOverflowed() && native.ReadUBitLong(9) == 0x1CE,
		"bitview: validation leaves the native cursor and next value unchanged");

	CSecBitReader tail(native);
	Check(tail.GetNumBitsLeft() == 5 && tail.ReadUBits(6) == 0 && tail.IsOverflowed(),
		"bitview: native logical end excludes physically present tail bits");
	Check(native.GetNumBitsRead() == 14 && !native.IsOverflowed(),
		"bitview: view overflow does not overflow the native reader");

	CSecBitReader empty(native, 0);
	Check(!empty.ReadBit() && empty.IsOverflowed() && empty.GetNumBitsRead() == 14,
		"bitview: zero-length view stays at the native cursor");
	bf_read nullNative(nullptr, 0);
	CSecBitReader nullView(nullNative);
	Check(nullView.ReadUBits(1) == 0 && nullView.IsOverflowed(),
		"bitview: null empty native buffer refuses a bit without reading memory");
}

static void NetMsg_TestUBitVar()
{
	const struct WireCase
	{
		uint32 nValue;
		int nBits;
		uint8 bytes[5];
	} cases[] = {
		{ 0,          6,  { 0x00, 0x00, 0x00, 0x00, 0x00 } },
		{ 15,         6,  { 0x0F, 0x00, 0x00, 0x00, 0x00 } },
		{ 16,         10, { 0x50, 0x00, 0x00, 0x00, 0x00 } },
		{ 255,        10, { 0xDF, 0x03, 0x00, 0x00, 0x00 } },
		{ 256,        14, { 0x20, 0x04, 0x00, 0x00, 0x00 } },
		{ 4095,       14, { 0xEF, 0x3F, 0x00, 0x00, 0x00 } },
		{ 4096,       34, { 0x30, 0x40, 0x00, 0x00, 0x00 } },
		{ UINT32_MAX, 34, { 0xFF, 0xFF, 0xFF, 0xFF, 0x03 } },
	};
	for (const WireCase& test : cases)
	{
		alignas(4) uint8 encoded[8] = {};
		bf_write writer(encoded, sizeof(encoded));
		writer.WriteUBitVar(test.nValue);
		Check(!writer.IsOverflowed() && writer.GetNumBitsWritten() == test.nBits &&
			memcmp(encoded, test.bytes, sizeof(test.bytes)) == 0,
			"ubitvar: exact high-selector wire bytes at each encoding boundary");

		bf_read reader(test.bytes, (test.nBits + 7) / 8, test.nBits);
		Check(reader.ReadUBitVar() == test.nValue && reader.GetNumBitsRead() == test.nBits && !reader.IsOverflowed(),
			"ubitvar: canonical reader decodes literal protocol bytes");

		alignas(4) uint8 shifted[8] = {};
		bf_write shiftedWriter(shifted, sizeof(shifted));
		shiftedWriter.CBitWrite::WriteUBitLong(0x55, 7);
		shiftedWriter.WriteUBitVar(test.nValue);
		bf_read shiftedReader(shifted, sizeof(shifted), test.nBits + 7);
		shiftedReader.StartReading(shifted, sizeof(shifted), 7, test.nBits + 7);
		Check((shifted[0] & 0x7F) == 0x55 && shiftedReader.ReadUBitVar() == test.nValue &&
			shiftedReader.GetNumBitsRead() == test.nBits + 7 && !shiftedReader.IsOverflowed(),
			"ubitvar: unaligned encoding crosses dwords without overwriting the prefix");
	}

	const struct OverflowCase
	{
		uint32 nValue;
		int nBits;
		uint8 nPrefix;
	} overflows[] = {
		{ 16,         5,  0x00 },
		{ 255,        9,  0x1F },
		{ 4095,       13, 0x2F },
		{ UINT32_MAX, 33, 0x3F },
	};
	for (const OverflowCase& test : overflows)
	{
		alignas(4) uint8 encoded[8] = {};
		bf_write writer(encoded, sizeof(encoded), test.nBits);
		writer.SetAssertOnOverflow(false);
		writer.WriteUBitVar(test.nValue);
		const uint8 expected[sizeof(encoded)] = { test.nPrefix };
		Check(writer.IsOverflowed() && writer.GetNumBitsWritten() == test.nBits &&
			memcmp(encoded, expected, sizeof(encoded)) == 0,
			"ubitvar: truncated output retains the same committed selector and end cursor");
	}
}

//-----------------------------------------------------------------------------
// Purpose: SVC_CreateStringTable checks (row 9; intake E2, E3)
//-----------------------------------------------------------------------------
static void NetMsg_TestCreateStringTable()
{
	SecCreateStringTable_t msg = {};
	msg.m_pszName = "modelprecache";
	msg.m_nMaxEntries = 1024;
	msg.m_nNumEntries = 10;
	msg.m_nPayloadBits = 64 + 8 * 1000;
	msg.m_bCompressed = true;
	msg.m_nUncompressedSize = 4000;
	msg.m_nCompressedSize = 1000;
	msg.m_nTableCount = 3;
	Check(Sec_CheckCreateStringTable(msg) == nullptr, "createtable: valid compressed table");

	SecCreateStringTable_t wrap = msg;
	wrap.m_nUncompressedSize = 0xFFFFFFFF; // (size + 3) & ~3 wraps to 0 in 32 bits
	Check(Sec_CheckCreateStringTable(wrap) != nullptr, "createtable: uncompressed size 0xFFFFFFFF refused");
	wrap.m_nUncompressedSize = 0xFFFFFFFD;
	Check(Sec_CheckCreateStringTable(wrap) != nullptr, "createtable: uncompressed size 0xFFFFFFFD refused");
	wrap.m_nUncompressedSize = SEC_STRINGTABLE_MAX_UNCOMPRESSED_BYTES;
	Check(Sec_CheckCreateStringTable(wrap) == nullptr, "createtable: uncompressed size at the limit accepted");

	SecCreateStringTable_t over = msg;
	over.m_nCompressedSize = 1001;
	Check(Sec_CheckCreateStringTable(over) != nullptr, "createtable: compressed size beyond the payload refused");
	over.m_nCompressedSize = 0x20000000; // ReadBits(8 * size) wraps to 0
	Check(Sec_CheckCreateStringTable(over) != nullptr, "createtable: compressed size 0x20000000 refused");
	over = msg;
	over.m_nPayloadBits = 63;
	Check(Sec_CheckCreateStringTable(over) != nullptr, "createtable: payload shorter than the sizes refused");

	SecCreateStringTable_t entries = msg;
	entries.m_nNumEntries = 1025;
	Check(Sec_CheckCreateStringTable(entries) != nullptr, "createtable: entries above the maximum refused");

	SecCreateStringTable_t twice = msg;
	twice.m_bNameExists = true;
	Check(Sec_CheckCreateStringTable(twice) != nullptr, "createtable: second table of one name refused");
	SecCreateStringTable_t many = msg;
	many.m_nTableCount = SEC_STRINGTABLE_MAX_TABLES;
	Check(Sec_CheckCreateStringTable(many) != nullptr, "createtable: 33rd table refused");

	SecCreateStringTable_t minimap = msg;
	minimap.m_pszName = "MinimapMaterials";
	minimap.m_nMaxEntries = 256;
	Check(Sec_CheckCreateStringTable(minimap) == nullptr, "createtable: stock MinimapMaterials accepted");
	minimap.m_nMaxEntries = 65536 / 2;
	Check(Sec_CheckCreateStringTable(minimap) != nullptr, "createtable: MinimapMaterials above 256 refused");

	SecCreateStringTable_t raw = msg;
	raw.m_bCompressed = false;
	raw.m_nUncompressedSize = 0xFFFFFFFF;
	Check(Sec_CheckCreateStringTable(raw) == nullptr, "createtable: sizes ignored for an uncompressed table");

	Check(Sec_StringTableEntryCap("userinfo") < 0, "createtable: engine tables not capped");
	Check(Sec_StringTableEntryCap("ImpactEffectTableNames") == 256, "createtable: ImpactEffectTableNames cap is the stock 256");
}

//-----------------------------------------------------------------------------
// Purpose: string table update pre-read (intake E1, inventory 2.4)
//-----------------------------------------------------------------------------
static void NetMsg_TestStringTableUpdate()
{
	SecStringTableInfo_t table = {};
	table.m_nMaxEntries = 256;
	table.m_nEntryBits = 8;
	table.m_nDictionaryBits = 12;

	// Two entries: index 0 explicit with a string and user data, then the
	// next index with a substring of entry 0.
	CTestBitWriter good;
	good.Bits(0, 1);                                     // not dictionary encoded
	good.Bits(0, 1).Bits(0, 8).Bits(1, 1).Bits(0, 1).String("models/a.mdl").Bits(1, 1).Bits(3, 14).Bits(0xABCDEF, 24);
	good.Bits(1, 1).Bits(1, 1).Bits(1, 1).Bits(0, 5).Bits(7, 5).String("b.mdl").Bits(0, 1);
	{
		CSecBitReader reader = good.Reader();
		Check(Sec_CheckStringTableUpdate(reader, table, 2) == nullptr, "update: well formed update accepted");
	}
	{
		CSecBitReader reader = good.Reader();
		Check(Sec_CheckStringTableUpdate(reader, table, 3) != nullptr, "update: entry count beyond the data refused");
	}
	{
		CSecBitReader reader = good.Reader();
		Check(Sec_CheckStringTableUpdate(reader, table, 65535) != nullptr, "update: 65535 entries refused");
	}

	CTestBitWriter substring;
	substring.Bits(0, 1);
	substring.Bits(1, 1).Bits(1, 1).Bits(1, 1).Bits(4, 5).Bits(3, 5).String("x").Bits(0, 1); // history is empty
	{
		CSecBitReader reader = substring.Reader();
		Check(Sec_CheckStringTableUpdate(reader, table, 1) != nullptr, "update: substring of an empty history refused");
	}

	SecStringTableInfo_t small = table;
	small.m_nMaxEntries = 100;
	CTestBitWriter index;
	index.Bits(0, 1).Bits(0, 1).Bits(200, 8).Bits(0, 1).Bits(0, 1);
	{
		CSecBitReader reader = index.Reader();
		Check(Sec_CheckStringTableUpdate(reader, small, 1) != nullptr, "update: entry index outside the table refused");
	}

	SecStringTableInfo_t fixed = table;
	fixed.m_bFixedUserData = true;
	fixed.m_nUserDataSizeBits = 2;
	CTestBitWriter fixedData;
	fixedData.Bits(0, 1).Bits(1, 1).Bits(0, 1).Bits(1, 1).Bits(2, 2);
	{
		CSecBitReader reader = fixedData.Reader();
		Check(Sec_CheckStringTableUpdate(reader, fixed, 1) == nullptr, "update: fixed-size user data accepted");
	}

	CTestBitWriter dictionary;
	dictionary.Bits(1, 1);                                          // dictionary encoded
	dictionary.Bits(1, 1).Bits(1, 1).Bits(1, 1).Bits(0, 1).Bits(77, 12).Bits(0, 1);
	{
		CSecBitReader reader = dictionary.Reader();
		Check(Sec_CheckStringTableUpdate(reader, table, 1) == nullptr, "update: dictionary entry accepted");
	}
}

//-----------------------------------------------------------------------------
// Purpose: SVC_Playlists sizes (intake G1) and overrides (intake R12)
//-----------------------------------------------------------------------------
static void NetMsg_TestPlaylists()
{
	const size_t nBits = 8 * 5000;
	Check(Sec_CheckPlaylistSizes(4000, 160000, nBits) == nullptr, "playlists: valid sizes accepted");
	Check(Sec_CheckPlaylistSizes(4000, 4000, nBits) == nullptr, "playlists: exact-fit sizes accepted");
	Check(Sec_CheckPlaylistSizes(0x7FFFFFFF, 0x7FFFFFFF, nBits) != nullptr, "playlists: 0x7FFFFFFF refused");
	Check(Sec_CheckPlaylistSizes(4000, SEC_PLAYLISTS_MAX_BYTES + 1, nBits) != nullptr, "playlists: uncompressed above the limit refused");
	Check(Sec_CheckPlaylistSizes(-1, 10, nBits) != nullptr, "playlists: negative size refused");
	Check(Sec_CheckPlaylistSizes(5001, 6000, nBits) != nullptr, "playlists: compressed size beyond the message refused");
	Check(Sec_CheckPlaylistSizes(10, 5, nBits) != nullptr, "playlists: uncompressed below compressed refused");

	CTestBitWriter good;
	good.Bits(2, 8).Bits(3, 8).Bits('a', 8).Bits('b', 8).Bits('c', 8).Bits(1, 8).Bits('1', 8).Bits(0, 8).Bits(0, 8);
	{
		CSecBitReader reader = good.Reader();
		Check(Sec_CheckPlaylistOverrides(reader) == nullptr, "overrides: two overrides accepted");
	}

	CTestBitWriter count;
	count.Bits(65, 8);
	{
		CSecBitReader reader = count.Reader();
		Check(Sec_CheckPlaylistOverrides(reader) != nullptr, "overrides: count 65 refused");
	}

	CTestBitWriter name;
	name.Bits(1, 8).Bits(128, 8);
	{
		CSecBitReader reader = name.Reader();
		Check(Sec_CheckPlaylistOverrides(reader) != nullptr, "overrides: name length 128 refused");
	}

	CTestBitWriter value;
	value.Bits(1, 8).Bits(1, 8).Bits('a', 8).Bits(64, 8);
	{
		CSecBitReader reader = value.Reader();
		Check(Sec_CheckPlaylistOverrides(reader) != nullptr, "overrides: value length 64 refused");
	}

	CTestBitWriter truncated;
	truncated.Bits(3, 8).Bits(10, 8);
	{
		CSecBitReader reader = truncated.Reader();
		Check(Sec_CheckPlaylistOverrides(reader) != nullptr, "overrides: truncated payload refused");
	}
}

//-----------------------------------------------------------------------------
// Purpose: writes a NET_SignonState payload as the engine's writer does
//-----------------------------------------------------------------------------
static void NetMsg_WriteSignonState(CTestBitWriter& writer, const uint32 nIdBytes, const char* const pszMap,
	const uint32 nMapBytes, const char* const pszMode, const uint32 nModeBytes)
{
	writer.Bits(6, SEC_SIGNONSTATE_STATE_BITS).Bits(3, SEC_SIGNONSTATE_FIELD_BITS).Bits(12, SEC_SIGNONSTATE_FIELD_BITS);
	writer.Bits(nIdBytes, SEC_SIGNONSTATE_FIELD_BITS);
	for (uint32 i = 0; i < nIdBytes; i++)
		writer.Bits(i, SEC_BITS_PER_BYTE);
	writer.Bits(nMapBytes, SEC_SIGNONSTATE_FIELD_BITS);
	for (uint32 i = 0; i < nMapBytes; i++)
		writer.Bits(static_cast<uint8>(pszMap[i % strlen(pszMap)]), SEC_BITS_PER_BYTE);
	writer.Bits(nModeBytes, SEC_SIGNONSTATE_FIELD_BITS);
	for (uint32 i = 0; i < nModeBytes; i++)
		writer.Bits(static_cast<uint8>(pszMode[i % strlen(pszMode)]), SEC_BITS_PER_BYTE);
	writer.Bits(0, SEC_SIGNONSTATE_FLAG_BITS).String("default").Bits(7, SEC_SIGNONSTATE_FIELD_BITS);
	writer.String("campaign_carousel").Bits(0x1234, SEC_SIGNONSTATE_FIELD_BITS);
}

//-----------------------------------------------------------------------------
// Purpose: NET_SignonState pre-read: names the stock reader stops the game on
//          are refused, a valid payload is read to its end
//-----------------------------------------------------------------------------
static void NetMsg_TestSignonState()
{
	constexpr uint32 TRAILER_BITS = 31;

	CTestBitWriter good;
	NetMsg_WriteSignonState(good, 8, "mp_lobby", 8, "campaign_carousel", 17);
	const size_t nPayloadBits = good.NumBits();
	good.Bits(0x7FFFFFFF, TRAILER_BITS);
	{
		CSecBitReader reader = good.Reader();
		Check(Sec_CheckSignonState(reader) == nullptr, "signonstate: server payload accepted");
		Check(reader.GetNumBitsRead() == nPayloadBits, "signonstate: read ends at the end of the payload");
	}

	CTestBitWriter limits;
	NetMsg_WriteSignonState(limits, SEC_SIGNONSTATE_MAX_ID_BYTES, "m", SEC_SIGNONSTATE_MAX_NAME_BYTES, "g", SEC_SIGNONSTATE_MAX_NAME_BYTES);
	{
		CSecBitReader reader = limits.Reader();
		Check(Sec_CheckSignonState(reader) == nullptr && !reader.IsOverflowed(), "signonstate: 1280-byte id block and 32-character names accepted");
	}

	CTestBitWriter client;
	NetMsg_WriteSignonState(client, 0, "", 0, "", 0);
	{
		CSecBitReader reader = client.Reader();
		Check(Sec_CheckSignonState(reader) == nullptr, "signonstate: client payload without names accepted");
	}

	CTestBitWriter longMode;
	NetMsg_WriteSignonState(longMode, 0, "mp_lobby", 8, "a_custom_game_mode_name_over_32_chars", 37);
	{
		CSecBitReader reader = longMode.Reader();
		Check(Sec_CheckSignonState(reader) != nullptr, "signonstate: 37-character game mode refused");
	}

	CTestBitWriter longMap;
	NetMsg_WriteSignonState(longMap, 0, "mp_a_converted_map_name_of_33_ch", 33, "tdm", 3);
	{
		CSecBitReader reader = longMap.Reader();
		Check(Sec_CheckSignonState(reader) != nullptr, "signonstate: 33-character map refused");
	}

	CTestBitWriter negative;
	negative.Bits(6, SEC_SIGNONSTATE_STATE_BITS).Bits(3, SEC_SIGNONSTATE_FIELD_BITS).Bits(12, SEC_SIGNONSTATE_FIELD_BITS)
		.Bits(0, SEC_SIGNONSTATE_FIELD_BITS).Bits(0, SEC_SIGNONSTATE_FIELD_BITS).Bits(0xFFFFFFF0, SEC_SIGNONSTATE_FIELD_BITS);
	{
		CSecBitReader reader = negative.Reader();
		Check(Sec_CheckSignonState(reader) != nullptr, "signonstate: negative game mode length refused");
	}

	CTestBitWriter truncated;
	truncated.Bits(6, SEC_SIGNONSTATE_STATE_BITS).Bits(3, SEC_SIGNONSTATE_FIELD_BITS);
	{
		CSecBitReader reader = truncated.Reader();
		Check(Sec_CheckSignonState(reader) == nullptr && reader.IsOverflowed(), "signonstate: truncated payload left to the engine");
	}
}

//-----------------------------------------------------------------------------
// Purpose: delta decoding helpers (row 11)
//-----------------------------------------------------------------------------
static void NetMsg_TestDelta()
{
	Check(Sec_SendPropTypeValid(0) && Sec_SendPropTypeValid(8), "delta: types 0..8 valid");
	Check(!Sec_SendPropTypeValid(9) && !Sec_SendPropTypeValid(31) && !Sec_SendPropTypeValid(-1), "delta: types 9..31 refused");
	Check(!Sec_DecodablePropType(DPT_DataTable), "delta: DataTable props not decodable");

}

void NetMsg_RunTests()
{
	NetMsg_TestBitReader();
	NetMsg_TestNativeBitView();
	NetMsg_TestUBitVar();
	NetMsg_TestCreateStringTable();
	NetMsg_TestStringTableUpdate();
	NetMsg_TestPlaylists();
	NetMsg_TestSignonState();
	NetMsg_TestDelta();
}
