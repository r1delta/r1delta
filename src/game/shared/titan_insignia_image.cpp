//=============================================================================//
//
// Purpose: Custom Titan insignia images (see titan_insignia_image.h).
//          Engine-free; compiled into the game library and the tests.
//
//=============================================================================//
#include "game/shared/titan_insignia_image.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PSD
#define STBI_NO_STDIO
#include "stb/stb_image.h"
#include "stb/stb_image_resize2.h"
#include "stb/stb_dxt.h"

namespace TitanInsignia {
namespace {

using Rgba = std::vector<uint8>;

constexpr int kMipCount = 8;
constexpr int kThumbnailSize = 16;
constexpr int kThumbnailLevel = 3;
constexpr int kBlockSize = 4;
constexpr size_t kDxt5BlockBytes = 16;
constexpr size_t kDxt1BlockBytes = 8;

// Stock insignia textures: TEXTUREFLAGS_EIGHTBITALPHA | TEXTUREFLAGS_NOLOD.
constexpr uint32 kVtfFlags = 0x2200;
constexpr int32 kFormatDxt1 = 13;
constexpr int32 kFormatDxt5 = 15;
constexpr uint32 kVtfVersionMajor = 7;
constexpr uint32 kVtfVersionMinor = 5;
constexpr uint32 kHeaderBytes = 0x60;
constexpr uint32 kThumbnailBytes = (kThumbnailSize / kBlockSize) * (kThumbnailSize / kBlockSize) * kDxt1BlockBytes;
constexpr uint32 kResourceCount = 2;
constexpr uint32 kResourceThumbnailTag = 0x01;
constexpr uint32 kResourceImageTag = 0x30;
constexpr float kBumpScale = 1.0f;

// VTF 7.5 header field offsets (VTFHEADER).
constexpr size_t kVtfVersionOffset = 0x04;
constexpr size_t kVtfHeaderSizeOffset = 0x0C;
constexpr size_t kVtfWidthOffset = 0x10;
constexpr size_t kVtfHeightOffset = 0x12;
constexpr size_t kVtfFlagsOffset = 0x14;
constexpr size_t kVtfFramesOffset = 0x18;
constexpr size_t kVtfReflectivityOffset = 0x20;
constexpr size_t kVtfBumpScaleOffset = 0x30;
constexpr size_t kVtfFormatOffset = 0x34;
constexpr size_t kVtfMipCountOffset = 0x38;
constexpr size_t kVtfThumbnailFormatOffset = 0x39;
constexpr size_t kVtfThumbnailWidthOffset = 0x3D;
constexpr size_t kVtfThumbnailHeightOffset = 0x3E;
constexpr size_t kVtfDepthOffset = 0x3F;
constexpr size_t kVtfResourceCountOffset = 0x44;
constexpr size_t kVtfResourceThumbnailTagOffset = 0x50;
constexpr size_t kVtfResourceThumbnailDataOffset = 0x54;
constexpr size_t kVtfResourceImageTagOffset = 0x58;
constexpr size_t kVtfResourceImageDataOffset = 0x5C;

//-----------------------------------------------------------------------------
// Purpose: copies the 4x4 block at (nBlockX, nBlockY) of a square level;
//          levels below 4x4 repeat their edge pixels to fill the block
//-----------------------------------------------------------------------------
static void ReadBlock(const Rgba& image, const int nSize, const int nBlockX, const int nBlockY, uint8 (&block)[64])
{
	for (int y = 0; y < kBlockSize; ++y)
	{
		const int nSourceY = (std::min)(nBlockY * kBlockSize + y, nSize - 1);

		for (int x = 0; x < kBlockSize; ++x)
		{
			const int nSourceX = (std::min)(nBlockX * kBlockSize + x, nSize - 1);
			memcpy(block + (y * kBlockSize + x) * 4, image.data() + (nSourceY * nSize + nSourceX) * 4, 4);
		}
	}
}

static void EncodeLevel(const Rgba& image, const int nSize, const bool bWithAlpha, std::vector<uint8>& out)
{
	const int nBlocks = (std::max)(1, nSize / kBlockSize);
	const size_t nBlockBytes = bWithAlpha ? kDxt5BlockBytes : kDxt1BlockBytes;

	for (int nBlockY = 0; nBlockY < nBlocks; ++nBlockY)
	{
		for (int nBlockX = 0; nBlockX < nBlocks; ++nBlockX)
		{
			uint8 block[64];
			ReadBlock(image, nSize, nBlockX, nBlockY, block);

			unsigned char encoded[kDxt5BlockBytes];
			stb_compress_dxt_block(encoded, block, bWithAlpha ? 1 : 0, STB_DXT_HIGHQUAL);
			out.insert(out.end(), encoded, encoded + nBlockBytes);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: expands a 5:6:5 color to 8 bits per channel
//-----------------------------------------------------------------------------
static void Expand565(const uint16 nColor, uint8 (&rgb)[3])
{
	const uint32 r = (nColor >> 11) & 0x1F;
	const uint32 g = (nColor >> 5) & 0x3F;
	const uint32 b = nColor & 0x1F;

	rgb[0] = static_cast<uint8>((r << 3) | (r >> 2));
	rgb[1] = static_cast<uint8>((g << 2) | (g >> 4));
	rgb[2] = static_cast<uint8>((b << 3) | (b >> 2));
}

//-----------------------------------------------------------------------------
// Purpose: decodes one BC3 (DXT5) block to 4x4 RGBA pixels. Integer only, so
//          every client decodes the same pixels.
// Input  : pBlock - 16 bytes; pDest - top left pixel, nStride - bytes per row
//-----------------------------------------------------------------------------
static void DecodeBc3Block(const uint8* const pBlock, uint8* const pDest, const int nStride)
{
	uint32 alpha[8];
	alpha[0] = pBlock[0];
	alpha[1] = pBlock[1];

	if (alpha[0] > alpha[1])
	{
		for (uint32 i = 1; i < 7; ++i)
			alpha[1 + i] = ((7 - i) * alpha[0] + i * alpha[1]) / 7;
	}
	else
	{
		for (uint32 i = 1; i < 5; ++i)
			alpha[1 + i] = ((5 - i) * alpha[0] + i * alpha[1]) / 5;

		alpha[6] = 0;
		alpha[7] = 255;
	}

	uint64 nAlphaBits = 0;
	for (int i = 0; i < 6; ++i)
		nAlphaBits |= static_cast<uint64>(pBlock[2 + i]) << (8 * i);

	uint16 nColor0, nColor1;
	uint32 nColorBits;
	memcpy(&nColor0, pBlock + 8, sizeof(nColor0));
	memcpy(&nColor1, pBlock + 10, sizeof(nColor1));
	memcpy(&nColorBits, pBlock + 12, sizeof(nColorBits));

	// BC3 colors always interpolate four colors, whatever the order of the endpoints.
	uint8 colors[4][3];
	Expand565(nColor0, colors[0]);
	Expand565(nColor1, colors[1]);

	for (int channel = 0; channel < 3; ++channel)
	{
		colors[2][channel] = static_cast<uint8>((2 * colors[0][channel] + colors[1][channel]) / 3);
		colors[3][channel] = static_cast<uint8>((colors[0][channel] + 2 * colors[1][channel]) / 3);
	}

	for (int y = 0; y < kBlockSize; ++y)
	{
		for (int x = 0; x < kBlockSize; ++x)
		{
			const int nTexel = y * kBlockSize + x;
			const uint8* const pColor = colors[(nColorBits >> (2 * nTexel)) & 3];
			uint8* const pPixel = pDest + y * nStride + x * 4;

			pPixel[0] = pColor[0];
			pPixel[1] = pColor[1];
			pPixel[2] = pColor[2];
			pPixel[3] = static_cast<uint8>(alpha[(nAlphaBits >> (3 * nTexel)) & 7]);
		}
	}
}

static Rgba DecodeTopMip(const TopMip& mip)
{
	Rgba image(static_cast<size_t>(kSize) * kSize * 4);
	constexpr int nBlocks = kSize / kBlockSize;

	for (int nBlockY = 0; nBlockY < nBlocks; ++nBlockY)
	{
		for (int nBlockX = 0; nBlockX < nBlocks; ++nBlockX)
		{
			DecodeBc3Block(mip.data() + (nBlockY * nBlocks + nBlockX) * kDxt5BlockBytes,
				image.data() + (nBlockY * kBlockSize * kSize + nBlockX * kBlockSize) * 4, kSize * 4);
		}
	}

	return image;
}

//-----------------------------------------------------------------------------
// Purpose: alpha weighted 2x2 box filter, integer only so every client builds
//          identical mips
//-----------------------------------------------------------------------------
static Rgba Downsample(const Rgba& source, const int nSize)
{
	const int nHalf = nSize / 2;
	Rgba result(static_cast<size_t>(nHalf) * nHalf * 4);

	for (int y = 0; y < nHalf; ++y)
	{
		for (int x = 0; x < nHalf; ++x)
		{
			const uint8* const texels[4] =
			{
				source.data() + ((y * 2) * nSize + x * 2) * 4,
				source.data() + ((y * 2) * nSize + x * 2 + 1) * 4,
				source.data() + ((y * 2 + 1) * nSize + x * 2) * 4,
				source.data() + ((y * 2 + 1) * nSize + x * 2 + 1) * 4,
			};

			uint32 nAlpha = 0;
			for (const uint8* const pTexel : texels)
				nAlpha += pTexel[3];

			uint8* const pOut = result.data() + (y * nHalf + x) * 4;

			for (int channel = 0; channel < 3; ++channel)
			{
				uint32 nSum = 0;

				if (nAlpha)
				{
					for (const uint8* const pTexel : texels)
						nSum += static_cast<uint32>(pTexel[channel]) * pTexel[3];

					pOut[channel] = static_cast<uint8>((nSum + nAlpha / 2) / nAlpha);
				}
				else
				{
					for (const uint8* const pTexel : texels)
						nSum += pTexel[channel];

					pOut[channel] = static_cast<uint8>((nSum + 2) / 4);
				}
			}

			pOut[3] = static_cast<uint8>((nAlpha + 2) / 4);
		}
	}

	return result;
}

static std::array<float, 3> Reflectivity(const Rgba& image)
{
	std::array<double, 3> sum{};
	const size_t nTexels = image.size() / 4;

	for (size_t i = 0; i < nTexels; ++i)
	{
		for (int channel = 0; channel < 3; ++channel)
			sum[channel] += std::pow(image[i * 4 + channel] / 255.0, 2.2);
	}

	return { static_cast<float>(sum[0] / nTexels), static_cast<float>(sum[1] / nTexels), static_cast<float>(sum[2] / nTexels) };
}

template <typename T>
static void Put(std::vector<uint8>& out, const size_t nOffset, const T value)
{
	memcpy(out.data() + nOffset, &value, sizeof(T));
}

}

bool EncodeImageFile(const std::span<const uint8> file, TopMip& out, std::string& svError)
{
	out.clear();

	if (file.empty())
	{
		svError = "the file is empty";
		return false;
	}

	if (file.size() > kMaxSourceFileBytes)
	{
		svError = "the file is larger than 16 MB";
		return false;
	}

	const int nLength = static_cast<int>(file.size());
	int nWidth = 0;
	int nHeight = 0;
	int nComponents = 0;

	if (!stbi_info_from_memory(file.data(), nLength, &nWidth, &nHeight, &nComponents))
	{
		svError = "not a supported image";
		return false;
	}

	if (nWidth <= 0 || nHeight <= 0 || nWidth > kMaxSourceDimension || nHeight > kMaxSourceDimension)
	{
		svError = "the image is larger than " + std::to_string(kMaxSourceDimension) + "x" + std::to_string(kMaxSourceDimension)
			+ " (it is " + std::to_string(nWidth) + "x" + std::to_string(nHeight) + ")";
		return false;
	}

	std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
		stbi_load_from_memory(file.data(), nLength, &nWidth, &nHeight, &nComponents, 4), &stbi_image_free);

	if (!pixels)
	{
		svError = "the image could not be decoded";
		return false;
	}

	const double flScale = static_cast<double>(kSize) / (std::max)(nWidth, nHeight);
	const int nFittedWidth = std::clamp(static_cast<int>(std::lround(nWidth * flScale)), 1, kSize);
	const int nFittedHeight = std::clamp(static_cast<int>(std::lround(nHeight * flScale)), 1, kSize);
	Rgba fitted(static_cast<size_t>(nFittedWidth) * nFittedHeight * 4);

	if (!stbir_resize_uint8_srgb(pixels.get(), nWidth, nHeight, 0, fitted.data(), nFittedWidth, nFittedHeight, 0, STBIR_RGBA))
	{
		svError = "the image could not be resized";
		return false;
	}

	Rgba canvas(static_cast<size_t>(kSize) * kSize * 4, 0);
	const int nLeft = (kSize - nFittedWidth) / 2;
	const int nTop = (kSize - nFittedHeight) / 2;

	for (int y = 0; y < nFittedHeight; ++y)
	{
		memcpy(canvas.data() + ((nTop + y) * kSize + nLeft) * 4,
			fitted.data() + static_cast<size_t>(y) * nFittedWidth * 4, static_cast<size_t>(nFittedWidth) * 4);
	}

	out.reserve(kTopMipBytes);
	EncodeLevel(canvas, kSize, true, out);
	return true;
}

std::string ComputeId(const TopMip& mip)
{
	BCRYPT_ALG_HANDLE hAlgorithm{};

	if (BCryptOpenAlgorithmProvider(&hAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
		return {};

	std::array<unsigned char, 32> digest{};
	const NTSTATUS status = BCryptHash(hAlgorithm, nullptr, 0, const_cast<PUCHAR>(mip.data()),
		static_cast<ULONG>(mip.size()), digest.data(), static_cast<ULONG>(digest.size()));
	BCryptCloseAlgorithmProvider(hAlgorithm, 0);

	if (status < 0)
		return {};

	static constexpr char kHex[] = "0123456789abcdef";
	std::string svId;
	svId.reserve(kIdLength);

	for (size_t i = 0; i < kIdLength / 2; ++i)
	{
		svId.push_back(kHex[digest[i] >> 4]);
		svId.push_back(kHex[digest[i] & 0xF]);
	}

	return svId;
}

bool IsValidId(const std::string_view svId)
{
	return svId.size() == kIdLength
		&& std::all_of(svId.begin(), svId.end(), [](const char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::vector<uint8> BuildVtf(const TopMip& mip)
{
	if (mip.size() != kTopMipBytes)
		return {};

	std::vector<Rgba> levels;
	levels.reserve(kMipCount);
	levels.push_back(DecodeTopMip(mip));

	for (int level = 1; level < kMipCount; ++level)
		levels.push_back(Downsample(levels.back(), kSize >> (level - 1)));

	std::vector<uint8> vtf(kHeaderBytes, 0);
	memcpy(vtf.data(), "VTF", 4);
	Put<uint32>(vtf, kVtfVersionOffset, kVtfVersionMajor);
	Put<uint32>(vtf, kVtfVersionOffset + 4, kVtfVersionMinor);
	Put<uint32>(vtf, kVtfHeaderSizeOffset, kHeaderBytes);
	Put<uint16>(vtf, kVtfWidthOffset, kSize);
	Put<uint16>(vtf, kVtfHeightOffset, kSize);
	Put<uint32>(vtf, kVtfFlagsOffset, kVtfFlags);
	Put<uint16>(vtf, kVtfFramesOffset, 1);

	const std::array<float, 3> reflectivity = Reflectivity(levels[0]);
	Put<float>(vtf, kVtfReflectivityOffset, reflectivity[0]);
	Put<float>(vtf, kVtfReflectivityOffset + 4, reflectivity[1]);
	Put<float>(vtf, kVtfReflectivityOffset + 8, reflectivity[2]);
	Put<float>(vtf, kVtfBumpScaleOffset, kBumpScale);
	Put<int32>(vtf, kVtfFormatOffset, kFormatDxt5);
	Put<uint8>(vtf, kVtfMipCountOffset, kMipCount);
	Put<int32>(vtf, kVtfThumbnailFormatOffset, kFormatDxt1);
	Put<uint8>(vtf, kVtfThumbnailWidthOffset, kThumbnailSize);
	Put<uint8>(vtf, kVtfThumbnailHeightOffset, kThumbnailSize);
	Put<uint16>(vtf, kVtfDepthOffset, 1);
	Put<uint32>(vtf, kVtfResourceCountOffset, kResourceCount);
	Put<uint32>(vtf, kVtfResourceThumbnailTagOffset, kResourceThumbnailTag);
	Put<uint32>(vtf, kVtfResourceThumbnailDataOffset, kHeaderBytes);
	Put<uint32>(vtf, kVtfResourceImageTagOffset, kResourceImageTag);
	Put<uint32>(vtf, kVtfResourceImageDataOffset, kHeaderBytes + kThumbnailBytes);

	EncodeLevel(levels[kThumbnailLevel], kThumbnailSize, false, vtf);

	// VTF stores the smallest mip first.
	for (int level = kMipCount - 1; level > 0; --level)
		EncodeLevel(levels[level], kSize >> level, true, vtf);

	vtf.insert(vtf.end(), mip.begin(), mip.end());
	return vtf;
}

}
