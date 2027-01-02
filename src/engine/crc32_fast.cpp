//=============================================================================//
//
// Purpose: Accelerated implementation of the engine's CRC32 update function.
//
// engine.dll+0x2770A0 is the shared reflected CRC32 (IEEE polynomial) update
// helper used for the BSP map CRC and the client.dll CRC. The stock version
// consumes 8 bytes per iteration through four table lookups per dword; this
// replacement keeps the same state/return semantics and uses slicing-by-16.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/hooks.h"
#include "tier1/checksum_crc.h"

#include <array>
#include <cstring>

namespace Crc32FastDetail
{
	constexpr uint32 CRC32_POLYNOMIAL = 0xEDB88320u;
	constexpr size_t CRC32_SLICING_TABLES = 16;
	constexpr size_t CRC32_TABLE_SIZE = 256;

	using CrcTable = std::array<uint32, CRC32_TABLE_SIZE>;
	using CrcTables = std::array<CrcTable, CRC32_SLICING_TABLES>;

	constexpr CrcTables BuildTables()
	{
		CrcTables tables{};
		for (size_t i = 0; i < CRC32_TABLE_SIZE; ++i)
		{
			uint32 value = static_cast<uint32>(i);
			for (int bit = 0; bit < 8; ++bit)
				value = (value & 1u) ? ((value >> 1) ^ CRC32_POLYNOMIAL) : (value >> 1);
			tables[0][i] = value;
		}

		for (size_t table = 1; table < CRC32_SLICING_TABLES; ++table)
		{
			for (size_t i = 0; i < CRC32_TABLE_SIZE; ++i)
			{
				const uint32 previous = tables[table - 1][i];
				tables[table][i] = (previous >> 8) ^ tables[0][previous & 0xFFu];
			}
		}
		return tables;
	}

	constexpr CrcTables s_Tables = BuildTables();

	inline uint32 Update(uint32 crc, const uint8* pData, int64 nLength)
	{
		if (nLength <= 0)
			return crc;

		const uint8* p = pData;
		int64 remaining = nLength;

		while (remaining >= 16)
		{
			uint32 word = 0;
			std::memcpy(&word, p, sizeof(word));
			const uint32 c = crc ^ word;
			crc = s_Tables[15][c & 0xFFu]
				^ s_Tables[14][(c >> 8) & 0xFFu]
				^ s_Tables[13][(c >> 16) & 0xFFu]
				^ s_Tables[12][(c >> 24) & 0xFFu]
				^ s_Tables[11][p[4]]
				^ s_Tables[10][p[5]]
				^ s_Tables[9][p[6]]
				^ s_Tables[8][p[7]]
				^ s_Tables[7][p[8]]
				^ s_Tables[6][p[9]]
				^ s_Tables[5][p[10]]
				^ s_Tables[4][p[11]]
				^ s_Tables[3][p[12]]
				^ s_Tables[2][p[13]]
				^ s_Tables[1][p[14]]
				^ s_Tables[0][p[15]];
			p += 16;
			remaining -= 16;
		}

		while (remaining-- > 0)
			crc = (crc >> 8) ^ s_Tables[0][(crc ^ *p++) & 0xFFu];

		return crc;
	}
}

void CRC32_Init(CRC32_t* const crc)
{
	*crc = ~CRC32_t{0};
}

void CRC32_ProcessBuffer(CRC32_t* const crc, const void* const data, const int length)
{
	*crc = Crc32FastDetail::Update(*crc, static_cast<const uint8*>(data), length);
}

void CRC32_Final(CRC32_t* const crc)
{
	*crc = ~*crc;
}

DECLARE_HOOK(Engine_Crc32_ProcessBuffer,
	"engine.dll + 0x2770A0 : 48 89 5C 24 08 48 89 7C 24 10 8B 01 48 8D 3D ?? ?? ?? ?? 4D 8B D8 4C 8B D2 48 8B D9",
	[](auto& /*hook*/, uint32* pCrc, const uint8* pData, int64 nLength) -> int64
{
	const uint32 updated = Crc32FastDetail::Update(*pCrc, pData, nLength);
	*pCrc = updated;
	return updated;
});
