//=============================================================================//
//
// Purpose: SDK bounded LZSS decoding; shared by runtime and standalone behavioral tests.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/bounded_lzss.h"

// Items per command byte.
constexpr int LZSS_ITEMS_PER_COMMAND = 8;
// A back reference is two bytes: distance high 8 bits, then distance low 4
// bits and count minus one.
constexpr size_t LZSS_REFERENCE_SIZE = 2;
constexpr uint32 LZSS_COUNT_MASK = 0x0F;
constexpr int LZSS_DISTANCE_LOW_SHIFT = 4;

//-----------------------------------------------------------------------------
// Purpose: the header's actual size, 0 for anything that is not LZSS
//-----------------------------------------------------------------------------
uint32 Sec_LzssGetActualSize(const uint8* const pInput, const size_t nInputSize)
{
	if (!pInput || nInputSize < LZSS_HEADER_SIZE)
		return 0;

	uint32 nId;
	uint32 nActualSize;
	memcpy(&nId, pInput, sizeof(nId));
	memcpy(&nActualSize, pInput + sizeof(nId), sizeof(nActualSize));

	return nId == LZSS_ID ? nActualSize : 0;
}

//-----------------------------------------------------------------------------
// Purpose: decodes an LZSS stream with input, output and back-reference
//          bounds; 0 on failure, the decoded size otherwise
//-----------------------------------------------------------------------------
uint32 Sec_LzssDecode(const uint8* const pInput, const size_t nInputSize, uint8* const pOutput, const uint32 nOutputSize)
{
	const uint32 nActualSize = Sec_LzssGetActualSize(pInput, nInputSize);
	if (nActualSize == 0 || nActualSize > nOutputSize)
		return 0;

	size_t nIn = LZSS_HEADER_SIZE;
	uint32 nOut = 0;
	uint32 nCommand = 0;
	int nCommandItems = 0;

	for (;;)
	{
		if (nCommandItems == 0)
		{
			if (nIn >= nInputSize)
				return 0;

			nCommand = pInput[nIn++];
			nCommandItems = LZSS_ITEMS_PER_COMMAND;
		}

		nCommandItems--;
		const bool bReference = (nCommand & 1) != 0;
		nCommand >>= 1;

		if (!bReference)
		{
			if (nIn >= nInputSize || nOut + 1 > nOutputSize)
				return 0;

			pOutput[nOut++] = pInput[nIn++];
			continue;
		}

		if (nInputSize - nIn < LZSS_REFERENCE_SIZE || nIn >= nInputSize)
			return 0;

		const uint32 nHigh = pInput[nIn];
		const uint32 nLow = pInput[nIn + 1];
		nIn += LZSS_REFERENCE_SIZE;

		const uint32 nCount = (nLow & LZSS_COUNT_MASK) + 1;
		if (nCount == 1)
			break;

		const uint32 nDistance = ((nHigh << LZSS_DISTANCE_LOW_SHIFT) | (nLow >> LZSS_DISTANCE_LOW_SHIFT)) + 1;
		if (nDistance > nOut || nOut + nCount > nOutputSize)
			return 0;

		// Byte by byte: a reference may overlap the bytes it produces.
		const uint8* pSource = pOutput + nOut - nDistance;
		for (uint32 i = 0; i < nCount; i++)
			pOutput[nOut++] = *pSource++;
	}

	return nOut == nActualSize ? nOut : 0;
}
