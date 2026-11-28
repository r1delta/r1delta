//=============================================================================//
//
// Purpose: Wire format of custom Titan insignias (see titan_insignia_wire.h).
//          Engine-free; compiled into the game library and the tests.
//
//=============================================================================//
#include "game/shared/titan_insignia_wire.h"

#include <charconv>
#include <cstdio>
#include <vector>
#include "zstd/zstd.h"

namespace TitanInsignia::Wire {
namespace {

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr int kZstdLevel = 19;
constexpr int kBase64Bits = 6;
constexpr int kHexBase = 16;
constexpr int kLowerCaseOffset = 26;
constexpr int kDigitOffset = 52;
constexpr int kDashValue = 62;
constexpr int kUnderscoreValue = 63;

static int AlphabetIndex(const char c)
{
	if (c >= 'A' && c <= 'Z')
		return c - 'A';
	if (c >= 'a' && c <= 'z')
		return c - 'a' + kLowerCaseOffset;
	if (c >= '0' && c <= '9')
		return c - '0' + kDigitOffset;
	if (c == '-')
		return kDashValue;
	if (c == '_')
		return kUnderscoreValue;

	return -1;
}

static std::string EncodeBase64Url(const std::vector<uint8>& input)
{
	std::string svOut;
	svOut.reserve((input.size() * 4 + 2) / 3);

	size_t i = 0;
	for (; i + 3 <= input.size(); i += 3)
	{
		const uint32 nTriple = (static_cast<uint32>(input[i]) << 16) | (static_cast<uint32>(input[i + 1]) << 8) | input[i + 2];
		svOut.push_back(kAlphabet[(nTriple >> 18) & 63]);
		svOut.push_back(kAlphabet[(nTriple >> 12) & 63]);
		svOut.push_back(kAlphabet[(nTriple >> 6) & 63]);
		svOut.push_back(kAlphabet[nTriple & 63]);
	}

	const size_t nRest = input.size() - i;
	if (nRest)
	{
		const uint32 nTriple = (static_cast<uint32>(input[i]) << 16) | (nRest == 2 ? static_cast<uint32>(input[i + 1]) << 8 : 0);
		svOut.push_back(kAlphabet[(nTriple >> 18) & 63]);
		svOut.push_back(kAlphabet[(nTriple >> 12) & 63]);

		if (nRest == 2)
			svOut.push_back(kAlphabet[(nTriple >> 6) & 63]);
	}

	return svOut;
}

static bool DecodeBase64Url(const std::string_view svInput, std::vector<uint8>& out)
{
	if (svInput.size() % 4 == 1)
		return false;

	out.clear();
	out.reserve(svInput.size() * 3 / 4);

	uint32 nBuffer = 0;
	int nBits = 0;

	for (const char c : svInput)
	{
		const int nValue = AlphabetIndex(c);

		if (nValue < 0)
			return false;

		nBuffer = (nBuffer << kBase64Bits) | static_cast<uint32>(nValue);
		nBits += kBase64Bits;

		if (nBits >= 8)
		{
			nBits -= 8;
			out.push_back(static_cast<uint8>(nBuffer >> nBits));
			nBuffer &= (1u << nBits) - 1;
		}
	}

	// Unused trailing bits must be zero, so every byte string has exactly one encoding.
	return nBuffer == 0;
}

}

std::string FormatMarker(const Marker& marker)
{
	char szText[64];

	if (marker.svId.empty())
		snprintf(szText, sizeof(szText), "%016llx", static_cast<unsigned long long>(marker.nInstance));
	else
		snprintf(szText, sizeof(szText), "%016llx:%s", static_cast<unsigned long long>(marker.nInstance), marker.svId.c_str());

	return szText;
}

bool ParseMarker(const std::string_view svText, Marker& marker)
{
	if (svText.size() < kInstanceChars)
		return false;

	uint64 nInstance = 0;
	const auto [pEnd, error] = std::from_chars(svText.data(), svText.data() + kInstanceChars, nInstance, kHexBase);

	if (error != std::errc() || pEnd != svText.data() + kInstanceChars)
		return false;

	const std::string_view svRest = svText.substr(kInstanceChars);
	std::string svId;

	if (!svRest.empty())
	{
		if (svRest.front() != ':' || !IsValidId(svRest.substr(1)))
			return false;

		svId.assign(svRest.substr(1));
	}

	marker.nInstance = nInstance;
	marker.svId = std::move(svId);
	return true;
}

bool Pack(const TopMip& mip, std::string& svPacked)
{
	if (mip.size() != kTopMipBytes)
		return false;

	std::vector<uint8> compressed(ZSTD_compressBound(mip.size()));
	const size_t nSize = ZSTD_compress(compressed.data(), compressed.size(), mip.data(), mip.size(), kZstdLevel);

	if (ZSTD_isError(nSize))
		return false;

	compressed.resize(nSize);
	svPacked = EncodeBase64Url(compressed);
	return svPacked.size() <= kMaxPackedChars;
}

bool Unpack(const std::string_view svPacked, TopMip& mip)
{
	if (svPacked.empty() || svPacked.size() > kMaxPackedChars)
		return false;

	std::vector<uint8> compressed;

	if (!DecodeBase64Url(svPacked, compressed))
		return false;

	if (ZSTD_getFrameContentSize(compressed.data(), compressed.size()) != kTopMipBytes)
		return false;

	TopMip result(kTopMipBytes);
	const size_t nSize = ZSTD_decompress(result.data(), result.size(), compressed.data(), compressed.size());

	if (ZSTD_isError(nSize) || nSize != kTopMipBytes)
		return false;

	mip = std::move(result);
	return true;
}

}
