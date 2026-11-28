//=============================================================================//
// Purpose: Server-side metadata of native Miles banks; no event/sample decoding.
//=============================================================================//
#ifndef MILES_BANK_H
#define MILES_BANK_H

#include "miles/sdk/miles.h"
#include "tier0/platform.h"
#include <span>
#include <string>
#include <vector>

// SDK catalog metadata for an authored bank event, independent of playback.
struct MilesEventInfo_t
{
	SoundId_t m_nSoundId;
	float m_flDuration;
	uint32 m_nTags;
	float m_flRadius;
};

// Native .mbnk_digest records. Copy bounded bytes into these records rather than
// viewing input memory as structs: addon spans need not be aligned.
struct MilesDigestHeader_t
{
	uint32 m_nMagic;
	uint32 m_nVersion;
	uint32 m_nEventCount;
	uint32 m_nMetadataCount;
	uint32 m_nIndexCount;
	uint32 m_nStringBytes;
};

static_assert(sizeof(MilesDigestHeader_t) == 24);
static_assert(offsetof(MilesDigestHeader_t, m_nMagic) == 0);
static_assert(offsetof(MilesDigestHeader_t, m_nVersion) == 4);
static_assert(offsetof(MilesDigestHeader_t, m_nEventCount) == 8);
static_assert(offsetof(MilesDigestHeader_t, m_nMetadataCount) == 12);
static_assert(offsetof(MilesDigestHeader_t, m_nIndexCount) == 16);
static_assert(offsetof(MilesDigestHeader_t, m_nStringBytes) == 20);

struct MilesDigestEventRecord_t
{
	uint32 m_nNameOffset;
	uint32 m_nFirstMetadata;
	uint32 m_nMetadataCount;
	float32 m_flRadius;
	float32 m_flDuration;
};

static_assert(sizeof(MilesDigestEventRecord_t) == 20);
static_assert(offsetof(MilesDigestEventRecord_t, m_nNameOffset) == 0);
static_assert(offsetof(MilesDigestEventRecord_t, m_nFirstMetadata) == 4);
static_assert(offsetof(MilesDigestEventRecord_t, m_nMetadataCount) == 8);
static_assert(offsetof(MilesDigestEventRecord_t, m_flRadius) == 12);
static_assert(offsetof(MilesDigestEventRecord_t, m_flDuration) == 16);

struct MilesDigestEvent_t
{
	MilesEventInfo_t m_Info;
	std::string m_Name;
};

bool MilesBank_ReadDigest(std::span<const uint8> bytes, const std::vector<std::string>& tags,
	std::vector<MilesDigestEvent_t>& events, std::string& error);

#endif // MILES_BANK_H
