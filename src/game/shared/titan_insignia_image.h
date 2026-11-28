//=============================================================================//
//
// Purpose: Custom Titan insignia images.
//
// Every stock insignia (models/titans/custom_decals/decal_pack_01/*_col.vtf)
// is a 128x128 DXT5 texture with a full mip chain. A custom insignia travels
// as the DXT5 blocks of its 128x128 top mip only: every client rebuilds the
// same mip chain and VTF from those blocks, and the SHA-256 of the blocks
// names the insignia on the wire and in material paths. Engine free.
//
//=============================================================================//
#ifndef TITAN_INSIGNIA_IMAGE_H
#define TITAN_INSIGNIA_IMAGE_H

#include "tier0/platform.h"
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace TitanInsignia {

constexpr int kSize = 128;
constexpr size_t kTopMipBytes = (kSize / 4) * (kSize / 4) * 16;
constexpr size_t kIdLength = 32;
constexpr size_t kMaxSourceFileBytes = 16 * 1024 * 1024;
// Larger images are refused rather than scaled; the insignia itself is 128x128.
constexpr int kMaxSourceDimension = 512;

// DXT5 blocks of the 128x128 top mip, row-major, exactly kTopMipBytes.
using TopMip = std::vector<uint8>;

// Decodes an image file (PNG, JPEG, TGA, BMP, GIF, PSD), fits it into 128x128
// keeping its aspect ratio (the rest stays transparent) and DXT5-encodes it.
// False with 'svError' set when the bytes are not a usable image.
bool EncodeImageFile(std::span<const uint8> file, TopMip& out, std::string& svError);

// First 16 bytes of the SHA-256 of the top mip, as 32 lowercase hex digits.
// Empty when hashing fails.
std::string ComputeId(const TopMip& mip);
bool IsValidId(std::string_view svId);

// The VTF 7.5 file for a top mip: DXT5 with all 8 mips and a 16x16 DXT1
// thumbnail, with the stock insignia textures' header flags. Empty when 'mip'
// is not kTopMipBytes long.
std::vector<uint8> BuildVtf(const TopMip& mip);

}

#endif // TITAN_INSIGNIA_IMAGE_H
