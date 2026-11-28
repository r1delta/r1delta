//=============================================================================//
// Purpose: Native event identity and untrusted addon digest boundaries.
//=============================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "miles/miles_bank.h"

static void MilesBankTest_Put32(std::vector<uint8>& bytes, const size_t at, const uint32 value)
{
	for (size_t i = 0; i < 4; ++i) bytes[at + i] = static_cast<uint8>(value >> (8 * i));
}

static std::vector<uint8> MilesBankTest_Digest()
{
	// One event, one metadata tag and one uint16 metadata index. Offsets are
	// relative to the final string table, not to the containing file.
	std::vector<uint8> bytes(66, 0);
	MilesBankTest_Put32(bytes, 0, 0x524D4446);
	MilesBankTest_Put32(bytes, 4, 0x10000);
	MilesBankTest_Put32(bytes, 8, 1);
	MilesBankTest_Put32(bytes, 12, 1);
	MilesBankTest_Put32(bytes, 16, 1);
	MilesBankTest_Put32(bytes, 20, 16);
	MilesBankTest_Put32(bytes, 32, 1);          // event metadata count
	MilesBankTest_Put32(bytes, 36, 0x42000000); // radius 32
	MilesBankTest_Put32(bytes, 40, 0x3FA00000); // duration 1.25
	MilesBankTest_Put32(bytes, 44, 9);          // metadata tag's string offset
	memcpy(bytes.data() + 50, "UI.Alert\0mobile", 16);
	return bytes;
}

void MilesBank_RunTests()
{
	Check(SoundId_GenerateIdFromName("STOPNOW") == 0x5B78313A9858381Bull, "Sound IDs use native FNV-1");
	Check(SoundId_GenerateIdFromName("UI.Alert") == 0xF46D7A596C701564ull, "Sound IDs fold ASCII case and dots");
	Check(SoundId_GenerateIdFromName("ui_alert") == 0xF46D7A596C701564ull, "Sound IDs preserve normalized identity");
	Check(SoundId_GenerateIdFromName("ui/alert") == 0xD6977037AF2D4F34ull, "Sound IDs do not normalize slashes to underscores");
	Check(SoundId_GenerateIdFromName("") == 0xCBF29CE484222325ull, "Empty sound name retains the offset basis");
	Check(SoundId_GenerateIdFromName_Append(SoundId_GenerateIdFromName("UI."), "Alert")
		== 0xF46D7A596C701564ull, "Appending a sound suffix preserves native normalization");

	const std::vector<std::string> tags{"other", "mobile"};
	std::vector<MilesDigestEvent_t> events;
	std::string error;
	const std::vector<uint8> valid = MilesBankTest_Digest();
	const bool parsed = MilesBank_ReadDigest(valid, tags, events, error);
	Check(parsed && events.size() == 1 && events[0].m_Name == "UI.Alert"
		&& events[0].m_Info.m_nSoundId == 0xF46D7A596C701564ull
		&& events[0].m_Info.m_nTags == 2 && events[0].m_Info.m_flRadius == 32.0f
		&& events[0].m_Info.m_flDuration == 1.25f, "Miles digest preserves native event metadata");

	// Supply the same native records at a deliberately unaligned span boundary.
	std::vector<uint8> unaligned(valid.size() + 1);
	memcpy(unaligned.data() + 1, valid.data(), valid.size());
	std::vector<MilesDigestEvent_t> unalignedEvents;
	const bool parsedUnaligned = MilesBank_ReadDigest(
		std::span<const uint8>(unaligned.data() + 1, valid.size()), tags, unalignedEvents, error);
	Check(parsedUnaligned && unalignedEvents.size() == 1 && unalignedEvents[0].m_Name == "UI.Alert"
		&& unalignedEvents[0].m_Info.m_nSoundId == 0xF46D7A596C701564ull
		&& unalignedEvents[0].m_Info.m_nTags == 2 && unalignedEvents[0].m_Info.m_flRadius == 32.0f
		&& unalignedEvents[0].m_Info.m_flDuration == 1.25f,
		"Miles digest accepts unaligned native records without changing metadata");

	const auto Reject = [&](const std::vector<uint8>& bytes, const char* name)
	{
		Check(!MilesBank_ReadDigest(bytes, tags, events, error), name);
		Check(events.size() == 1 && events[0].m_Name == "UI.Alert", "Miles rejected digest leaves the published candidate unchanged");
	};
	for (size_t size = 0; size < valid.size(); ++size)
		Reject(std::vector<uint8>(valid.begin(), valid.begin() + size), "Miles rejects every truncated digest prefix");

	auto bytes = valid;
	MilesBankTest_Put32(bytes, 8, UINT32_MAX);
	Reject(bytes, "Miles rejects overflowing event-table dimensions before allocation");
	bytes = valid;
	MilesBankTest_Put32(bytes, 24, 16);
	Reject(bytes, "Miles rejects event string offset at end of table");
	bytes = valid;
	bytes.back() = 'x';
	Reject(bytes, "Miles rejects unterminated metadata strings");
	bytes = valid;
	MilesBankTest_Put32(bytes, 28, UINT32_MAX);
	Reject(bytes, "Miles rejects overflowing event metadata range");
	bytes = valid;
	bytes[48] = 1;
	Reject(bytes, "Miles rejects out-of-range metadata indices");
	bytes = valid;
	MilesBankTest_Put32(bytes, 40, 0x7FC00000);
	Reject(bytes, "Miles rejects non-finite event durations");
	bytes = valid;
	bytes.push_back(0);
	Reject(bytes, "Miles rejects undeclared trailing data");
}
