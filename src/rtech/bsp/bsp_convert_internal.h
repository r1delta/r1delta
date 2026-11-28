// Origin: C:\Users\r3muxd\tmp\r2port\bspdown. Bundled in r1delta under GPL-3.0.
// Internal types shared by the bspdown translation units.
#pragma once

#include "tier0/platform.h"
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "bsp_convert.h"
#include "bspfile.h"

namespace bspdown {
namespace detail {

using Bytes = std::vector<uint8>;

// Lump indices (shared between R1 and R2 unless noted).
enum Lump : uint32 {
    L_ENTITIES = 0x00,
    L_PLANES = 0x01,
    L_TEXDATA = 0x02,
    L_VERTICES = 0x03,
    L_R2_LPPARENT = 0x04,  // R2 only
    L_R2_SHADOWENV = 0x05,  // R2 only
    L_R2_LPBSPNODES = 0x06,  // R2 only
    L_R2_LPBSPREFS = 0x07,  // R2 only
    L_MODELS = 0x0E,
    L_ENTPART = 0x18,
    L_PHYSCOLLIDE = 0x1D,
    L_VNORMALS = 0x1E,
    L_GAME = 0x23,
    L_LEAFWATER = 0x24,
    L_PAKFILE = 0x28,
    L_CUBEMAPS = 0x2A,
    L_TDSTRDATA = 0x2B,
    L_TDSTRTAB = 0x2C,
    L_WORLDLIGHTS = 0x36,
    L_R2_WLPARENT = 0x37,  // R2 only
    L_TRICOLL_TRIS = 0x42,
    L_TRICOLL_NODES = 0x44,
    L_TRICOLL_HDR = 0x45,
    L_PHYSICSTRIS = 0x46,
    L_VTX_UNLIT = 0x47,
    L_VTX_LITFLAT = 0x48,
    L_VTX_LITBUMP = 0x49,
    L_VTX_UNLITTS = 0x4A,
    L_VTX_BLINN = 0x4B,
    L_MESHIDX = 0x4F,
    L_MESHES = 0x50,
    L_MESHBOUNDS = 0x51,
    L_SORTS = 0x52,
    L_LMHDR = 0x53,
    L_CMGRID = 0x55,
    L_CMCELLS = 0x56,
    L_CMGEOSETS = 0x57,
    L_CMGEOBOUNDS = 0x58,
    L_CMPRIMS = 0x59,
    L_CMPRIMBOUNDS = 0x5A,
    L_CMUNIQUE = 0x5B,
    L_CMBRUSHES = 0x5C,
    L_BEVSTARTS = 0x60,
    L_BEVINDICES = 0x61,
    L_LMSKY = 0x62,
    L_CSMAABB = 0x63,
    L_LIGHTPROBES = 0x65,
    L_SPLPINDICES = 0x66,
    L_LPTREE = 0x67,
    L_LPREFS = 0x68,
    L_LMRTL = 0x69,
    L_CELLBSPNODES = 0x6A,
    L_PORTALVERTS = 0x6D,
    L_OCCVERTS = 0x75,
    L_CELLAABB = 0x77,
    L_OBJREFBOUNDS = 0x79,
    L_R2_RTLPAGES = 0x7A,  // R2 only
    L_LEVELINFO = 0x7B,
    L_SHADOWOPAQUE = 0x7C,
    L_SHADOWALPHA = 0x7D,
    L_LUMPCOUNT = 128,
};

#pragma pack(push, 1)

struct TricollHeader {
    int16 flags, textureFlags, textureData, numVertices;
    uint16 numTriangles, numBevelIndices;
    int32 firstVertex;
    uint32 firstTriangle, firstNode, firstBevelIndex;
    float origin[3];
    float scale;
};
static_assert(sizeof(TricollHeader) == 44, "TricollHeader");

// Mesh as stored in R2. R1 uses the same 28 bytes, but bytes 10..11 are one
// uint16 vertex type there; R2 splits them into vertexType and cubemap.
struct MeshR2 {
    uint32 firstMeshIndex;
    uint16 numTriangles, firstVertex, numVertices;
    uint8 vertexType;
    int8 cubemap;
    uint8 styles[4];
    int16 luxelOrigin[2];
    uint8 luxelOffsetMax[2];
    uint16 materialSort;
    uint32 flags;
};
static_assert(sizeof(MeshR2) == 28, "MeshR2");

struct Sort {
    int16 textureData, lightmapHeader, cubemap;
    uint16 lastVertex;
    int32 vertexOffset;
};
static_assert(sizeof(Sort) == 12, "Sort");

struct MeshBounds {
    float origin[3], radius, extents[3], tanYaw;
};
static_assert(sizeof(MeshBounds) == 32, "MeshBounds");


struct Vec3 {
    float x, y, z;
};

#pragma pack(pop)

constexpr uint32 kIdentRBSP = 'r' | ('B' << 8) | ('S' << 16) | ('P' << 24);
constexpr uint32 kIdentSprp = 'p' | ('r' << 8) | ('p' << 16) | ('s' << 24);

struct Ctx {
    Options opt;
    Report* rep = nullptr;
    uint32 revision = 0;
    Bytes lump[128];
    uint32 version[128] = {};
    uint32 fourCC[128] = {};
    bool present[128] = {};
    uint32 origOffset[128] = {};
    bool gameLumpNeedsRebase = false;
    bool gridRegridded = false;  // rule 19 re-binned the collision grid (rule 18 padding is then not applied)

    // Rule 13c: R2 light probe refs (lump 0x68, 20 byte records) as (origin xyz, cubemap index); filled by convertLightProbeRefs before it
    // drops the trailing int32, read by convertCubemaps.
    std::vector<float> probeRefPos;
    std::vector<int32> probeRefCube;
    // Collected hard failures; thrown together by throwIfFailed().
    std::vector<std::string> failures;

    void say(const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(BSPDOWN_PRINTF, 2, 3)))
#endif
        ;
    void fail(const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(BSPDOWN_PRINTF, 2, 3)))
#endif
        ;
    void throwIfFailed(const char* stage);
};

std::string vformat(const char* fmt, va_list ap);

template <class T>
std::vector<T> view(const Bytes& b, const char* what) {
    if (b.size() % sizeof(T) != 0) {
        throw Error(std::string(what) + ": lump size " + std::to_string(b.size()) + " is not a multiple of " +
                    std::to_string(sizeof(T)));
    }
    std::vector<T> v(b.size() / sizeof(T));
    if (!v.empty()) std::memcpy(v.data(), b.data(), b.size());
    return v;
}

template <class T>
Bytes pack(const std::vector<T>& v) {
    Bytes b(v.size() * sizeof(T));
    if (!v.empty()) std::memcpy(b.data(), v.data(), b.size());
    return b;
}

template <class T>
void appendRaw(Bytes& b, const T& v) {
    size_t o = b.size();
    b.resize(o + sizeof(T));
    std::memcpy(b.data() + o, &v, sizeof(T));
}

// Stages. Each reads and writes Ctx::lump.
void convertLighting(Ctx& c);  // rule 20 (+ rules 2, 8a): world lights, probe light indices, real-time lights
void convertRealTimeLightsFill(Ctx& c);  // rule 2 fallback: 0xFF fill
void convertLightProbeRefs(Ctx& c);
void convertTricoll(Ctx& c);
void convertStaticProps(Ctx& c);
void convertVertexFrames(Ctx& c);  // rule 11, runs after convertMeshes
void convertVertexColorAlpha(Ctx& c);  // rule 22, runs right after convertVertexFrames
void convertEmitterGlowRamp(Ctx& c);  // rule 24, runs right after convertVertexColorAlpha
void namespaceMaterials(Ctx& c);  // rule 25, runs right before convertCubemaps (rule 13 names its patch materials from the result)
void convertCubemaps(Ctx& c);  // rule 13
void convertShadow(Ctx& c);  // rule 17, shadow environments / CSM tree / shadow meshes
void orderMeshes(Ctx& c);  // rule 26, runs after convertShadow (reads the final material sorts and object reference lumps 0x78 / 0x64)
void orderStaticProps(Ctx& c);  // rule 27, runs after orderMeshes (renumbers the prop ids of 0x78 / 0x64 and permutes 0x66)
void convertPhysics(Ctx& c);  // rule 12
void convertPhysicsTriangles(Ctx& c);  // rule 14, header-count-aware all-absent table
bool physicsHasWorldSolids(const Bytes& lump, std::string* why);
void convertMeshes(Ctx& c);  // clipping, cubemap split, model/mesh bounds
void convertCollisionGrid(Ctx& c);
void regridCollision(Ctx& c);  // rule 19, runs right after convertCollisionGrid
void padCollisionGrid(Ctx& c);  // rule 18, runs right after convertCollisionGrid
void reportResidualBounds(Ctx& c);

// Contents remap (docs/re/bsp_conversion.txt rule 9). Returns the R1 value for an R2 value.
uint32 remapContentsValue(uint32 r2);

// Axis aligned world box of an oriented Bounds16 (yaw about Z).
void boundsToAabb(const rtech::bsp::Bounds16Disk& b, int lo[3], int hi[3]);
rtech::bsp::Bounds16Disk boundsFromAabb(const int lo[3], const int hi[3]);

// The four vertex formats of a mesh; index = (mesh flags >> 9) & 3.
struct VtxType {
    uint32 lump;
    unsigned stride;
    bool hasLightmap;
    int tangentOffset;  // -1 if none
};
inline const VtxType kVtx[4] = {
    {L_VTX_LITFLAT, 36, true, -1},
    {L_VTX_LITBUMP, 44, true, 36},
    {L_VTX_UNLIT, 20, false, -1},
    {L_VTX_UNLITTS, 28, false, 20},
};

}  // namespace detail
}  // namespace bspdown
