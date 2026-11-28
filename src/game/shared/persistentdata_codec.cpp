//=============================================================================//
//
// Purpose: Packed persistent data wire codec ("_r1dp1": zstd + base64).
//          Engine-free; compiled into the game library and the tests.
//
//=============================================================================//
#include "game/shared/persistentdata_codec.h"

#include "tier0/platform.h"
#include <limits>
#include "zstd/zstd.h"

namespace PersistentDataCodec {
namespace {

constexpr uint32 Magic = 0x31445052; // RPD1
constexpr size_t HeaderSize = sizeof(uint32) * 2;
constexpr size_t MaxEntryCount = 4096 * 4;

void AppendU16(std::vector<uint8>& output, uint16 value)
{
	output.push_back(static_cast<uint8>(value));
	output.push_back(static_cast<uint8>(value >> 8));
}

void AppendU32(std::vector<uint8>& output, uint32 value)
{
	for (int shift = 0; shift < 32; shift += 8)
		output.push_back(static_cast<uint8>(value >> shift));
}

bool ReadU16(const std::vector<uint8>& input, size_t& offset, uint16& value)
{
	if (offset > input.size() || input.size() - offset < 2)
		return false;
	value = static_cast<uint16>(input[offset])
		| static_cast<uint16>(input[offset + 1] << 8);
	offset += 2;
	return true;
}

bool ReadU32(const std::vector<uint8>& input, size_t& offset, uint32& value)
{
	if (offset > input.size() || input.size() - offset < 4)
		return false;
	value = static_cast<uint32>(input[offset])
		| (static_cast<uint32>(input[offset + 1]) << 8)
		| (static_cast<uint32>(input[offset + 2]) << 16)
		| (static_cast<uint32>(input[offset + 3]) << 24);
	offset += 4;
	return true;
}

std::string Base64Encode(const std::vector<uint8>& input)
{
	static constexpr char alphabet[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string output;
	output.reserve(((input.size() + 2) / 3) * 4);
	for (size_t i = 0; i < input.size(); i += 3) {
		const uint32 a = input[i];
		const uint32 b = i + 1 < input.size() ? input[i + 1] : 0;
		const uint32 c = i + 2 < input.size() ? input[i + 2] : 0;
		const uint32 value = (a << 16) | (b << 8) | c;
		output.push_back(alphabet[(value >> 18) & 0x3F]);
		output.push_back(alphabet[(value >> 12) & 0x3F]);
		output.push_back(i + 1 < input.size() ? alphabet[(value >> 6) & 0x3F] : '=');
		output.push_back(i + 2 < input.size() ? alphabet[value & 0x3F] : '=');
	}
	return output;
}

int Base64Value(char value)
{
	if (value >= 'A' && value <= 'Z')
		return value - 'A';
	if (value >= 'a' && value <= 'z')
		return value - 'a' + 26;
	if (value >= '0' && value <= '9')
		return value - '0' + 52;
	if (value == '+')
		return 62;
	if (value == '/')
		return 63;
	return -1;
}

bool Base64Decode(std::string_view input, std::vector<uint8>& output)
{
	if (input.empty() || input.size() > MaxEncodedSize || input.size() % 4 != 0)
		return false;

	output.clear();
	output.reserve((input.size() / 4) * 3);
	for (size_t i = 0; i < input.size(); i += 4) {
		const int a = Base64Value(input[i]);
		const int b = Base64Value(input[i + 1]);
		const bool cPadding = input[i + 2] == '=';
		const bool dPadding = input[i + 3] == '=';
		const int c = cPadding ? 0 : Base64Value(input[i + 2]);
		const int d = dPadding ? 0 : Base64Value(input[i + 3]);
		const bool finalGroup = i + 4 == input.size();
		if (a < 0 || b < 0 || c < 0 || d < 0
			|| (cPadding && !dPadding)
			|| ((cPadding || dPadding) && !finalGroup))
			return false;

		const uint32 value = (static_cast<uint32>(a) << 18)
			| (static_cast<uint32>(b) << 12)
			| (static_cast<uint32>(c) << 6)
			| static_cast<uint32>(d);
		output.push_back(static_cast<uint8>(value >> 16));
		if (!cPadding)
			output.push_back(static_cast<uint8>(value >> 8));
		if (!dPadding)
			output.push_back(static_cast<uint8>(value));
	}
	return true;
}

}

bool Encode(const std::vector<Entry>& entries, std::string& encoded)
{
	if (entries.empty() || entries.size() > MaxEntryCount)
		return false;

	std::vector<uint8> raw;
	raw.reserve(256 * 1024);
	AppendU32(raw, Magic);
	AppendU32(raw, static_cast<uint32>(entries.size()));
	for (const Entry& entry : entries) {
		if (entry.key.empty() || entry.key.size() > MaxKeySize
			|| entry.value.size() > MaxValueSize
			|| entry.key.size() > std::numeric_limits<uint16>::max()
			|| entry.value.size() > std::numeric_limits<uint16>::max())
			return false;
		const size_t entrySize = 4 + entry.key.size() + entry.value.size();
		if (raw.size() > MaxRawSize || MaxRawSize - raw.size() < entrySize)
			return false;

		AppendU16(raw, static_cast<uint16>(entry.key.size()));
		AppendU16(raw, static_cast<uint16>(entry.value.size()));
		raw.insert(raw.end(), entry.key.begin(), entry.key.end());
		raw.insert(raw.end(), entry.value.begin(), entry.value.end());
	}

	std::vector<uint8> compressed(ZSTD_compressBound(raw.size()));
	const size_t compressedSize = ZSTD_compress(
		compressed.data(), compressed.size(), raw.data(), raw.size(), 3);
	if (ZSTD_isError(compressedSize))
		return false;
	compressed.resize(compressedSize);
	encoded = Base64Encode(compressed);
	return !encoded.empty() && encoded.size() <= MaxEncodedSize;
}

bool Decode(std::string_view encoded, std::vector<Entry>& entries)
{
	std::vector<uint8> compressed;
	if (!Base64Decode(encoded, compressed))
		return false;

	const unsigned long long frameSize = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
	if (frameSize == ZSTD_CONTENTSIZE_ERROR || frameSize == ZSTD_CONTENTSIZE_UNKNOWN
		|| frameSize < HeaderSize || frameSize > MaxRawSize)
		return false;

	std::vector<uint8> raw(static_cast<size_t>(frameSize));
	const size_t decompressedSize = ZSTD_decompress(raw.data(), raw.size(), compressed.data(), compressed.size());
	if (ZSTD_isError(decompressedSize) || decompressedSize != raw.size())
		return false;

	size_t offset = 0;
	uint32 magic = 0;
	uint32 entryCount = 0;
	if (!ReadU32(raw, offset, magic) || magic != Magic
		|| !ReadU32(raw, offset, entryCount) || !entryCount || entryCount > MaxEntryCount)
		return false;

	std::vector<Entry> decoded;
	decoded.reserve(entryCount);
	for (uint32 i = 0; i < entryCount; ++i) {
		uint16 keyLength = 0;
		uint16 valueLength = 0;
		if (!ReadU16(raw, offset, keyLength) || !ReadU16(raw, offset, valueLength)
			|| !keyLength || keyLength > MaxKeySize || valueLength > MaxValueSize
			|| offset > raw.size()
			|| raw.size() - offset < static_cast<size_t>(keyLength) + valueLength)
			return false;

		Entry entry;
		entry.key.assign(reinterpret_cast<const char*>(raw.data() + offset), keyLength);
		offset += keyLength;
		entry.value.assign(reinterpret_cast<const char*>(raw.data() + offset), valueLength);
		offset += valueLength;
		decoded.push_back(std::move(entry));
	}
	if (offset != raw.size())
		return false;
	entries = std::move(decoded);
	return true;
}

}
