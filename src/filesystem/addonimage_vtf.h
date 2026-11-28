//===========================================================================//
//
// Purpose: The texture and material of an addon's preview picture, built
//          from decoded pixels. Independent of the game.
//
//===========================================================================//
#ifndef ADDONIMAGE_VTF_H
#define ADDONIMAGE_VTF_H

#include "tier0/platform.h"
#include <string>
#include <string_view>
#include <vector>

// Largest side of a preview texture. The menu shows the picture at about
// 493 by 186 pixels, so a larger source gains nothing.
constexpr uint32 ADDONIMAGE_MAX_DIMENSION = 512;

// The texture size for a picture of 'nWidth' by 'nHeight' pixels: each side
// the largest power of two that is not above it, at most the maximum (the
// engine only takes power of two textures). Both sides must be at least 1.
void AddonImage_GetTextureSize(uint32 nWidth, uint32 nHeight, uint32& nTextureWidth, uint32& nTextureHeight);

// Builds a VTF 7.5 file (RGBA8888, full mip chain, clamped, never reduced by
// the texture quality setting) from 'nWidth' by 'nHeight' non-premultiplied
// RGBA pixels. Both sides must be powers of two within the maximum. False
// for anything else.
bool AddonImage_BuildVtf(const uint8* pRgba, uint32 nWidth, uint32 nHeight, std::vector<uint8>& vecVtf);

// The material that draws the texture 'svTexture' (a path below 'materials',
// without extension) as a flat, translucent interface image.
std::string AddonImage_BuildVmt(std::string_view svTexture);

#endif // ADDONIMAGE_VTF_H
