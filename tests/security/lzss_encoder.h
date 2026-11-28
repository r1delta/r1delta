//===========================================================================//
//
// Purpose: Small greedy LZSS encoder producing the stream format TFO's
//          CLZSS::SafeUncompress reads, for building test input.
//
//===========================================================================//
#ifndef LZSS_ENCODER_H
#define LZSS_ENCODER_H

#include "tier0/platform.h"

inline std::vector<uint8> Test_LzssEncode(const std::vector<uint8>& input)
{
	constexpr size_t kMaxDistance = 4096;
	constexpr size_t kMinMatch = 3;
	constexpr size_t kMaxMatch = 16;

	std::vector<uint8> out = { 'L', 'Z', 'S', 'S' };
	const uint32 nSize = static_cast<uint32>(input.size());
	out.insert(out.end(), reinterpret_cast<const uint8*>(&nSize), reinterpret_cast<const uint8*>(&nSize) + sizeof(nSize));

	size_t nCommandPos = 0;
	int nItems = 8;
	size_t nPos = 0;

	auto beginItem = [&](bool bReference)
	{
		if (nItems == 8)
		{
			nCommandPos = out.size();
			out.push_back(0);
			nItems = 0;
		}
		if (bReference)
			out[nCommandPos] |= static_cast<uint8>(1 << nItems);
		nItems++;
	};

	while (nPos < input.size())
	{
		size_t nBestLength = 0;
		size_t nBestDistance = 0;
		const size_t nStart = nPos > kMaxDistance ? nPos - kMaxDistance : 0;

		for (size_t nCandidate = nStart; nCandidate < nPos; nCandidate++)
		{
			size_t nLength = 0;
			while (nLength < kMaxMatch && nPos + nLength < input.size() && input[nCandidate + nLength] == input[nPos + nLength])
				nLength++;

			if (nLength > nBestLength)
			{
				nBestLength = nLength;
				nBestDistance = nPos - nCandidate;
			}
		}

		if (nBestLength >= kMinMatch)
		{
			beginItem(true);
			const size_t nCode = nBestDistance - 1;
			out.push_back(static_cast<uint8>(nCode >> 4));
			out.push_back(static_cast<uint8>(((nCode & 0xF) << 4) | (nBestLength - 1)));
			nPos += nBestLength;
		}
		else
		{
			beginItem(false);
			out.push_back(input[nPos++]);
		}
	}

	beginItem(true);
	out.push_back(0);
	out.push_back(0);
	return out;
}

#endif // LZSS_ENCODER_H
