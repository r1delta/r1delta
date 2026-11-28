// R2 matl v12 disk fields consumed by the offline material converter.
// CMaterialGlue is a post-fixup Apex runtime class, not this serialized format.
// Unknown spans intentionally make no claim about unconsumed R2 fields.
#pragma once
#include "rtech/pakfile.h"

namespace rtech {
#pragma pack(push, 1)
struct MaterialDrawStateV12_s {
    uint32 blendState;
    byte unknown04[0x10];
    uint16 depthStencilState;
    uint16 rasterizerState;
};
struct MaterialAssetHeaderV12_s {
    byte unknown00[0x10];
    uint64 guid;
    RPakPagePtr_s namePtr;
    RPakPagePtr_s surfacePropPtr;
    RPakPagePtr_s surfaceProp2Ptr;
    byte unknown30[0x40];
    MaterialDrawStateV12_s drawState;
    byte unknown88[0x08];
    uint64 shaderSetGuid;
    RPakPagePtr_s textureGuidsBegin;
    RPakPagePtr_s textureGuidsEnd;
    byte unknownA8[0x28];
};
struct MaterialAssetCpuV12_s {
    RPakPagePtr_s constantsPtr;
    uint32 size;
    uint32 unknown0C;
};
#pragma pack(pop)
static_assert(sizeof(MaterialDrawStateV12_s) == 0x18);
static_assert(offsetof(MaterialDrawStateV12_s, depthStencilState) == 0x14);
static_assert(offsetof(MaterialDrawStateV12_s, rasterizerState) == 0x16);
static_assert(sizeof(MaterialAssetHeaderV12_s) == 0xd0);
static_assert(offsetof(MaterialAssetHeaderV12_s, guid) == 0x10);
static_assert(offsetof(MaterialAssetHeaderV12_s, namePtr) == 0x18);
static_assert(offsetof(MaterialAssetHeaderV12_s, surfacePropPtr) == 0x20);
static_assert(offsetof(MaterialAssetHeaderV12_s, surfaceProp2Ptr) == 0x28);
static_assert(offsetof(MaterialAssetHeaderV12_s, drawState) == 0x70);
static_assert(offsetof(MaterialAssetHeaderV12_s, shaderSetGuid) == 0x90);
static_assert(offsetof(MaterialAssetHeaderV12_s, textureGuidsBegin) == 0x98);
static_assert(offsetof(MaterialAssetHeaderV12_s, textureGuidsEnd) == 0xa0);
static_assert(sizeof(MaterialAssetCpuV12_s) == 0x10);
static_assert(offsetof(MaterialAssetCpuV12_s, constantsPtr) == 0x00);
static_assert(offsetof(MaterialAssetCpuV12_s, size) == 0x08);
static_assert(offsetof(MaterialAssetCpuV12_s, unknown0C) == 0x0c);
} // namespace rtech
