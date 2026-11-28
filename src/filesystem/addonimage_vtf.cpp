//===========================================================================//
//
// Purpose: The texture and material of an addon's preview picture.
//
// The VTF layout is the one the Titanfall 2 texture converter writes for the
// same engine (materialsystem/r2_material_convert.cpp): version 7.5, a 0x58 byte header with
// one resource entry for the image data, mip levels stored smallest first.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/addonimage_vtf.h"

#include <algorithm>
#include <cstring>

constexpr uint32 VTF_VERSION_MAJOR = 7;
constexpr uint32 VTF_VERSION_MINOR = 5;
constexpr uint32 VTF_HEADER_SIZE = 0x58;

// Header field offsets.
constexpr size_t VTF_OFFSET_WIDTH = 0x10;
constexpr size_t VTF_OFFSET_HEIGHT = 0x12;
constexpr size_t VTF_OFFSET_FLAGS = 0x14;
constexpr size_t VTF_OFFSET_FRAMES = 0x18;
constexpr size_t VTF_OFFSET_FIRST_FRAME = 0x1A;
constexpr size_t VTF_OFFSET_REFLECTIVITY = 0x20;
constexpr size_t VTF_OFFSET_BUMP_SCALE = 0x30;
constexpr size_t VTF_OFFSET_IMAGE_FORMAT = 0x34;
constexpr size_t VTF_OFFSET_MIP_COUNT = 0x38;
constexpr size_t VTF_OFFSET_LOW_RES_FORMAT = 0x39;
constexpr size_t VTF_OFFSET_LOW_RES_WIDTH = 0x3D;
constexpr size_t VTF_OFFSET_LOW_RES_HEIGHT = 0x3E;
constexpr size_t VTF_OFFSET_DEPTH = 0x3F;
constexpr size_t VTF_OFFSET_RESOURCE_COUNT = 0x44;
constexpr size_t VTF_OFFSET_RESOURCE_TAG = 0x50;
constexpr size_t VTF_OFFSET_RESOURCE_DATA = 0x54;

constexpr int32 VTF_FORMAT_RGBA8888 = 0;
constexpr int32 VTF_FORMAT_NONE = -1;
// The tag of the high resolution image resource.
constexpr uint32 VTF_RESOURCE_IMAGE = 0x30;

// TEXTUREFLAGS_CLAMPS, _CLAMPT and _NOLOD: the image does not wrap, and the
// texture quality setting does not drop its mip levels.
constexpr uint32 VTF_FLAG_CLAMP_S = 0x4;
constexpr uint32 VTF_FLAG_CLAMP_T = 0x8;
constexpr uint32 VTF_FLAG_NO_LOD = 0x200;

constexpr size_t RGBA_BYTES = 4;

static void Vtf_Put16(uint8* pDest, const uint32 nValue)
{
	pDest[0] = static_cast<uint8>(nValue);
	pDest[1] = static_cast<uint8>(nValue >> 8);
}

static void Vtf_Put32(uint8* pDest, const uint32 nValue)
{
	Vtf_Put16(pDest, nValue);
	Vtf_Put16(pDest + 2, nValue >> 16);
}

static void Vtf_PutFloat(uint8* pDest, const float flValue)
{
	uint32 nBits;
	memcpy(&nBits, &flValue, sizeof(nBits));
	Vtf_Put32(pDest, nBits);
}

static bool Vtf_IsPowerOfTwo(const uint32 nValue)
{
	return nValue && !(nValue & (nValue - 1));
}

static uint32 Vtf_FloorPowerOfTwo(uint32 nValue)
{
	uint32 nResult = 1;

	while (nResult <= nValue / 2)
		nResult *= 2;

	return nResult;
}

//-----------------------------------------------------------------------------
// Purpose: halves a mip level by averaging each 2 by 2 block; a side that is
//          already 1 pixel stays 1
//-----------------------------------------------------------------------------
static std::vector<uint8> Vtf_Halve(const std::vector<uint8>& vecSource, const uint32 nWidth, const uint32 nHeight,
	uint32& nHalfWidth, uint32& nHalfHeight)
{
	nHalfWidth = (std::max)(nWidth / 2, 1u);
	nHalfHeight = (std::max)(nHeight / 2, 1u);

	std::vector<uint8> vecHalf(static_cast<size_t>(nHalfWidth) * nHalfHeight * RGBA_BYTES);

	for (uint32 y = 0; y < nHalfHeight; ++y)
	{
		const uint32 nRow0 = (std::min)(y * 2, nHeight - 1);
		const uint32 nRow1 = (std::min)(y * 2 + 1, nHeight - 1);

		for (uint32 x = 0; x < nHalfWidth; ++x)
		{
			const uint32 nCol0 = (std::min)(x * 2, nWidth - 1);
			const uint32 nCol1 = (std::min)(x * 2 + 1, nWidth - 1);

			const uint8* const pSamples[4] =
			{
				&vecSource[(static_cast<size_t>(nRow0) * nWidth + nCol0) * RGBA_BYTES],
				&vecSource[(static_cast<size_t>(nRow0) * nWidth + nCol1) * RGBA_BYTES],
				&vecSource[(static_cast<size_t>(nRow1) * nWidth + nCol0) * RGBA_BYTES],
				&vecSource[(static_cast<size_t>(nRow1) * nWidth + nCol1) * RGBA_BYTES],
			};

			uint8* const pDest = &vecHalf[(static_cast<size_t>(y) * nHalfWidth + x) * RGBA_BYTES];

			for (size_t nChannel = 0; nChannel < RGBA_BYTES; ++nChannel)
			{
				const uint32 nSum = pSamples[0][nChannel] + pSamples[1][nChannel] + pSamples[2][nChannel] + pSamples[3][nChannel];
				pDest[nChannel] = static_cast<uint8>((nSum + 2) / 4);
			}
		}
	}

	return vecHalf;
}

void AddonImage_GetTextureSize(const uint32 nWidth, const uint32 nHeight, uint32& nTextureWidth, uint32& nTextureHeight)
{
	nTextureWidth = Vtf_FloorPowerOfTwo((std::min)((std::max)(nWidth, 1u), ADDONIMAGE_MAX_DIMENSION));
	nTextureHeight = Vtf_FloorPowerOfTwo((std::min)((std::max)(nHeight, 1u), ADDONIMAGE_MAX_DIMENSION));
}

bool AddonImage_BuildVtf(const uint8* const pRgba, const uint32 nWidth, const uint32 nHeight, std::vector<uint8>& vecVtf)
{
	vecVtf.clear();

	if (!pRgba || !Vtf_IsPowerOfTwo(nWidth) || !Vtf_IsPowerOfTwo(nHeight)
		|| nWidth > ADDONIMAGE_MAX_DIMENSION || nHeight > ADDONIMAGE_MAX_DIMENSION)
	{
		return false;
	}

	std::vector<std::vector<uint8>> vecMips;
	vecMips.emplace_back(pRgba, pRgba + static_cast<size_t>(nWidth) * nHeight * RGBA_BYTES);

	uint32 nMipWidth = nWidth;
	uint32 nMipHeight = nHeight;

	while (nMipWidth > 1 || nMipHeight > 1)
	{
		uint32 nHalfWidth;
		uint32 nHalfHeight;
		vecMips.push_back(Vtf_Halve(vecMips.back(), nMipWidth, nMipHeight, nHalfWidth, nHalfHeight));

		nMipWidth = nHalfWidth;
		nMipHeight = nHalfHeight;
	}

	size_t nTotalSize = VTF_HEADER_SIZE;
	for (const std::vector<uint8>& vecMip : vecMips)
		nTotalSize += vecMip.size();

	vecVtf.assign(nTotalSize, 0);
	uint8* const pVtf = vecVtf.data();

	memcpy(pVtf, "VTF\0", 4);
	Vtf_Put32(pVtf + 4, VTF_VERSION_MAJOR);
	Vtf_Put32(pVtf + 8, VTF_VERSION_MINOR);
	Vtf_Put32(pVtf + 12, VTF_HEADER_SIZE);
	Vtf_Put16(pVtf + VTF_OFFSET_WIDTH, nWidth);
	Vtf_Put16(pVtf + VTF_OFFSET_HEIGHT, nHeight);
	Vtf_Put32(pVtf + VTF_OFFSET_FLAGS, VTF_FLAG_CLAMP_S | VTF_FLAG_CLAMP_T | VTF_FLAG_NO_LOD);
	Vtf_Put16(pVtf + VTF_OFFSET_FRAMES, 1);
	Vtf_Put16(pVtf + VTF_OFFSET_FIRST_FRAME, 0);

	for (size_t nAxis = 0; nAxis < 3; ++nAxis)
		Vtf_PutFloat(pVtf + VTF_OFFSET_REFLECTIVITY + nAxis * sizeof(float), 0.5f);

	Vtf_PutFloat(pVtf + VTF_OFFSET_BUMP_SCALE, 1.0f);
	Vtf_Put32(pVtf + VTF_OFFSET_IMAGE_FORMAT, static_cast<uint32>(VTF_FORMAT_RGBA8888));
	pVtf[VTF_OFFSET_MIP_COUNT] = static_cast<uint8>(vecMips.size());
	Vtf_Put32(pVtf + VTF_OFFSET_LOW_RES_FORMAT, static_cast<uint32>(VTF_FORMAT_NONE));
	pVtf[VTF_OFFSET_LOW_RES_WIDTH] = 0;
	pVtf[VTF_OFFSET_LOW_RES_HEIGHT] = 0;
	Vtf_Put16(pVtf + VTF_OFFSET_DEPTH, 1);
	Vtf_Put32(pVtf + VTF_OFFSET_RESOURCE_COUNT, 1);
	Vtf_Put32(pVtf + VTF_OFFSET_RESOURCE_TAG, VTF_RESOURCE_IMAGE);
	Vtf_Put32(pVtf + VTF_OFFSET_RESOURCE_DATA, VTF_HEADER_SIZE);

	size_t nOffset = VTF_HEADER_SIZE;
	for (auto it = vecMips.rbegin(); it != vecMips.rend(); ++it)
	{
		memcpy(pVtf + nOffset, it->data(), it->size());
		nOffset += it->size();
	}

	return true;
}

std::string AddonImage_BuildVmt(const std::string_view svTexture)
{
	std::string svVmt = "\"UnlitGeneric\"\n{\n\t\"$basetexture\"\t\"";
	svVmt.append(svTexture);
	svVmt += "\"\n"
		"\t\"$translucent\" 1\n"
		"\t\"$vertexcolor\" 1\n"
		"\t\"$vertexalpha\" 1\n"
		"\t\"$no_fullbright\" 1\n"
		"\t\"$ignorez\" 1\n"
		"\t\"$nolod\" 1\n"
		"}\n";
	return svVmt;
}
