//===========================================================================//
//
// Purpose: Tests of the addon picture conversion: texture size, VTF and VMT
//          output, and decoding an image file.
//
//===========================================================================//
#include "tier0/platform.h"

#include "core/stdafx.h"
#include "filesystem/addonimage_decode.h"
#include "filesystem/addonimage_vtf.h"
#include "filesystem_tests.h"

#include <cstring>

static uint32 Read16(const std::vector<uint8>& vecData, const size_t nOffset)
{
	return vecData[nOffset] | (static_cast<uint32>(vecData[nOffset + 1]) << 8);
}

static void TestTextureSize()
{
	uint32 nWidth;
	uint32 nHeight;

	AddonImage_GetTextureSize(256, 256, nWidth, nHeight);
	Check(nWidth == 256 && nHeight == 256, "power of two picture keeps its size");

	AddonImage_GetTextureSize(960, 362, nWidth, nHeight);
	Check(nWidth == 512 && nHeight == 256, "wide picture rounds down and is capped at 512");

	AddonImage_GetTextureSize(3, 1, nWidth, nHeight);
	Check(nWidth == 2 && nHeight == 1, "tiny picture");

	AddonImage_GetTextureSize(4000, 5000, nWidth, nHeight);
	Check(nWidth == ADDONIMAGE_MAX_DIMENSION && nHeight == ADDONIMAGE_MAX_DIMENSION, "huge picture is capped");
}

static void TestVtf()
{
	// 4x2: mips 4x2, 2x1, 1x1 of 4 bytes per pixel.
	std::vector<uint8> vecPixels(4 * 2 * 4);
	for (size_t i = 0; i < vecPixels.size(); ++i)
		vecPixels[i] = static_cast<uint8>(i * 7);

	std::vector<uint8> vecVtf;
	Check(AddonImage_BuildVtf(vecPixels.data(), 4, 2, vecVtf), "build a 4x2 VTF");
	Check(vecVtf.size() == 0x58 + (8 + 2 + 1) * 4, "VTF size holds the header and three mips");
	Check(memcmp(vecVtf.data(), "VTF\0", 4) == 0, "VTF signature");
	Check(vecVtf[4] == 7 && vecVtf[8] == 5, "VTF version 7.5");
	Check(Read16(vecVtf, 0x10) == 4 && Read16(vecVtf, 0x12) == 2, "VTF size fields");
	Check(vecVtf[0x38] == 3, "VTF mip count");
	Check(vecVtf[0x54] == 0x58 && vecVtf[0x50] == 0x30, "VTF image resource");

	// Smallest mip first. Channel 0: the 2x1 mip averages each 2x2 block (rounded), the 1x1 mip the two of them.
	const auto Pixel = [&](const size_t x, const size_t y) { return static_cast<uint32>(vecPixels[(y * 4 + x) * 4]); };
	const uint32 nLeft = (Pixel(0, 0) + Pixel(1, 0) + Pixel(0, 1) + Pixel(1, 1) + 2) / 4;
	const uint32 nRight = (Pixel(2, 0) + Pixel(3, 0) + Pixel(2, 1) + Pixel(3, 1) + 2) / 4;
	Check(vecVtf[0x58] == (nLeft * 2 + nRight * 2 + 2) / 4, "1x1 mip comes first and averages the picture");
	Check(vecVtf[0x58 + 4] == nLeft && vecVtf[0x58 + 8] == nRight, "2x1 mip follows");
	Check(memcmp(vecVtf.data() + 0x58 + 4 + 8, vecPixels.data(), vecPixels.size()) == 0, "full size mip comes last");

	Check(!AddonImage_BuildVtf(vecPixels.data(), 3, 2, vecVtf), "reject a side that is not a power of two");
	Check(vecVtf.empty(), "a rejected build leaves no output");
	Check(!AddonImage_BuildVtf(vecPixels.data(), 1024, 2, vecVtf), "reject a side above the maximum");
	Check(!AddonImage_BuildVtf(nullptr, 4, 2, vecVtf), "reject no pixels");
}

static void TestVmt()
{
	const std::string svVmt = AddonImage_BuildVmt("vgui/addons/test/addonimage");
	Check(svVmt.find("\"$basetexture\"\t\"vgui/addons/test/addonimage\"") != std::string::npos, "VMT names the texture");
	Check(svVmt.find("\"UnlitGeneric\"") == 0, "VMT shader");
	Check(svVmt.find("\"$ignorez\" 1") != std::string::npos, "VMT draws as interface image");
}

// A 3x2 bottom-up 24 bit BMP: row 0 (bottom) red, green, blue; row 1 white, black, gray.
static std::vector<uint8> MakeBmp()
{
	const uint8 rows[2][3][3] = // B, G, R
	{
		{ { 0, 0, 255 }, { 0, 255, 0 }, { 255, 0, 0 } },
		{ { 255, 255, 255 }, { 0, 0, 0 }, { 128, 128, 128 } },
	};
	constexpr uint32 nRowSize = 12; // 9 bytes padded to 4
	constexpr uint32 nDataSize = nRowSize * 2;
	std::vector<uint8> vecBmp(54 + nDataSize, 0);
	uint8* const p = vecBmp.data();
	p[0] = 'B'; p[1] = 'M';
	const uint32 nFileSize = static_cast<uint32>(vecBmp.size());
	memcpy(p + 2, &nFileSize, 4);
	const uint32 nOffset = 54; memcpy(p + 10, &nOffset, 4);
	const uint32 nHeader = 40; memcpy(p + 14, &nHeader, 4);
	const int32 nWidth = 3, nHeight = 2; memcpy(p + 18, &nWidth, 4); memcpy(p + 22, &nHeight, 4);
	const uint16 nPlanes = 1, nBits = 24; memcpy(p + 26, &nPlanes, 2); memcpy(p + 28, &nBits, 2);
	memcpy(p + 34, &nDataSize, 4);

	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 3; ++x)
			memcpy(p + 54 + y * nRowSize + x * 3, rows[y][x], 3);

	return vecBmp;
}

static void TestDecode()
{
	const std::vector<uint8> vecBmp = MakeBmp();
	uint32 nWidth = 0;
	uint32 nHeight = 0;
	std::vector<uint8> vecRgba;

	Check(AddonImage_Decode(vecBmp.data(), vecBmp.size(), nWidth, nHeight, vecRgba), "decode a BMP");
	Check(nWidth == 2 && nHeight == 2, "3x2 picture decodes to a 2x2 texture");
	Check(vecRgba.size() == 2 * 2 * 4, "decoded size");
	Check(vecRgba.size() == 16 && vecRgba[3] == 255, "decoded pixels are opaque");

	const uint8 garbage[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	Check(!AddonImage_Decode(garbage, sizeof(garbage), nWidth, nHeight, vecRgba), "reject data that is not an image");
	Check(vecRgba.empty(), "a rejected decode leaves no pixels");
	Check(!AddonImage_Decode(nullptr, 0, nWidth, nHeight, vecRgba), "reject no data");
}

void AddonImage_RunTests()
{
	TestTextureSize();
	TestVtf();
	TestVmt();
	TestDecode();
}
