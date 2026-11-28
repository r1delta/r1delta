//===========================================================================//
//
// Purpose: Decodes the picture file of an addon (JPEG, PNG, BMP or any other
//          format Windows has a codec for) to texture-sized pixels.
//
//===========================================================================//
#ifndef ADDONIMAGE_DECODE_H
#define ADDONIMAGE_DECODE_H

#include "tier0/platform.h"
#include <vector>

// A picture with a side above this many pixels is not decoded.
constexpr uint32 ADDONIMAGE_MAX_SOURCE_DIMENSION = 16384;

// Decodes 'nSize' bytes of an image file and scales the picture to the
// texture size AddonImage_GetTextureSize gives for it. Output: the size and
// the non-premultiplied RGBA pixels. False when no codec reads the file or
// the picture is too large. Safe to call from any thread.
bool AddonImage_Decode(const uint8* pData, size_t nSize, uint32& nWidth, uint32& nHeight, std::vector<uint8>& vecRgba);

#endif // ADDONIMAGE_DECODE_H
