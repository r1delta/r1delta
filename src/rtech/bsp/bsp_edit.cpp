#include "rtech/bsp/bsp_edit.h"

#include <cstring>

namespace rtech::bsp {

constexpr uint32 R2BSP_LUMP_COUNT = 128;
constexpr uint32 R2BSP_LUMP_GAME = 0x23;
constexpr size_t R2BSP_LUMP_RECORDS_OFFSET = offsetof(rtech::bsp::HeaderDisk, lumps);
constexpr size_t R2BSP_GAME_LUMP_RECORD_SIZE = sizeof(rtech::bsp::GameLumpHeaderDisk);
constexpr size_t R2BSP_GAME_LUMP_OFFSET_FIELD = offsetof(rtech::bsp::GameLumpHeaderDisk, offset);

//-----------------------------------------------------------------------------
// Purpose: rebuilds a BSP with some lumps replaced; lumps are laid out in
//          index order, 4-byte aligned, and the game lump's absolute
//          sub-lump offsets follow it
//-----------------------------------------------------------------------------
bool ReplaceLumps(const std::vector<uint8>& vecInput, const LumpReplacements& replacements, std::vector<uint8>& vecOutput)
{
	if (vecInput.size() < sizeof(HeaderDisk))
		return false;

	std::array<rtech::bsp::LumpHeaderDisk, R2BSP_LUMP_COUNT> oldLumps;
	std::array<rtech::bsp::LumpHeaderDisk, R2BSP_LUMP_COUNT> newLumps = {};
	for (uint32 i = 0; i < R2BSP_LUMP_COUNT; ++i)
	{
		memcpy(&oldLumps[i], vecInput.data() + R2BSP_LUMP_RECORDS_OFFSET + i * sizeof(rtech::bsp::LumpHeaderDisk), sizeof(rtech::bsp::LumpHeaderDisk));
		if (oldLumps[i].offset > vecInput.size() || oldLumps[i].length > vecInput.size() - oldLumps[i].offset)
			return false;
	}

	vecOutput.assign(vecInput.begin(), vecInput.begin() + sizeof(HeaderDisk));
	for (uint32 i = 0; i < R2BSP_LUMP_COUNT; ++i)
	{
		const rtech::bsp::LumpHeaderDisk& old = oldLumps[i];
		const std::vector<uint8>* const pReplacement = replacements[i];
		if (!pReplacement && !old.offset && !old.length)
			continue;

		while (vecOutput.size() & 3)
			vecOutput.push_back(0);

		const uint64 nLength = pReplacement ? pReplacement->size() : old.length;
		if (vecOutput.size() + nLength > UINT32_MAX)
			return false;

		rtech::bsp::LumpHeaderDisk& lump = newLumps[i];
		lump.offset = static_cast<uint32>(vecOutput.size());
		lump.length = static_cast<uint32>(nLength);
		lump.version = old.version;
		lump.fourCC = old.fourCC;

		if (pReplacement)
			vecOutput.insert(vecOutput.end(), pReplacement->begin(), pReplacement->end());
		else
			vecOutput.insert(vecOutput.end(), vecInput.begin() + old.offset, vecInput.begin() + old.offset + old.length);
	}

	for (uint32 i = 0; i < R2BSP_LUMP_COUNT; ++i)
		memcpy(vecOutput.data() + R2BSP_LUMP_RECORDS_OFFSET + i * sizeof(rtech::bsp::LumpHeaderDisk), &newLumps[i], sizeof(rtech::bsp::LumpHeaderDisk));

	// The game lump's sub-lump records hold absolute file offsets.
	const rtech::bsp::LumpHeaderDisk& oldGame = oldLumps[R2BSP_LUMP_GAME];
	const rtech::bsp::LumpHeaderDisk& newGame = newLumps[R2BSP_LUMP_GAME];
	if (oldGame.length && newGame.length && oldGame.offset != newGame.offset)
	{
		if (newGame.length < sizeof(uint32))
			return false;

		uint32 nCount;
		memcpy(&nCount, vecOutput.data() + newGame.offset, sizeof(nCount));
		if (nCount > (newGame.length - sizeof(uint32)) / R2BSP_GAME_LUMP_RECORD_SIZE)
			return false;

		const int64 nDelta = static_cast<int64>(newGame.offset) - oldGame.offset;
		for (uint32 i = 0; i < nCount; ++i)
		{
			const size_t nField = newGame.offset + sizeof(uint32) + R2BSP_GAME_LUMP_RECORD_SIZE * i + R2BSP_GAME_LUMP_OFFSET_FIELD;
			uint32 nOld;
			memcpy(&nOld, vecOutput.data() + nField, sizeof(nOld));
			const int64 nRebased = static_cast<int64>(nOld) + nDelta;
			if (nRebased < 0 || nRebased > UINT32_MAX)
				return false;
			const uint32 nNew = static_cast<uint32>(nRebased);
			memcpy(vecOutput.data() + nField, &nNew, sizeof(nNew));
		}
	}
	return true;
}

bool IndexPakfile(const std::vector<uint8>& vecBsp, PakfileIndex& index, const NormalizePakfilePath normalizePath)
{
	constexpr uint32 nLumpPakfile = 0x28;
	constexpr uint32 nEndSignature = 0x06054B50;
	constexpr uint32 nCentralSignature = 0x02014B50;
	constexpr uint32 nLocalSignature = 0x04034B50;
	constexpr size_t nEndSize = 22;
	constexpr size_t nMaxComment = 0xFFFF;
	constexpr size_t nCentralSize = 46;
	constexpr size_t nLocalSize = 30;

	index.clear();
	if (vecBsp.size() < sizeof(HeaderDisk))
		return false;

	rtech::bsp::LumpHeaderDisk lump;
	memcpy(&lump, vecBsp.data() + R2BSP_LUMP_RECORDS_OFFSET + nLumpPakfile * sizeof(rtech::bsp::LumpHeaderDisk), sizeof(lump));
	if (!lump.length)
		return true;
	if (lump.offset > vecBsp.size() || lump.length > vecBsp.size() - lump.offset || lump.length < nEndSize)
		return false;

	const uint8* const pZip = vecBsp.data() + lump.offset;
	const size_t nZip = lump.length;
	const auto u16 = [pZip](const size_t nAt) { uint16 n; memcpy(&n, pZip + nAt, sizeof(n)); return n; };
	const auto u32 = [pZip](const size_t nAt) { uint32 n; memcpy(&n, pZip + nAt, sizeof(n)); return n; };

	size_t nEnd = SIZE_MAX;
	const size_t nLowest = nZip > nEndSize + nMaxComment ? nZip - nEndSize - nMaxComment : 0;
	for (size_t i = nZip - nEndSize + 1; i-- > nLowest;)
	{
		if (u32(i) == nEndSignature)
		{
			nEnd = i;
			break;
		}
	}
	if (nEnd == SIZE_MAX)
		return false;

	const uint16 nEntries = u16(nEnd + 10);
	size_t nAt = u32(nEnd + 16);
	for (uint16 i = 0; i < nEntries; ++i)
	{
		if (nAt + nCentralSize > nZip || u32(nAt) != nCentralSignature)
			return false;

		const uint16 nMethod = u16(nAt + 10);
		const uint32 nCompressed = u32(nAt + 20);
		const uint32 nSize = u32(nAt + 24);
		const uint16 nNameLength = u16(nAt + 28);
		const uint16 nExtraLength = u16(nAt + 30);
		const uint16 nCommentLength = u16(nAt + 32);
		const uint32 nLocal = u32(nAt + 42);
		if (nAt + nCentralSize + nNameLength > nZip || nMethod != 0 || nCompressed != nSize
			|| static_cast<uint64>(nLocal) + nLocalSize > nZip || u32(nLocal) != nLocalSignature)
			return false;

		const size_t nData = static_cast<size_t>(nLocal) + nLocalSize + u16(nLocal + 26) + u16(nLocal + 28);
		if (static_cast<uint64>(nData) + nSize > nZip)
			return false;

		std::string svPath;
		if (normalizePath(std::string_view(reinterpret_cast<const char*>(pZip) + nAt + nCentralSize, nNameLength), svPath))
			index[svPath] = { lump.offset + nData, nSize };

		nAt += nCentralSize + nNameLength + nExtraLength + nCommentLength;
	}
	return true;
}

} // namespace rtech::bsp
