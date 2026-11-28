// R2 shds v8: only the name-pointer prefix is established by the indexer.
#pragma once
#include "rtech/pakfile.h"

namespace rtech {
#pragma pack(push, 1)
struct ShaderSetAssetHeaderV8_s {
    byte unknown00[8];
    RPakPagePtr_s namePtr;
    byte unknown10[0x48];
};
#pragma pack(pop)
static_assert(sizeof(ShaderSetAssetHeaderV8_s) == 0x58);
static_assert(offsetof(ShaderSetAssetHeaderV8_s, namePtr) == 0x08);
} // namespace rtech
