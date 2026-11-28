//=============================================================================//
//
// Purpose: Engine-free tests of custom Titan insignias: image fitting and
//          DXT5 encoding, ids, the VTF and the wire packing.
//
//=============================================================================//
#include "game_tests.h"
#include "tier0/platform.h"
#include "game/shared/titan_insignia_image.h"
#include "game/shared/titan_insignia_wire.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

//-----------------------------------------------------------------------------
// Purpose: an uncompressed 24 bit BMP file of a gradient
//-----------------------------------------------------------------------------
std::vector<uint8> MakeBmp(const int nWidth, const int nHeight)
{
	const int nRowBytes = (nWidth * 3 + 3) & ~3;
	const uint32 nPixelBytes = static_cast<uint32>(nRowBytes * nHeight);
	std::vector<uint8> file(54 + nPixelBytes, 0);

	auto put32 = [&](const size_t nOffset, const uint32 nValue) { memcpy(file.data() + nOffset, &nValue, 4); };
	auto put16 = [&](const size_t nOffset, const uint16 nValue) { memcpy(file.data() + nOffset, &nValue, 2); };

	file[0] = 'B';
	file[1] = 'M';
	put32(2, static_cast<uint32>(file.size()));
	put32(10, 54);
	put32(14, 40);
	put32(18, static_cast<uint32>(nWidth));
	put32(22, static_cast<uint32>(nHeight));
	put16(26, 1);
	put16(28, 24);
	put32(34, nPixelBytes);

	for (int y = 0; y < nHeight; ++y)
	{
		for (int x = 0; x < nWidth; ++x)
		{
			uint8* const pPixel = file.data() + 54 + y * nRowBytes + x * 3;
			pPixel[0] = static_cast<uint8>(x * 255 / nWidth);
			pPixel[1] = static_cast<uint8>(y * 255 / nHeight);
			pPixel[2] = 200;
		}
	}

	return file;
}

void TestEncodeAndId()
{
	TitanInsignia::TopMip mip;
	std::string svError;

	Check(TitanInsignia::EncodeImageFile(MakeBmp(40, 20), mip, svError), "insignia: a BMP encodes");
	Check(mip.size() == TitanInsignia::kTopMipBytes, "insignia: the top mip is 128x128 DXT5");

	const std::string svId = TitanInsignia::ComputeId(mip);
	Check(TitanInsignia::IsValidId(svId), "insignia: the id is 32 lowercase hex digits");
	Check(TitanInsignia::ComputeId(mip) == svId, "insignia: the id is stable");
	Check(!TitanInsignia::IsValidId("ABCDEF0123456789ABCDEF0123456789"), "insignia: uppercase ids are refused");
	Check(!TitanInsignia::IsValidId("abc"), "insignia: short ids are refused");

	TitanInsignia::TopMip other;
	Check(TitanInsignia::EncodeImageFile(MakeBmp(20, 40), other, svError), "insignia: a second BMP encodes");
	Check(TitanInsignia::ComputeId(other) != svId, "insignia: different images have different ids");

	TitanInsignia::TopMip refused;
	Check(!TitanInsignia::EncodeImageFile(MakeBmp(600, 10), refused, svError), "insignia: an image above 512 pixels is refused");
	Check(svError.find("600x10") != std::string::npos, "insignia: the refusal names the size");

	const std::vector<uint8> garbage(64, 0x5A);
	Check(!TitanInsignia::EncodeImageFile(garbage, refused, svError), "insignia: garbage is refused");
	Check(!TitanInsignia::EncodeImageFile({}, refused, svError), "insignia: an empty file is refused");
}

void TestVtf()
{
	TitanInsignia::TopMip mip;
	std::string svError;
	TitanInsignia::EncodeImageFile(MakeBmp(64, 64), mip, svError);

	const std::vector<uint8> vtf = TitanInsignia::BuildVtf(mip);
	// Header, 16x16 DXT1 thumbnail, mips 8 (1x1) to 128 as DXT5 blocks.
	size_t nExpected = 0x60 + 8 * 16;
	for (int nSize = 1; nSize <= 128; nSize *= 2)
	{
		const size_t nBlocks = nSize < 4 ? 1 : static_cast<size_t>(nSize / 4);
		nExpected += nBlocks * nBlocks * 16;
	}

	Check(vtf.size() == nExpected, "insignia: the VTF has the thumbnail and all 8 mips");
	Check(vtf.size() > 4 && memcmp(vtf.data(), "VTF", 4) == 0, "insignia: the VTF has its signature");
	Check(vtf.size() >= TitanInsignia::kTopMipBytes
		&& memcmp(vtf.data() + vtf.size() - TitanInsignia::kTopMipBytes, mip.data(), mip.size()) == 0,
		"insignia: the top mip is the last image in the VTF");
	Check(TitanInsignia::BuildVtf(TitanInsignia::TopMip(16)).empty(), "insignia: a short mip builds no VTF");
	Check(TitanInsignia::BuildVtf(mip) == vtf, "insignia: the VTF is reproducible");
}

void TestWire()
{
	namespace Wire = TitanInsignia::Wire;

	TitanInsignia::TopMip mip;
	std::string svError;
	TitanInsignia::EncodeImageFile(MakeBmp(128, 128), mip, svError);

	std::string svPacked;
	Check(Wire::Pack(mip, svPacked), "insignia wire: packs");
	Check(svPacked.size() <= Wire::kMaxPackedChars, "insignia wire: the packed size is bounded");
	Check(svPacked.find_first_of(" \"+/=;") == std::string::npos, "insignia wire: the packed text needs no quoting");

	TitanInsignia::TopMip unpacked;
	Check(Wire::Unpack(svPacked, unpacked) && unpacked == mip, "insignia wire: round trip");
	Check(!Wire::Unpack("", unpacked), "insignia wire: empty text is refused");
	Check(!Wire::Unpack("AAAA", unpacked), "insignia wire: text that is no zstd frame is refused");

	std::string svCut = svPacked.substr(0, svPacked.size() / 2);
	Check(!Wire::Unpack(svCut, unpacked), "insignia wire: a cut frame is refused");
	Check(!Wire::Unpack(std::string(Wire::kMaxPackedChars + 1, 'A'), unpacked), "insignia wire: oversized text is refused");

	Wire::Marker marker;
	marker.nInstance = 0x0123456789ABCDEFull;
	Check(Wire::FormatMarker(marker) == "0123456789abcdef", "insignia wire: marker without id");

	marker.svId = TitanInsignia::ComputeId(mip);
	const std::string svMarker = Wire::FormatMarker(marker);
	Wire::Marker parsed;
	Check(Wire::ParseMarker(svMarker, parsed) && parsed.nInstance == marker.nInstance && parsed.svId == marker.svId,
		"insignia wire: marker round trip");
	Check(!Wire::ParseMarker("0123456789abcde", parsed), "insignia wire: short marker is refused");
	Check(!Wire::ParseMarker("0123456789abcdefg", parsed), "insignia wire: marker with junk is refused");
	Check(!Wire::ParseMarker("0123456789abcdef:xyz", parsed), "insignia wire: marker with a bad id is refused");
}

}

void TitanInsignia_RunTests()
{
	TestEncodeAndId();
	TestVtf();
	TestWire();
}
