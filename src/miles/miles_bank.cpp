//=============================================================================//
// Purpose: Native .mbnk_digest catalog format.
//=============================================================================//
#include "miles/miles_bank.h"
#include <cmath>
#include <cstring>

bool MilesBank_ReadDigest(const std::span<const uint8> bytes, const std::vector<std::string>& tags,
	std::vector<MilesDigestEvent_t>& events, std::string& error)
{
	const auto Fail = [&](const char* why) { error = why; return false; };
	if (bytes.size() < sizeof(MilesDigestHeader_t))
		return Fail("truncated digest header");

	MilesDigestHeader_t header;
	memcpy(&header, bytes.data(), sizeof(header));
	if (header.m_nMagic != 0x524D4446 || header.m_nVersion != 0x10000)
		return Fail("unsupported digest magic/version");
	if (tags.size() > 32)
		return Fail("metadata tags exceed the native 32-bit mask");

	const uint64 metadataOffset = sizeof(header)
		+ static_cast<uint64>(sizeof(MilesDigestEventRecord_t)) * header.m_nEventCount;
	const uint64 indexesOffset = metadataOffset + static_cast<uint64>(sizeof(uint32)) * header.m_nMetadataCount;
	const uint64 stringsOffset = indexesOffset + static_cast<uint64>(sizeof(uint16)) * header.m_nIndexCount;
	if (stringsOffset + header.m_nStringBytes != bytes.size())
		return Fail("digest size does not match its header");

	const char* const strings = reinterpret_cast<const char*>(bytes.data() + stringsOffset);
	const auto String = [&](const uint32 offset) -> const char*
	{
		return offset < header.m_nStringBytes
			&& memchr(strings + offset, 0, header.m_nStringBytes - offset) ? strings + offset : nullptr;
	};

	// The complete table extents are proven above using widened count arithmetic.
	// Bounded record copies preserve support for unaligned input spans.
	std::vector<uint32> masks(header.m_nMetadataCount, 0);
	for (uint32 i = 0; i < header.m_nMetadataCount; ++i)
	{
		uint32 offset;
		memcpy(&offset, bytes.data() + metadataOffset + static_cast<uint64>(sizeof(offset)) * i, sizeof(offset));
		const char* const name = String(offset);
		if (!name)
			return Fail("invalid metadata string offset");
		for (size_t j = 0; j < tags.size(); ++j)
		{
			if (tags[j] == name)
			{
				masks[i] = 1u << j;
				break;
			}
		}
	}

	std::vector<MilesDigestEvent_t> parsed;
	parsed.reserve(header.m_nEventCount);
	for (uint32 i = 0; i < header.m_nEventCount; ++i)
	{
		MilesDigestEventRecord_t record;
		memcpy(&record, bytes.data() + sizeof(header) + static_cast<uint64>(sizeof(record)) * i, sizeof(record));
		const char* const name = String(record.m_nNameOffset);
		if (!name || !*name
			|| static_cast<uint64>(record.m_nFirstMetadata) + record.m_nMetadataCount > header.m_nIndexCount)
			return Fail("invalid event name or metadata range");

		MilesDigestEvent_t event;
		event.m_Name = name;
		event.m_Info.m_nSoundId = SoundId_GenerateIdFromName(name);
		event.m_Info.m_nTags = 0;
		event.m_Info.m_flRadius = record.m_flRadius;
		event.m_Info.m_flDuration = record.m_flDuration;
		if (!std::isfinite(event.m_Info.m_flRadius) || !std::isfinite(event.m_Info.m_flDuration))
			return Fail("non-finite event radius/duration");

		for (uint32 j = 0; j < record.m_nMetadataCount; ++j)
		{
			uint16 index;
			memcpy(&index, bytes.data() + indexesOffset
				+ static_cast<uint64>(sizeof(index)) * (static_cast<uint64>(record.m_nFirstMetadata) + j), sizeof(index));
			if (index >= masks.size())
				return Fail("invalid event metadata index");
			event.m_Info.m_nTags |= masks[index];
		}
		parsed.push_back(std::move(event));
	}

	events = std::move(parsed);
	return true;
}
