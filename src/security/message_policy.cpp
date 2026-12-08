//=============================================================================//
//
// Purpose: SDK decoded-message and native storage bounds policy; engine-free.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/message_policy.h"
#include <algorithm>
#include <cmath>

bool SecSq_ClassHasRoom(const uint32 nDefaultValues, const uint32 nMethods)
{
	return nDefaultValues < SQCLASS_MEMBER_MAX_COUNT && nMethods < SQCLASS_MEMBER_MAX_COUNT;
}

bool SecEnt_IsListIndex(const int nIndex)
{
	if (nIndex >= 0)
		return nIndex < CLIENT_NUM_ENT_ENTRIES;

	if (nIndex == -1)
		return false;

	// 4094 - index < 0x4000, computed without overflow for INT_MIN.
	return static_cast<int64>(CLIENT_ONLY_INDEX_BASE) - nIndex < CLIENT_NUM_ENT_ENTRIES;
}

static int SecUsercmd_ClampFloats(uint8* const pUserCmd, const size_t nFirst, const size_t nLast)
{
	int nChanged = 0;

	for (size_t nOffset = nFirst; nOffset <= nLast; nOffset += sizeof(float))
	{
		float flValue;
		memcpy(&flValue, pUserCmd + nOffset, sizeof(flValue));

		if (!std::isfinite(flValue))
		{
			flValue = 0.0f;
			memcpy(pUserCmd + nOffset, &flValue, sizeof(flValue));
			nChanged++;
		}
	}

	return nChanged;
}

static int SecUsercmd_ClampCount(uint8* const pUserCmd, const size_t nOffset)
{
	int32 nCount;
	memcpy(&nCount, pUserCmd + nOffset, sizeof(nCount));

	const int32 nClamped = std::clamp(nCount, 0, USERCMD_TARGET_MAX);

	if (nClamped == nCount)
		return 0;

	memcpy(pUserCmd + nOffset, &nClamped, sizeof(nClamped));
	return 1;
}

static int SecUsercmd_ClampFrameTime(uint8* const pUserCmd)
{
	float flFrameTime;
	memcpy(&flFrameTime, pUserCmd + USERCMD_CLAMP_FRAMETIME_OFFSET, sizeof(flFrameTime));
	if (std::isfinite(flFrameTime) && flFrameTime >= 0.0f)
		return 0;
	flFrameTime = 0.0f;
	memcpy(pUserCmd + USERCMD_CLAMP_FRAMETIME_OFFSET, &flFrameTime, sizeof(flFrameTime));
	return 1;
}

int SecUsercmd_Clamp(uint8* const pUserCmd)
{
	return SecUsercmd_ClampFloats(pUserCmd, USERCMD_FLOATS_A_FIRST, USERCMD_FLOATS_A_LAST)
		+ SecUsercmd_ClampFloats(pUserCmd, USERCMD_FLOATS_B_FIRST, USERCMD_FLOATS_B_LAST)
		+ SecUsercmd_ClampFloats(pUserCmd, USERCMD_FLOATS_C_FIRST, USERCMD_FLOATS_C_LAST)
		+ SecUsercmd_ClampFrameTime(pUserCmd)
		+ SecUsercmd_ClampCount(pUserCmd, USERCMD_TARGET_COUNT_0)
		+ SecUsercmd_ClampCount(pUserCmd, USERCMD_TARGET_COUNT_1);
}

//-----------------------------------------------------------------------------
// Purpose: true for the 9 types of the decoder table
//-----------------------------------------------------------------------------
bool Sec_SendPropTypeValid(const int nType)
{
	return nType >= DPT_Int && nType < DPT_NUMSendPropTypes;
}

//-----------------------------------------------------------------------------
// Purpose: true for the types whose Decode and Skip exist
//-----------------------------------------------------------------------------
bool Sec_DecodablePropType(const int nType)
{
	return Sec_SendPropTypeValid(nType) && nType != DPT_DataTable;
}

//-----------------------------------------------------------------------------
// Purpose: checks the two sizes of an SVC_Playlists message
//-----------------------------------------------------------------------------
const char* Sec_CheckPlaylistSizes(const int32 nCompressedSize, const int32 nUncompressedSize, const size_t nBitsLeft)
{
	if (nCompressedSize < 0 || nUncompressedSize < nCompressedSize)
		return "compressed size negative or above the uncompressed size";

	if (nUncompressedSize > SEC_PLAYLISTS_MAX_BYTES)
		return "size above the limit";

	if (static_cast<size_t>(nCompressedSize) > nBitsLeft / SEC_BITS_PER_BYTE)
		return "size beyond the message";

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: pre-reads an SVC_PlaylistOverrides payload
//-----------------------------------------------------------------------------
const char* Sec_CheckPlaylistOverrides(CSecBitReader& reader)
{
	const uint32 nCount = reader.ReadUBits(SEC_PLAYLIST_OVERRIDE_FIELD_BITS);
	if (nCount > SEC_PLAYLIST_OVERRIDE_MAX_COUNT)
		return "override count above 64";

	for (uint32 i = 0; i < nCount; i++)
	{
		const uint32 nNameLength = reader.ReadUBits(SEC_PLAYLIST_OVERRIDE_FIELD_BITS);
		if (nNameLength >= SEC_PLAYLIST_OVERRIDE_NAME_LIMIT)
			return "override name of 128 bytes or more";

		reader.SkipBits(static_cast<size_t>(nNameLength) * SEC_BITS_PER_BYTE);

		const uint32 nValueLength = reader.ReadUBits(SEC_PLAYLIST_OVERRIDE_FIELD_BITS);
		if (nValueLength >= SEC_PLAYLIST_OVERRIDE_VALUE_LIMIT)
			return "override value of 64 bytes or more";

		reader.SkipBits(static_cast<size_t>(nValueLength) * SEC_BITS_PER_BYTE);
	}

	if (reader.IsOverflowed())
		return "overrides read past the end of the message";

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: skips a 32-bit byte count and its bytes; false when the count lies
//          outside 0..nMaxBytes
//-----------------------------------------------------------------------------
static bool Sec_SkipSignonStateBlock(CSecBitReader& reader, const int32 nMaxBytes)
{
	const int32 nBytes = static_cast<int32>(reader.ReadUBits(SEC_SIGNONSTATE_FIELD_BITS));
	if (nBytes < 0 || nBytes > nMaxBytes)
		return false;

	reader.SkipBits(static_cast<size_t>(nBytes) * SEC_BITS_PER_BYTE);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: pre-reads a NET_SignonState payload
//-----------------------------------------------------------------------------
const char* Sec_CheckSignonState(CSecBitReader& reader)
{
	reader.SkipBits(SEC_SIGNONSTATE_STATE_BITS + 2 * SEC_SIGNONSTATE_FIELD_BITS);

	if (!Sec_SkipSignonStateBlock(reader, SEC_SIGNONSTATE_MAX_ID_BYTES))
		return "player id block outside 0..1280 bytes";

	if (!Sec_SkipSignonStateBlock(reader, SEC_SIGNONSTATE_MAX_NAME_BYTES))
		return "map name of more than 32 characters";

	if (!Sec_SkipSignonStateBlock(reader, SEC_SIGNONSTATE_MAX_NAME_BYTES))
		return "game mode name of more than 32 characters";

	reader.SkipBits(SEC_SIGNONSTATE_FLAG_BITS);
	reader.SkipString();
	reader.SkipBits(SEC_SIGNONSTATE_FIELD_BITS);
	reader.SkipString();
	reader.SkipBits(SEC_SIGNONSTATE_FIELD_BITS);
	return nullptr;
}

//-----------------------------------------------------------------------------
// The client.dll game tables and the entry counts the stock server creates
// them with (server_local.dll+0x1469D0). The client indexes fixed arrays by
// entry index for some of them (MinimapMaterials: 256 entries).
//-----------------------------------------------------------------------------
struct SecStringTableCap_t
{
	const char* m_pszName;
	int m_nMaxEntries;
};

static const SecStringTableCap_t s_StringTableCaps[] =
{
	{ "ExtraParticleFilesTable", 1024 },
	{ "ParticleEffectNames", 1024 },
	{ "ImpactEffectTableNames", 256 },
	{ "EffectDispatch", 1024 },
	{ "VguiScreen", 256 },
	{ "Materials", 1024 },
	{ "InfoPanel", 128 },
	{ "Scenes", 0x2000 },
	{ "Movies", 16 },
	{ "MinimapMaterials", 256 },
	{ "GameRulesCreation", 1 },
};

//-----------------------------------------------------------------------------
// Purpose: stock entry count of a game table, -1 when not capped
//-----------------------------------------------------------------------------
int Sec_StringTableEntryCap(const char* const pszName)
{
	for (const SecStringTableCap_t& cap : s_StringTableCaps)
	{
		if (strcmp(cap.m_pszName, pszName) == 0)
			return cap.m_nMaxEntries;
	}

	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: checks a received SVC_CreateStringTable
// Output : nullptr when it may run, else the reason
//-----------------------------------------------------------------------------
const char* Sec_CheckCreateStringTable(const SecCreateStringTable_t& msg)
{
	// CreateStringTable raises a fatal Sys_Error for a second table of one
	// name and for the 33rd table (process exit).
	if (msg.m_bNameExists)
		return "table name exists already";

	if (msg.m_nTableCount >= SEC_STRINGTABLE_MAX_TABLES)
		return "too many tables";

	if (msg.m_nMaxEntries <= 0)
		return "no entries allowed";

	if (msg.m_nNumEntries < 0 || msg.m_nNumEntries > msg.m_nMaxEntries)
		return "entry count above the table maximum";

	const int nCap = Sec_StringTableEntryCap(msg.m_pszName);
	if (nCap >= 0 && msg.m_nMaxEntries > nCap)
		return "maximum entries above the stock value of this table";

	if (!msg.m_bCompressed)
		return nullptr;

	// The engine reads the compressed bytes from the message without a
	// bound and allocates '(uncompressed + 3) & ~3' in 32 bits.
	if (msg.m_nPayloadBits < SEC_STRINGTABLE_COMPRESSED_HEADER_BITS)
		return "compressed payload shorter than its size fields";

	const uint32 nMaxCompressed = static_cast<uint32>(msg.m_nPayloadBits - SEC_STRINGTABLE_COMPRESSED_HEADER_BITS) / SEC_BITS_PER_BYTE;
	if (msg.m_nCompressedSize > nMaxCompressed)
		return "compressed size beyond the payload";

	if (msg.m_nUncompressedSize > SEC_STRINGTABLE_MAX_UNCOMPRESSED_BYTES)
		return "uncompressed size above the limit";

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: pre-reads a string table update (CNetworkStringTable::ParseUpdate,
//          engine.dll+0x228370)
// Output : nullptr when well formed, else the reason
//-----------------------------------------------------------------------------
const char* Sec_CheckStringTableUpdate(CSecBitReader& reader, const SecStringTableInfo_t& table, const int nEntries)
{
	if (nEntries < 0 || nEntries > table.m_nMaxEntries)
		return "entry count above the table maximum";

	const bool bDictionary = reader.ReadBit();

	int nLastEntry = -1;
	int nLastDictionaryEntry = -1;
	int nHistory = 0;

	for (int i = 0; i < nEntries; i++)
	{
		int nEntry = nLastEntry + 1;
		if (!reader.ReadBit())
			nEntry = static_cast<int>(reader.ReadUBits(table.m_nEntryBits));

		if (nEntry < 0 || nEntry >= table.m_nMaxEntries)
			return "entry index outside the table";

		nLastEntry = nEntry;

		if (reader.ReadBit()) // has a string
		{
			if (bDictionary && reader.ReadBit()) // from the dictionary
			{
				int nDictionaryEntry = nLastDictionaryEntry + 1;
				if (!reader.ReadBit())
					nDictionaryEntry = static_cast<int>(reader.ReadUBits(table.m_nDictionaryBits));

				nLastDictionaryEntry = nDictionaryEntry;
			}
			else if (reader.ReadBit()) // substring of a history entry
			{
				const int nIndex = static_cast<int>(reader.ReadUBits(SEC_STRINGTABLE_SUBSTRING_INDEX_BITS));
				reader.ReadUBits(SEC_STRINGTABLE_SUBSTRING_LENGTH_BITS);

				if (nIndex >= nHistory)
					return "substring of a history entry that does not exist";

				reader.SkipString();
			}
			else
			{
				reader.SkipString();
			}
		}

		if (reader.ReadBit()) // has user data
		{
			if (table.m_bFixedUserData)
			{
				reader.SkipBits(static_cast<size_t>(table.m_nUserDataSizeBits));
			}
			else
			{
				// 14 bits: at most 16383 bytes, within the engine's 16 KB
				// buffer, so its 'message too large' fatal Error cannot fire.
				const uint32 nBytes = reader.ReadUBits(SEC_STRINGTABLE_USERDATA_LENGTH_BITS);
				reader.SkipBits(static_cast<size_t>(nBytes) * SEC_BITS_PER_BYTE);
			}
		}

		if (reader.IsOverflowed())
			return "update reads past the end of the message";

		nHistory = std::min(nHistory + 1, SEC_STRINGTABLE_HISTORY_SIZE);
	}

	return nullptr;
}
