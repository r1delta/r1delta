// R2 txtr v8 serialized prefix, corroborated by IonLauncher texture.g.h.
// This is not the post-fixup/runtime TextureAsset_s.
#pragma once
#include "rtech/pakfile.h"

namespace rtech {
#pragma pack(push, 1)
struct TextureAssetHeaderV8_s {
    uint64 guid;
    RPakPagePtr_s namePtr;
    uint16 width, height, depth, imageFormat;
    uint32 dataSize;
    uint8 swizzle;
    uint8 optionalStreamedMipLevels;
    uint8 arraySize;
    uint8 layerCount;
    uint8 usageFlags;
    uint8 permanentMipLevels;
    uint8 streamedMipLevels;
    byte unknownMipBytes[13];
    uint64 texelCount;
};
#pragma pack(pop)
static_assert(sizeof(TextureAssetHeaderV8_s) == 0x38);
static_assert(offsetof(TextureAssetHeaderV8_s, namePtr) == 0x08);
static_assert(offsetof(TextureAssetHeaderV8_s, width) == 0x10);
static_assert(offsetof(TextureAssetHeaderV8_s, height) == 0x12);
static_assert(offsetof(TextureAssetHeaderV8_s, depth) == 0x14);
static_assert(offsetof(TextureAssetHeaderV8_s, imageFormat) == 0x16);
static_assert(offsetof(TextureAssetHeaderV8_s, dataSize) == 0x18);
static_assert(offsetof(TextureAssetHeaderV8_s, optionalStreamedMipLevels) == 0x1d);
static_assert(offsetof(TextureAssetHeaderV8_s, arraySize) == 0x1e);
static_assert(offsetof(TextureAssetHeaderV8_s, layerCount) == 0x1f);
static_assert(offsetof(TextureAssetHeaderV8_s, permanentMipLevels) == 0x21);
static_assert(offsetof(TextureAssetHeaderV8_s, streamedMipLevels) == 0x22);
static_assert(offsetof(TextureAssetHeaderV8_s, texelCount) == 0x30);
} // namespace rtech
