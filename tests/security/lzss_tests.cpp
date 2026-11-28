//===========================================================================//
//
// Purpose: Tests of the bounded LZSS decoder (engine/sec_lzss.cpp): the
//          stream format of TFO's CLZSS::SafeUncompress and the two added
//          bounds (input end, back references before the output).
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "security/bounded_lzss.h"
#include "security_tests.h"
#include "lzss_encoder.h"

//-----------------------------------------------------------------------------
// Purpose: round trips of literal-only and repetitive data
//-----------------------------------------------------------------------------
static void Lzss_TestRoundTrip()
{
	std::vector<uint8> text(5000);
	for (size_t i = 0; i < text.size(); i++)
		text[i] = static_cast<uint8>("titanfall online "[i % 17]);

	const std::vector<uint8> stream = Test_LzssEncode(text);
	Check(stream.size() < text.size() / 2, "lzss: repetitive data compresses");

	std::vector<uint8> out(text.size());
	Check(Sec_LzssDecode(stream.data(), stream.size(), out.data(), static_cast<uint32>(out.size())) == text.size(), "lzss: round trip size");
	Check(out == text, "lzss: round trip bytes");

	// Unknown input length: same result.
	std::fill(out.begin(), out.end(), static_cast<uint8>(0));
	Check(Sec_LzssDecode(stream.data(), LZSS_INPUT_SIZE_UNKNOWN, out.data(), static_cast<uint32>(out.size())) == text.size(), "lzss: unknown input length decodes");

	std::vector<uint8> noise(777);
	uint32 nSeed = 12345;
	for (uint8& b : noise)
	{
		nSeed = nSeed * 1103515245 + 12345;
		b = static_cast<uint8>(nSeed >> 16);
	}
	const std::vector<uint8> noiseStream = Test_LzssEncode(noise);
	std::vector<uint8> noiseOut(noise.size());
	Check(Sec_LzssDecode(noiseStream.data(), noiseStream.size(), noiseOut.data(), static_cast<uint32>(noiseOut.size())) == noise.size() && noiseOut == noise,
		"lzss: literal-heavy round trip");
}

//-----------------------------------------------------------------------------
// Purpose: the results the stock decoder also gives
//-----------------------------------------------------------------------------
static void Lzss_TestStockRefusals()
{
	std::vector<uint8> data(100, static_cast<uint8>('x'));
	std::vector<uint8> stream = Test_LzssEncode(data);
	std::vector<uint8> out(200);

	Check(Sec_LzssDecode(stream.data(), stream.size(), out.data(), 99) == 0, "lzss: declared size above the output is refused");

	std::vector<uint8> badId = stream;
	badId[0] = 'X';
	Check(Sec_LzssDecode(badId.data(), badId.size(), out.data(), 200) == 0, "lzss: wrong id is refused");
	Check(Sec_LzssGetActualSize(badId.data(), badId.size()) == 0, "lzss: wrong id has no size");

	std::vector<uint8> badSize = stream;
	badSize[4] = 101; // declares 101, produces 100
	Check(Sec_LzssDecode(badSize.data(), badSize.size(), out.data(), 200) == 0, "lzss: produced size must equal the declared size");

	std::vector<uint8> zero = stream;
	memset(zero.data() + 4, 0, 4);
	Check(Sec_LzssDecode(zero.data(), zero.size(), out.data(), 200) == 0, "lzss: declared size 0 is refused");
}

//-----------------------------------------------------------------------------
// Purpose: the added bounds
//-----------------------------------------------------------------------------
static void Lzss_TestAddedBounds()
{
	std::vector<uint8> out(8192, static_cast<uint8>(0xEE));

	// First item a back reference 4096 bytes behind an empty output: the
	// stock decoder copies 16 bytes from before the output buffer.
	const uint8 backBeforeStart[] = { 'L', 'Z', 'S', 'S', 16, 0, 0, 0, 0x01, 0xFF, 0xFF, 0x00, 0x00 };
	Check(Sec_LzssDecode(backBeforeStart, sizeof(backBeforeStart), out.data(), 16) == 0, "lzss: reference before the output start is refused");
	Check(out[0] == 0xEE, "lzss: nothing written for a refused reference");

	// One literal, then a reference two bytes back (only one exists).
	const uint8 backPastOne[] = { 'L', 'Z', 'S', 'S', 3, 0, 0, 0, 0x02, 'a', 0x00, 0x11, 0x00, 0x00 };
	Check(Sec_LzssDecode(backPastOne, sizeof(backPastOne), out.data(), 3) == 0, "lzss: reference one byte too far is refused");

	// The same with distance 1 (overlapping run) is valid: 'a' then 2 x 'a'.
	const uint8 overlapRun[] = { 'L', 'Z', 'S', 'S', 3, 0, 0, 0, 0x06, 'a', 0x00, 0x01, 0x00, 0x00 };
	Check(Sec_LzssDecode(overlapRun, sizeof(overlapRun), out.data(), 3) == 3 && out[0] == 'a' && out[1] == 'a' && out[2] == 'a', "lzss: overlapping run decodes");

	// No end marker: the stock decoder keeps reading past the input.
	std::vector<uint8> data(64, static_cast<uint8>('q'));
	std::vector<uint8> stream = Test_LzssEncode(data);
	stream.resize(stream.size() - 2); // drop the end marker
	Check(Sec_LzssDecode(stream.data(), stream.size(), out.data(), 64) == 0, "lzss: stream without end marker is refused at the input end");

	// Truncated in the middle of a reference.
	std::vector<uint8> cut = Test_LzssEncode(data);
	cut.resize(LZSS_HEADER_SIZE + 3);
	Check(Sec_LzssDecode(cut.data(), cut.size(), out.data(), 64) == 0, "lzss: truncated reference is refused");

	// Shorter than the header.
	Check(Sec_LzssDecode(cut.data(), 7, out.data(), 64) == 0, "lzss: input shorter than the header is refused");
}

void Lzss_RunTests()
{
	Lzss_TestRoundTrip();
	Lzss_TestStockRefusals();
	Lzss_TestAddedBounds();
}
