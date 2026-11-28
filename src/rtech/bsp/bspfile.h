// Respawn rBSP disk records shared by the converter and filesystem provider.
// Format knowledge: bsp_tool and bsp_regen (GPL-3.0), and native R1 loaders.
// These 128-lump records are not Valve's incompatible BSPHeader_t.
#pragma once

#include "tier0/platform.h"

namespace rtech::bsp {

#pragma pack(push, 1)
struct LumpHeaderDisk {
    uint32 offset, length, version, fourCC;
};
struct HeaderDisk {
    uint32 ident, version, revision, lastLump;
    LumpHeaderDisk lumps[128];
};
struct GameLumpHeaderDisk {
    uint32 id;
    uint16 flags, version;
    uint32 offset, length;
};
// Oriented collision box: +6 is -cos(yaw)*32768, +14 is sin(yaw)*32768.
struct Bounds16Disk {
    int16 origin[3];
    int16 negCos;
    int16 extents[3];
    int16 sin;
};
struct GeoSetDisk {
    uint16 straddleGroup;
    uint16 numPrimitives;
    uint32 primitive; // type:8 | index:16 | uniqueContents:8, little endian
};
struct GridDisk {
    float scale;
    int32 cellOffset[2];
    int32 numCells[2];
    int32 numStraddleGroups;
    int32 firstBrushPlane;
};
struct GridCellDisk {
    uint16 firstGeoSet, numGeoSets;
};
struct ModelDisk {
    float mins[3], maxs[3];
    uint32 firstMesh, numMeshes;
};
#pragma pack(pop)

static_assert(sizeof(LumpHeaderDisk) == 16 && offsetof(LumpHeaderDisk, fourCC) == 12);
static_assert(sizeof(HeaderDisk) == 0x810 && offsetof(HeaderDisk, revision) == 8
    && offsetof(HeaderDisk, lastLump) == 12 && offsetof(HeaderDisk, lumps) == 16);
static_assert(sizeof(GameLumpHeaderDisk) == 16 && offsetof(GameLumpHeaderDisk, offset) == 8);
static_assert(sizeof(Bounds16Disk) == 16 && offsetof(Bounds16Disk, negCos) == 6 && offsetof(Bounds16Disk, sin) == 14);
static_assert(sizeof(GeoSetDisk) == 8 && offsetof(GeoSetDisk, primitive) == 4);
static_assert(sizeof(GridDisk) == 28 && offsetof(GridDisk, firstBrushPlane) == 24);
static_assert(sizeof(GridCellDisk) == 4 && offsetof(GridCellDisk, numGeoSets) == 2);
static_assert(sizeof(ModelDisk) == 32 && offsetof(ModelDisk, firstMesh) == 24);

} // namespace rtech::bsp
