// Origin: C:\Users\r3muxd\tmp\r2port\modelconv. R2 static model converter bundled in r1delta under GPL-3.0.
// Copyright (c) 2022, rexx
// Copyright (c) 2023, rexx
// Licensed under GPL-3.0-only.
// Adapted from rmdlconv/src/studio/model/mdl_52.cpp, mdl_53.cpp, studio.h,
// and optimize.h. Modified 2026-10-26 for the reverse static-model path,
// bounded parsing, and structural verification.
#include "tier0/platform.h"
#include "model_convert.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace r2port::modelconv {
namespace {

constexpr int32 kIDST = 0x54534449;
constexpr int32 kIDSV = 0x56534449;
constexpr int32 kIDCV = 0x56434449;
constexpr int32 kModelVersionR1 = 52;
constexpr int32 kModelVersionR2 = 53;
constexpr std::string_view kModelMaterialDirectory = "r2m\\";
constexpr int32 kVertexVersion = 4;
constexpr int32 kVertexColorVersion = 1;
constexpr int32 kOptimizedModelVersion = 7;
constexpr uint32 kStudioStaticProp = 0x10;
constexpr uint32 kStudioExtraWeightsOrFlexes = 0x4000;
constexpr uint32 kStudioSubdivisionSurface = 0x80000;
constexpr uint32 kStudioVVC = 0x01000000;
constexpr uint32 kStudioUV2 = 0x02000000;
constexpr uint32 kR2OnlyFlag = 0x00800000;
constexpr uint32 kR1StudioFlagMask = 0x033fffff;
// STUDIOHDR_FLAGS_USES_ENV_CUBEMAP: R1 engine.dll sub_1800B3480 turns it into model flag 0x400, and only models with it (or r_showenvcubemap)
// get their nearest cubemap sample bound in the lighting setup (sub_1800AA3B0 / sub_1800A72A0). R2 never sets it, so without it every
// converted dynamic model samples whatever cube the previous draw left bound.
constexpr int32 kStudioUsesEnvCubemap = 0x2;
constexpr size_t kMaxRecords = 1u << 20;

struct ConvertFailure final : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw ConvertFailure(message);
}

bool Range(size_t size, int64 offset, uint64 bytes) {
    return offset >= 0 && static_cast<uint64>(offset) <= size &&
           bytes <= static_cast<uint64>(size) - static_cast<uint64>(offset);
}

uint64 ArrayBytes(int32 count, size_t elementSize, std::string_view label) {
    Require(count >= 0, std::string(label) + " count is negative");
    Require(static_cast<size_t>(count) <= kMaxRecords,
            std::string(label) + " count exceeds the converter limit");
    return static_cast<uint64>(count) * elementSize;
}

template <class T>
T ReadObject(std::span<const uint8> bytes, int64 offset, std::string_view label) {
    static_assert(std::is_trivially_copyable_v<T>);
    Require(Range(bytes.size(), offset, sizeof(T)), std::string(label) + " is outside its input buffer");
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

template <class T>
void WriteObject(std::vector<uint8>& bytes, size_t offset, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    Require(Range(bytes.size(), static_cast<int64>(offset), sizeof(T)), "internal output write is out of range");
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

std::string ReadCString(std::span<const uint8> bytes, int64 offset, std::string_view label) {
    Require(offset >= 0 && static_cast<uint64>(offset) < bytes.size(),
            std::string(label) + " string offset is outside its buffer");
    const char* begin = reinterpret_cast<const char*>(bytes.data() + offset);
    const size_t remaining = bytes.size() - static_cast<size_t>(offset);
    const void* terminator = std::memchr(begin, '\0', remaining);
    Require(terminator != nullptr, std::string(label) + " string is not NUL-terminated");
    return std::string(begin, static_cast<const char*>(terminator) - begin);
}

#pragma pack(push, 4)
struct Vec3 { float v[3]; };
struct Quaternion { float v[4]; };
struct Euler { float v[3]; };
struct Matrix3x4 { float v[12]; };

struct Header53 {
    int32 id, version, checksum, nameOffset;
    char name[64];
    int32 length;
    Vec3 eyePosition, illumPosition, hullMin, hullMax, viewMin, viewMax;
    int32 flags;
    int32 numBones, boneIndex;
    int32 numBoneControllers, boneControllerIndex;
    int32 numHitboxSets, hitboxSetIndex;
    int32 numLocalAnim, localAnimIndex;
    int32 numLocalSeq, localSeqIndex;
    int32 activityListVersion, eventsIndexed;
    int32 numTextures, textureIndex;
    int32 numCdTextures, cdTextureIndex;
    int32 numSkinRef, numSkinFamilies, skinIndex;
    int32 numBodyParts, bodyPartIndex;
    int32 numLocalAttachments, localAttachmentIndex;
    int32 numLocalNodes, localNodeIndex, localNodeNameIndex;
    int32 numFlexDesc, flexDescIndex;
    int32 numFlexControllers, flexControllerIndex;
    int32 numFlexRules, flexRuleIndex;
    int32 numIkChains, ikChainIndex;
    int32 uiPanelCount, uiPanelOffset;
    int32 numLocalPoseParameters, localPoseParamIndex;
    int32 surfacePropIndex;
    int32 keyValueIndex, keyValueSize;
    int32 numLocalIkAutoPlayLocks, localIkAutoPlayLockIndex;
    float mass;
    int32 contents;
    int32 numIncludeModels, includeModelIndex;
    int32 virtualModel;
    int32 boneTableByNameIndex;
    uint8 constantDirectionalLightDot, rootLOD, numAllowedRootLODs, unusedByte;
    float defaultFadeDist;
    int32 numFlexControllerUI, flexControllerUIIndex;
    float vertAnimFixedPointScale;
    int32 surfacePropLookup;
    int32 sourceFilenameOffset;
    int32 numSrcBoneTransform, srcBoneTransformIndex;
    int32 illumPositionAttachmentIndex;
    int32 linearBoneIndex;
    int32 numBoneFlexDrivers, boneFlexDriverIndex;
    int32 perTriIndex, perTriNodeCount, perTriLeafCount, perTriVertCount;
    int32 unknownStringOffset;
    int32 vtxOffset, vvdOffset, vvcOffset, phyOffset;
    int32 vtxSize, vvdSize, vvcSize, phySize;
    int32 unknownOffset, unknownCount;
    int32 boneFollowerCount, boneFollowerOffset;
    int32 unused[60];
};

struct Header52 {
    int32 id, version, checksum;
    char name[64];
    int32 length;
    Vec3 eyePosition, illumPosition, hullMin, hullMax, viewMin, viewMax;
    int32 flags;
    int32 numBones, boneIndex;
    int32 numBoneControllers, boneControllerIndex;
    int32 numHitboxSets, hitboxSetIndex;
    int32 numLocalAnim, localAnimIndex;
    int32 numLocalSeq, localSeqIndex;
    int32 activityListVersion, eventsIndexed;
    int32 numTextures, textureIndex;
    int32 numCdTextures, cdTextureIndex;
    int32 numSkinRef, numSkinFamilies, skinIndex;
    int32 numBodyParts, bodyPartIndex;
    int32 numLocalAttachments, localAttachmentIndex;
    int32 numLocalNodes, localNodeIndex, localNodeNameIndex;
    int32 numFlexDesc, flexDescIndex;
    int32 numFlexControllers, flexControllerIndex;
    int32 numFlexRules, flexRuleIndex;
    int32 numIkChains, ikChainIndex;
    int32 numMouths, mouthIndex;
    int32 numLocalPoseParameters, localPoseParamIndex;
    int32 surfacePropIndex;
    int32 keyValueIndex, keyValueSize;
    int32 numLocalIkAutoPlayLocks, localIkAutoPlayLockIndex;
    float mass;
    int32 contents;
    int32 numIncludeModels, includeModelIndex;
    int32 virtualModel;
    int32 animBlockNameIndex;
    int32 numAnimBlocks, animBlockIndex;
    int32 animBlockModel;
    int32 boneTableByNameIndex;
    int32 vertexBase, indexBase;
    uint8 constantDirectionalLightDot, rootLOD, numAllowedRootLODs, unusedByte;
    float defaultFadeDist;
    int32 numFlexControllerUI, flexControllerUIIndex;
    float vertAnimFixedPointScale;
    int32 surfacePropLookup;
    int32 studioHdr2Index;
    int32 sourceFilenameOffset;
    int32 unused2;
};

struct Header2R1 {
    int32 numSrcBoneTransform, srcBoneTransformIndex;
    int32 illumPositionAttachmentIndex;
    float maxEyeDeflection;
    int32 linearBoneIndex;
    int32 nameIndex;
    int32 numBoneFlexDrivers, boneFlexDriverIndex;
    int32 perTriIndex, perTriNodeCount, perTriLeafCount, perTriVertCount;
    int32 unknownStringOffset;
    int32 reserved[39];
};

struct Bone53 {
    int32 nameIndex, parent, boneController[6];
    Vec3 position;
    Quaternion quaternion;
    Euler rotation;
    Vec3 scale, positionScale, rotationScale, scaleScale;
    Matrix3x4 poseToBone;
    Quaternion alignment;
    int32 flags, procedureType, procedureIndex, physicsBone;
    int32 surfacePropIndex, contents, surfacePropLookup;
    int16 unknownIndex, unknownCount;
    int32 unused[7];
};

struct Bone52 {
    int32 nameIndex, parent, boneController[6];
    Vec3 position;
    Quaternion quaternion;
    Euler rotation;
    Vec3 positionScale, rotationScale;
    Matrix3x4 poseToBone;
    Quaternion alignment;
    int32 flags, procedureType, procedureIndex, physicsBone;
    int32 surfacePropIndex, contents, surfacePropLookup;
    Vec3 scale, scaleScale;
    int32 unused;
};

struct HitboxSet { int32 nameIndex, numHitboxes, hitboxIndex; };
struct Hitbox53 {
    int32 bone, group;
    Vec3 min, max;
    int32 nameIndex, critOverride, keyValueIndex, unused[6];
};
struct Hitbox52 {
    int32 bone, group;
    Vec3 min, max;
    int32 nameIndex, unused[8];
};
struct BodyPart { int32 nameIndex, numModels, base, modelIndex; };
struct MeshVertexData { int32 modelVertexData, numLODVertices[8]; };
struct Mesh53 {
    int32 material, modelIndex, numVertices, vertexOffset;
    int32 numFlexes, flexIndex, materialType, materialParam, meshID;
    Vec3 center;
    MeshVertexData vertexLODData;
    uint64 unknownPointer;
    int32 unused[6];
};
struct Mesh52 {
    int32 material, modelIndex, numVertices, vertexOffset;
    int32 numFlexes, flexIndex, materialType, materialParam, meshID;
    Vec3 center;
    MeshVertexData vertexLODData;
    int32 unused[8];
};
struct Model53 {
    char name[64];
    int32 type;
    float boundingRadius;
    int32 numMeshes, meshIndex, numVertices, vertexIndex, tangentsIndex;
    int32 numAttachments, attachmentIndex, numEyeballs, eyeballIndex;
    int32 pad[4], colorIndex, uv2Index, unused[4];
};
struct Model52 {
    char name[64];
    int32 type;
    float boundingRadius;
    int32 numMeshes, meshIndex, numVertices, vertexIndex, tangentsIndex;
    int32 numAttachments, attachmentIndex, numEyeballs, eyeballIndex;
    int32 pad[4], colorIndex, uv2Index, unused[4];
};
struct Texture53 { int32 nameIndex, unusedFlags, used, unused[8]; };
struct Texture52 {
    int32 nameIndex, flags, used, unused1, material, clientMaterial, unused[10];
};
struct TextureDir { int32 nameIndex; };
struct Attachment {
    int32 nameIndex, flags, localBone;
    Matrix3x4 local;
    int32 unused[8];
};
struct SourceBoneTransform { int32 nameIndex; Matrix3x4 pre, post; };
struct LinearBone {
    int32 numBones, flagsIndex, parentIndex, positionIndex, quaternionIndex;
    int32 rotationIndex, poseToBoneIndex, positionScaleIndex, rotationScaleIndex;
    int32 alignmentIndex, unused[6];
};
struct PerTriHeader {
    int16 version, unknown;
    Vec3 min, max;
    int32 unused[8];
};

struct VVDHeader {
    int32 id, version, checksum, numLODs, numLODVertices[8];
    int32 numFixups, fixupTableStart, vertexDataStart, tangentDataStart;
};
struct VVCHeader {
    int32 id, version, checksum, numLODs, numLODVertices[8];
    int32 colorDataStart, uv2DataStart;
};

struct AnimDesc53 {
    int32 basePtr, nameIndex;
    float fps;
    int32 flags, numFrames, numMovements, movementIndex, frameMovementIndex;
    int32 animIndex, numIkRules, ikRuleIndex, numLocalHierarchy, localHierarchyIndex;
    int32 sectionIndex, sectionFrames, unused[8];
};
struct Sequence53 {
    int32 basePtr, labelIndex, activityNameIndex, flags, activity, activityWeight;
    int32 numEvents, eventIndex;
    Vec3 bbMin, bbMax;
    int32 numBlends, animIndexIndex, movementIndex, groupSize[2], paramIndex[2];
    float paramStart[2], paramEnd[2];
    int32 paramParent;
    float fadeInTime, fadeOutTime;
    int32 localEntryNode, localExitNode, nodeFlags;
    float entryPhase, exitPhase, lastFrame;
    int32 nextSequence, pose, numIkRules, numAutoLayers, autoLayerIndex;
    int32 weightListIndex, poseKeyIndex, numIkLocks, ikLockIndex;
    int32 keyValueIndex, keyValueSize, cyclePoseIndex, activityModifierIndex;
    int32 numActivityModifiers, ikResetMask, unknown1, unused[8];
};
struct VVDVertex {
    float weights[3];
    uint8 bones[3];
    int8 numBones;
    Vec3 position, normal;
    float texcoord[2];
};
struct VVDFixup { int32 lod, sourceVertexID, numVertices; };

#pragma pack(push, 1)
struct VTXHeader {
    int32 version, vertexCacheSize;
    uint16 maxBonesPerStrip, maxBonesPerFace;
    int32 maxBonesPerVertex, checksum, numLODs, materialReplacementListOffset;
    int32 numBodyParts, bodyPartOffset;
};
struct VTXVertex {
    uint8 boneWeightIndex[3], numBones;
    uint16 originalMeshVertexID;
    int8 boneID[3];
};
struct VTXStrip {
    int32 numIndices, indexOffset, numVertices, vertexOffset;
    int16 numBones;
    uint8 flags;
    int32 numBoneStateChanges, boneStateChangeOffset;
    int32 numTopologyIndices, topologyOffset;
};
struct VTXStripGroup {
    int32 numVertices, vertexOffset, numIndices, indexOffset, numStrips, stripOffset;
    uint8 flags;
    int32 numTopologyIndices, topologyOffset;
};
struct VTXMesh { int32 numStripGroups, stripGroupOffset; uint8 flags; };
struct VTXLOD { int32 numMeshes, meshOffset; float switchPoint; };
struct VTXModel { int32 numLODs, lodOffset; };
struct VTXBodyPart { int32 numModels, modelOffset; };
struct VTXMaterialReplacementList { int32 numReplacements, replacementOffset; };
struct VTXMaterialReplacement { int16 materialID; int32 nameOffset; };
#pragma pack(pop)
#pragma pack(pop)

static_assert(sizeof(Vec3) == 12);
static_assert(sizeof(Header53) == 716);
static_assert(sizeof(Header52) == 412);
static_assert(offsetof(Header52, studioHdr2Index) == 400);
static_assert(offsetof(Header52, sourceFilenameOffset) == 404);
static_assert(sizeof(Header2R1) == 208);
static_assert(sizeof(Bone53) == 244);
static_assert(sizeof(Bone52) == 216);
static_assert(sizeof(Hitbox53) == 68);
static_assert(sizeof(HitboxSet) == 12);
static_assert(sizeof(BodyPart) == 16);
static_assert(sizeof(MeshVertexData) == 36);
static_assert(sizeof(Model53) == 148);
static_assert(sizeof(Model52) == 148);
static_assert(sizeof(Mesh53) == 116);
static_assert(sizeof(Mesh52) == 116);
static_assert(sizeof(Texture53) == 44);
static_assert(sizeof(Texture52) == 64);
static_assert(sizeof(Attachment) == 92);
static_assert(sizeof(VVDHeader) == 64);
static_assert(sizeof(VVDVertex) == 48);
static_assert(sizeof(VVCHeader) == 56);
static_assert(sizeof(VTXHeader) == 36);
static_assert(sizeof(VTXVertex) == 9);
static_assert(sizeof(VTXStrip) == 35);
static_assert(sizeof(VTXStripGroup) == 33);
static_assert(sizeof(AnimDesc53) == 92);
static_assert(sizeof(Sequence53) == 232);

struct AnimDesc52 {
    int32 basePtr, nameIndex;
    float fps;
    int32 flags, numFrames, numMovements, movementIndex, ikRuleZeroFrameIndex, frameMovementIndex;
    int32 unused1[4];
    int32 animBlock, animIndex, numIkRules, ikRuleIndex, animBlockIkRuleIndex;
    int32 numLocalHierarchy, localHierarchyIndex, sectionIndex, sectionFrames;
    int16 zeroFrameSpan, zeroFrameCount;
    int32 zeroFrameIndex;
    float zeroFrameStallTime;
};
struct Sequence52 {
    int32 basePtr, labelIndex, activityNameIndex, flags, activity, activityWeight;
    int32 numEvents, eventIndex;
    Vec3 bbMin, bbMax;
    int32 numBlends, animIndexIndex, movementIndex, groupSize[2], paramIndex[2];
    float paramStart[2], paramEnd[2];
    int32 paramParent;
    float fadeInTime, fadeOutTime;
    int32 localEntryNode, localExitNode, nodeFlags;
    float entryPhase, exitPhase, lastFrame;
    int32 nextSequence, pose, numIkRules, numAutoLayers, autoLayerIndex;
    int32 weightListIndex, poseKeyIndex, numIkLocks, ikLockIndex;
    int32 keyValueIndex, keyValueSize, cyclePoseIndex, activityModifierIndex;
    int32 numActivityModifiers, ikResetMask, unknown1, unused[3];
};
static_assert(sizeof(AnimDesc52) == 100);
static_assert(sizeof(Sequence52) == 212);

void AppendAlignment(std::vector<uint8>& bytes, size_t alignment) {
    while ((bytes.size() % alignment) != 0) bytes.push_back(0);
}

int32 AppendBytes(std::vector<uint8>& output, const void* data, size_t size, size_t alignment = 4) {
    AppendAlignment(output, alignment);
    Require(output.size() <= static_cast<size_t>(std::numeric_limits<int32>::max()),
            "converted model exceeds the 32-bit offset limit");
    const auto result = static_cast<int32>(output.size());
    if (size != 0) {
        const auto* begin = static_cast<const uint8*>(data);
        output.insert(output.end(), begin, begin + size);
    }
    return result;
}

int32 AppendZeroBytes(std::vector<uint8>& output, size_t size, size_t alignment = 4) {
    AppendAlignment(output, alignment);
    Require(output.size() <= static_cast<size_t>(std::numeric_limits<int32>::max()) &&
            size <= static_cast<size_t>(std::numeric_limits<int32>::max()) - output.size(),
            "converted model exceeds the 32-bit offset limit");
    const auto result = static_cast<int32>(output.size());
    output.resize(output.size() + size, 0);
    return result;
}

int32 AppendString(std::vector<uint8>& output, const std::string& value) {
    return AppendBytes(output, value.c_str(), value.size() + 1, 1);
}

void StoreRelativeString(std::vector<uint8>& output, size_t recordOffset,
                         size_t fieldOffset, const std::string& value) {
    const auto stringOffset = AppendString(output, value);
    const auto relative = static_cast<int64>(stringOffset) - static_cast<int64>(recordOffset);
    Require(relative >= std::numeric_limits<int32>::min() && relative <= std::numeric_limits<int32>::max(),
            "converted string-relative offset overflows");
    WriteObject(output, recordOffset + fieldOffset, static_cast<int32>(relative));
}

std::string SourceRecordString(std::span<const uint8> mdl, size_t recordOffset,
                               int32 relative, std::string_view label, bool required = true) {
    if (relative == 0 && !required) return {};
    Require(relative != 0, std::string(label) + " has a null string offset");
    return ReadCString(mdl, static_cast<int64>(recordOffset) + relative, label);
}

std::string SourceGlobalString(std::span<const uint8> mdl, int32 offset,
                               std::string_view label, bool required = true) {
    if (offset == 0 && !required) return {};
    Require(offset != 0, std::string(label) + " has a null string offset");
    return ReadCString(mdl, offset, label);
}

void CheckArray(std::span<const uint8> bytes, int32 offset, int32 count,
                size_t elementSize, std::string_view label, bool requiredWhenNonEmpty = true) {
    const auto total = ArrayBytes(count, elementSize, label);
    if (count == 0) return;
    Require(offset != 0 || !requiredWhenNonEmpty, std::string(label) + " has a null array offset");
    Require(Range(bytes.size(), offset, total), std::string(label) + " array is outside its buffer");
}

std::span<const uint8> EmbeddedOrExternal(std::span<const uint8> mdl,
                                                  int32 offset, int32 size,
                                                  std::span<const uint8> external,
                                                  std::string_view label) {
    Require(size >= 0, std::string(label) + " size is negative");
    if (size > 0) {
        Require(Range(mdl.size(), offset, static_cast<uint64>(size)),
                std::string(label) + " embedded section is outside the R2 MDL");
        return mdl.subspan(static_cast<size_t>(offset), static_cast<size_t>(size));
    }
    return external;
}

void CopyAndSetChecksum(std::span<const uint8> source, std::vector<uint8>& target,
                        size_t checksumOffset, int32 expectedChecksum,
                        std::string_view label) {
    Require(!source.empty(), std::string(label) + " companion is missing");
    Require(Range(source.size(), 0, checksumOffset + sizeof(int32)),
            std::string(label) + " is too short to contain a checksum");
    const int32 checksum = ReadObject<int32>(source, static_cast<int64>(checksumOffset), label);
    Require(checksum == expectedChecksum, std::string(label) + " checksum does not match the R2 MDL");
    target.assign(source.begin(), source.end());
    std::memcpy(target.data() + checksumOffset, &expectedChecksum, sizeof(expectedChecksum));
}

uint32 MaxLODVertices(const VVDHeader& hdr) {
    uint32 count = 0;
    for (int32 i = 0; i < hdr.numLODs; ++i) {
        Require(hdr.numLODVertices[i] >= 0, "VVD LOD vertex count is negative");
        count = std::max(count, static_cast<uint32>(hdr.numLODVertices[i]));
    }
    return count;
}

VVDHeader ValidateVVD(std::span<const uint8> vvd, int32 checksum) {
    const auto hdr = ReadObject<VVDHeader>(vvd, 0, "VVD header");
    Require(hdr.id == kIDSV && hdr.version == kVertexVersion,
            "unsupported VVD identifier or version; expected IDSV version 4");
    Require(hdr.checksum == checksum, "VVD checksum does not match MDL");
    Require(hdr.numLODs > 0 && hdr.numLODs <= 8, "VVD LOD count is outside 1..8");
    for (const auto count : hdr.numLODVertices)
        Require(count >= 0, "VVD LOD vertex count is negative");
    Require(hdr.numFixups >= 0, "VVD fixup count is negative");
    if (hdr.numFixups != 0) {
        Require(hdr.fixupTableStart >= static_cast<int32>(sizeof(VVDHeader)),
                "VVD fixup table overlaps its header");
        CheckArray(vvd, hdr.fixupTableStart, hdr.numFixups, sizeof(VVDFixup), "VVD fixup table");
    }
    const auto vertices = MaxLODVertices(hdr);
    Require(vertices != 0, "VVD has no vertices");
    Require(hdr.vertexDataStart >= static_cast<int32>(sizeof(VVDHeader)) &&
            Range(vvd.size(), hdr.vertexDataStart, static_cast<uint64>(vertices) * sizeof(VVDVertex)),
            "VVD vertex data is outside its buffer");
    Require(hdr.tangentDataStart >= 0 &&
            Range(vvd.size(), hdr.tangentDataStart, static_cast<uint64>(vertices) * 16),
            "VVD tangent data is outside its buffer");
    for (int32 i = 0; i < hdr.numFixups; ++i) {
        const auto fix = ReadObject<VVDFixup>(vvd,
            hdr.fixupTableStart + static_cast<int64>(i) * sizeof(VVDFixup), "VVD fixup");
        Require(fix.lod >= 0 && fix.lod < hdr.numLODs &&
                fix.sourceVertexID >= 0 && fix.numVertices >= 0,
                "VVD fixup contains a negative or out-of-range field");
        Require(static_cast<uint64>(fix.sourceVertexID) +
                    static_cast<uint64>(fix.numVertices) <= vertices,
                "VVD fixup references vertices outside the vertex block");
    }
    for (uint32 i = 0; i < vertices; ++i) {
        const auto vertex = ReadObject<VVDVertex>(vvd,
            hdr.vertexDataStart + static_cast<int64>(i) * sizeof(VVDVertex), "VVD vertex");
        Require(vertex.numBones >= 0 && vertex.numBones <= 3,
                "VVD vertex uses an unsupported bone influence count");
    }
    return hdr;
}

void ValidateVVC(std::span<const uint8> vvc, const VVDHeader& vvd,
                 int32 checksum, uint32 mdlFlags) {
    const auto hdr = ReadObject<VVCHeader>(vvc, 0, "VVC header");
    Require(hdr.id == kIDCV && hdr.version == kVertexColorVersion,
            "unsupported VVC identifier or version; expected IDCV version 1");
    Require(hdr.checksum == checksum, "VVC checksum does not match MDL");
    Require(hdr.numLODs == vvd.numLODs, "VVC LOD count does not match VVD");
    for (int32 i = 0; i < 8; ++i) {
        Require(hdr.numLODVertices[i] >= 0, "VVC LOD vertex count is negative");
        Require(hdr.numLODVertices[i] == vvd.numLODVertices[i],
                "VVC LOD vertex counts do not match VVD");
    }
    const auto vertices = MaxLODVertices(vvd);
    if ((mdlFlags & kStudioVVC) != 0)
        Require(hdr.colorDataStart != 0, "MDL requires vertex colors but VVC has no color data");
    if ((mdlFlags & kStudioUV2) != 0)
        Require(hdr.uv2DataStart != 0, "MDL requires secondary UVs but VVC has no UV2 data");
    if (hdr.colorDataStart != 0) {
        Require(hdr.colorDataStart >= static_cast<int32>(sizeof(VVCHeader)) &&
                Range(vvc.size(), hdr.colorDataStart, static_cast<uint64>(vertices) * 4),
                "VVC color data is outside its buffer");
    }
    if (hdr.uv2DataStart != 0) {
        Require(hdr.uv2DataStart >= static_cast<int32>(sizeof(VVCHeader)) &&
                Range(vvc.size(), hdr.uv2DataStart, static_cast<uint64>(vertices) * 8),
                "VVC secondary-UV data is outside its buffer");
    }
}

void ValidatePHY(std::span<const uint8> phy) {
    const auto headerSize = ReadObject<int32>(phy, 0, "PHY header size");
    const auto solidCount = ReadObject<int32>(phy, 8, "PHY solid count");
    Require(headerSize == 16, "unsupported PHY header size; R1 requires 16");
    Require(solidCount > 0 && static_cast<size_t>(solidCount) <= kMaxRecords,
            "PHY solid count is invalid");
    size_t offset = 16;
    for (int32 i = 0; i < solidCount; ++i) {
        const auto solidSize = ReadObject<int32>(phy, static_cast<int64>(offset), "PHY solid size");
        Require(solidSize > 0 && Range(phy.size(), static_cast<int64>(offset) + 4,
                                      static_cast<uint64>(solidSize)),
                "PHY solid is outside its companion file");
        const auto solidOffset = offset + 4;
        const auto magic = ReadObject<uint32>(phy, static_cast<int64>(solidOffset), "PHY solid format");
        if (magic == 0x59485056u) { // VPHY
            Require(solidSize >= 28, "VPHY solid is shorter than its header");
            const auto modelType = ReadObject<uint16>(phy,
                static_cast<int64>(solidOffset + 6), "VPHY model type");
            const auto surfaceSize = ReadObject<int32>(phy,
                static_cast<int64>(solidOffset + 8), "VPHY surface size");
            Require(modelType == 0 && surfaceSize >= 0 &&
                    static_cast<uint64>(surfaceSize) + 28 <= static_cast<uint64>(solidSize),
                    "unsupported VPHY model type or surface-data range");
        } else {
            Require(solidSize >= 48, "legacy PHY solid is shorter than its format tag");
            const auto tag = ReadObject<uint32>(phy,
                static_cast<int64>(solidOffset + 44), "legacy PHY format tag");
            Require(tag == 0 || tag == 0x53505649u || tag == 0x49565053u,
                    "unsupported legacy PHY solid format");
        }
        offset += 4 + static_cast<size_t>(solidSize);
    }
}
int64 RelativeAbsolute(size_t base, int32 relative, std::string_view label) {
    const auto result = static_cast<int64>(base) + relative;
    Require(result >= 0 && static_cast<uint64>(result) <= std::numeric_limits<int32>::max(),
            std::string(label) + " relative offset is invalid");
    return result;
}

int64 ArrayOffset(std::span<const uint8> bytes, size_t base,
                         int32 relative, int32 count, size_t elementSize,
                         std::string_view label) {
    if (count != 0) Require(relative != 0, std::string(label) + " has a null relative offset");
    const auto offset = RelativeAbsolute(base, relative, label);
    CheckArray(bytes, static_cast<int32>(offset), count, elementSize, label);
    return offset;
}

// R1 and R2 both use optimized-model version 7. Its top-level header arrays
// are absolute, while each nested array offset is relative to its owning record.
void ValidateVTX(std::span<const uint8> vtx, std::span<const uint8> mdlBytes,
                 const Header52& mdl) {
    const VTXHeader hdr = ReadObject<VTXHeader>(vtx, 0, "VTX header");
    Require(hdr.version == kOptimizedModelVersion, "unsupported VTX version; expected version 7");
    Require(hdr.checksum == mdl.checksum, "VTX checksum does not match MDL");
    Require(hdr.numLODs > 0 && hdr.numLODs <= 8, "VTX LOD count is outside 1..8");
    Require(hdr.numBodyParts == mdl.numBodyParts, "VTX bodypart count does not match MDL");
    CheckArray(vtx, hdr.bodyPartOffset, hdr.numBodyParts, sizeof(VTXBodyPart), "VTX bodypart array");

    if (hdr.materialReplacementListOffset != 0) {
        CheckArray(vtx, hdr.materialReplacementListOffset, hdr.numLODs, sizeof(VTXMaterialReplacementList),
                   "VTX material replacement lists");
        for (int32 lodIndex = 0; lodIndex < hdr.numLODs; ++lodIndex) {
            const auto listOffset = static_cast<size_t>(hdr.materialReplacementListOffset) +
                                    static_cast<size_t>(lodIndex) * sizeof(VTXMaterialReplacementList);
            const auto list = ReadObject<VTXMaterialReplacementList>(vtx, listOffset, "VTX material replacement list");
            const auto entriesOffset = ArrayOffset(vtx, listOffset, list.replacementOffset, list.numReplacements,
                                                    sizeof(VTXMaterialReplacement), "VTX material replacements");
            for (int32 i = 0; i < list.numReplacements; ++i) {
                const auto entryOffset = static_cast<size_t>(entriesOffset) +
                                         static_cast<size_t>(i) * sizeof(VTXMaterialReplacement);
                const auto entry = ReadObject<VTXMaterialReplacement>(vtx, entryOffset, "VTX material replacement");
                if (entry.nameOffset != 0)
                    (void)ReadCString(vtx, RelativeAbsolute(entryOffset, entry.nameOffset, "VTX material replacement name"),
                                      "VTX material replacement name");
            }
        }
    }

    for (int32 bodyIndex = 0; bodyIndex < hdr.numBodyParts; ++bodyIndex) {
        const auto vtxBodyOffset = static_cast<size_t>(hdr.bodyPartOffset) +
                                   static_cast<size_t>(bodyIndex) * sizeof(VTXBodyPart);
        const auto vtxBody = ReadObject<VTXBodyPart>(vtx, vtxBodyOffset, "VTX bodypart");
        const auto mdlBodyOffset = static_cast<size_t>(mdl.bodyPartIndex) +
                                   static_cast<size_t>(bodyIndex) * sizeof(BodyPart);
        const auto mdlBody = ReadObject<BodyPart>(mdlBytes, mdlBodyOffset, "R1 bodypart");
        Require(vtxBody.numModels == mdlBody.numModels, "VTX model count does not match MDL bodypart");
        const auto vtxModelsOffset = ArrayOffset(vtx, vtxBodyOffset, vtxBody.modelOffset, vtxBody.numModels,
                                                 sizeof(VTXModel), "VTX model array");
        const auto mdlModelsOffset = RelativeAbsolute(mdlBodyOffset, mdlBody.modelIndex, "R1 model array");
        CheckArray(mdlBytes, static_cast<int32>(mdlModelsOffset), mdlBody.numModels, sizeof(Model52),
                   "R1 model array");

        for (int32 modelIndex = 0; modelIndex < vtxBody.numModels; ++modelIndex) {
            const auto vtxModelOffset = static_cast<size_t>(vtxModelsOffset) +
                                        static_cast<size_t>(modelIndex) * sizeof(VTXModel);
            const auto vtxModel = ReadObject<VTXModel>(vtx, vtxModelOffset, "VTX model");
            const auto mdlModelOffset = static_cast<size_t>(mdlModelsOffset) +
                                        static_cast<size_t>(modelIndex) * sizeof(Model52);
            const auto mdlModel = ReadObject<Model52>(mdlBytes, mdlModelOffset, "R1 model");
            Require(vtxModel.numLODs >= 0 && vtxModel.numLODs <= hdr.numLODs,
                    "VTX model declares an invalid LOD count");
            const auto lodsOffset = ArrayOffset(vtx, vtxModelOffset, vtxModel.lodOffset, vtxModel.numLODs,
                                                sizeof(VTXLOD), "VTX LOD array");
            const auto meshesOffset = RelativeAbsolute(mdlModelOffset, mdlModel.meshIndex, "R1 mesh array");
            CheckArray(mdlBytes, static_cast<int32>(meshesOffset), mdlModel.numMeshes, sizeof(Mesh52),
                       "R1 mesh array");

            for (int32 lodIndex = 0; lodIndex < vtxModel.numLODs; ++lodIndex) {
                const auto lodOffset = static_cast<size_t>(lodsOffset) +
                                       static_cast<size_t>(lodIndex) * sizeof(VTXLOD);
                const auto lod = ReadObject<VTXLOD>(vtx, lodOffset, "VTX LOD");
                Require(lod.numMeshes >= 0 && lod.numMeshes <= mdlModel.numMeshes,
                        "VTX LOD mesh count exceeds its MDL model");
                const auto vtxMeshesOffset = ArrayOffset(vtx, lodOffset, lod.meshOffset, lod.numMeshes,
                                                         sizeof(VTXMesh), "VTX mesh array");

                for (int32 meshIndex = 0; meshIndex < lod.numMeshes; ++meshIndex) {
                    const auto vtxMeshOffset = static_cast<size_t>(vtxMeshesOffset) +
                                               static_cast<size_t>(meshIndex) * sizeof(VTXMesh);
                    const auto vtxMesh = ReadObject<VTXMesh>(vtx, vtxMeshOffset, "VTX mesh");
                    const auto mdlMeshOffset = static_cast<size_t>(meshesOffset) +
                                               static_cast<size_t>(meshIndex) * sizeof(Mesh52);
                    const auto mdlMesh = ReadObject<Mesh52>(mdlBytes, mdlMeshOffset, "R1 mesh");
                    const auto groupsOffset = ArrayOffset(vtx, vtxMeshOffset, vtxMesh.stripGroupOffset,
                                                          vtxMesh.numStripGroups, sizeof(VTXStripGroup),
                                                          "VTX stripgroup array");

                    for (int32 groupIndex = 0; groupIndex < vtxMesh.numStripGroups; ++groupIndex) {
                        const auto groupOffset = static_cast<size_t>(groupsOffset) +
                                                 static_cast<size_t>(groupIndex) * sizeof(VTXStripGroup);
                        const auto group = ReadObject<VTXStripGroup>(vtx, groupOffset, "VTX stripgroup");
                        Require((group.flags & 0x05) == 0, "VTX stripgroup contains unsupported flex data");
                        const auto verticesOffset = ArrayOffset(vtx, groupOffset, group.vertexOffset, group.numVertices,
                                                                sizeof(VTXVertex), "VTX stripgroup vertices");
                        const auto indicesOffset = ArrayOffset(vtx, groupOffset, group.indexOffset, group.numIndices,
                                                               sizeof(uint16), "VTX stripgroup indices");
                        const auto stripsOffset = ArrayOffset(vtx, groupOffset, group.stripOffset, group.numStrips,
                                                              sizeof(VTXStrip), "VTX strips");
                        const auto topologyOffset = ArrayOffset(vtx, groupOffset, group.topologyOffset,
                                                               group.numTopologyIndices, sizeof(uint16),
                                                               "VTX topology indices");

                        for (int32 i = 0; i < group.numIndices; ++i) {
                            const auto index = ReadObject<uint16>(vtx,
                                indicesOffset + static_cast<int64>(i) * sizeof(uint16), "VTX index");
                            Require(index < group.numVertices, "VTX index exceeds stripgroup vertex count");
                        }
                        for (int32 i = 0; i < group.numVertices; ++i) {
                            const auto vertex = ReadObject<VTXVertex>(vtx,
                                verticesOffset + static_cast<int64>(i) * sizeof(VTXVertex), "VTX vertex");
                            Require(vertex.numBones <= 3, "VTX vertex uses more than three bones");
                            Require(vertex.originalMeshVertexID < mdlMesh.numVertices,
                                    "VTX vertex references outside its MDL mesh");
                        }
                        for (int32 i = 0; i < group.numStrips; ++i) {
                            const auto stripOffset = static_cast<size_t>(stripsOffset) +
                                                     static_cast<size_t>(i) * sizeof(VTXStrip);
                            const auto strip = ReadObject<VTXStrip>(vtx, stripOffset, "VTX strip");
                            Require(strip.numIndices >= 0 && strip.indexOffset >= 0 &&
                                    static_cast<uint64>(strip.indexOffset) +
                                        static_cast<uint64>(strip.numIndices) <=
                                        static_cast<uint64>(group.numIndices),
                                    "VTX strip index range exceeds its stripgroup");
                            Require(strip.numVertices >= 0 && strip.vertexOffset >= 0 &&
                                    static_cast<uint64>(strip.vertexOffset) +
                                        static_cast<uint64>(strip.numVertices) <=
                                        static_cast<uint64>(group.numVertices),
                                    "VTX strip vertex range exceeds its stripgroup");
                            Require(strip.numBones >= 0 && strip.numBoneStateChanges >= 0 &&
                                    strip.numTopologyIndices >= 0, "VTX strip has a negative count");
                            ArrayOffset(vtx, stripOffset, strip.boneStateChangeOffset,
                                        strip.numBoneStateChanges, 8, "VTX bone-state changes");
                            if (strip.numTopologyIndices != 0) {
                                Require(strip.topologyOffset >= 0 &&
                                        static_cast<uint64>(strip.topologyOffset) +
                                            static_cast<uint64>(strip.numTopologyIndices) <=
                                            static_cast<uint64>(group.numTopologyIndices),
                                        "VTX strip topology range exceeds its stripgroup");
                            }
                        }
                        (void)topologyOffset;
                    }
                }
            }
        }
    }
}

int32 AppendMappedBone(std::span<const uint8> source, size_t sourceIndex,
                              std::vector<uint8>& output, int32 destinationIndex, bool degraded) {
    const Bone53 in = ReadObject<Bone53>(source, sourceIndex, "R2 bone");
    Require(degraded || in.procedureType == 0, "unsupported procedural bone; static conversion accepts only ordinary bones");
    Bone52 out{};
    out.parent = in.parent;
    if (degraded)
        std::fill(std::begin(out.boneController), std::end(out.boneController), -1);
    else
        std::copy(std::begin(in.boneController), std::end(in.boneController), std::begin(out.boneController));
    out.position = in.position;
    out.quaternion = in.quaternion;
    out.rotation = in.rotation;
    out.positionScale = in.positionScale;
    out.rotationScale = in.rotationScale;
    out.poseToBone = in.poseToBone;
    out.scale = in.scale;
    out.scaleScale = in.scaleScale;
    out.alignment = in.alignment;
    out.flags = degraded ? (in.flags & ~0x4) : in.flags;   // BONE_ALWAYS_PROCEDURAL needs procedure data
    out.procedureType = 0;
    out.procedureIndex = 0;
    out.physicsBone = in.physicsBone;
    out.contents = in.contents;
    out.surfacePropLookup = 0;
    WriteObject(output, static_cast<size_t>(destinationIndex), out);
    StoreRelativeString(output, static_cast<size_t>(destinationIndex), offsetof(Bone52, nameIndex),
                        SourceRecordString(source, sourceIndex, in.nameIndex, "bone name"));
    StoreRelativeString(output, static_cast<size_t>(destinationIndex), offsetof(Bone52, surfacePropIndex),
                        SourceRecordString(source, sourceIndex, in.surfacePropIndex, "bone surface property", false));
    return destinationIndex;
}

void AppendMappedHitboxes(std::span<const uint8> source, const Header53& in,
                          std::vector<uint8>& output, Header52& out) {
    if (in.numHitboxSets == 0) {
        out.hitboxSetIndex = 0;
        return;
    }
    CheckArray(source, in.hitboxSetIndex, in.numHitboxSets, sizeof(HitboxSet), "R2 hitbox-set array");
    const auto setsOffset = AppendZeroBytes(output, static_cast<size_t>(in.numHitboxSets) * sizeof(HitboxSet));
    out.hitboxSetIndex = setsOffset;
    for (int32 i = 0; i < in.numHitboxSets; ++i) {
        const auto srcSetOffset = static_cast<size_t>(in.hitboxSetIndex) + static_cast<size_t>(i) * sizeof(HitboxSet);
        const auto srcSet = ReadObject<HitboxSet>(source, srcSetOffset, "R2 hitbox set");
        const auto dstSetOffset = static_cast<size_t>(setsOffset) + static_cast<size_t>(i) * sizeof(HitboxSet);
        HitboxSet dstSet{0, srcSet.numHitboxes, 0};
        const auto sourceBoxesOffset = ArrayOffset(source, srcSetOffset, srcSet.hitboxIndex,
                                                   srcSet.numHitboxes, sizeof(Hitbox53), "R2 hitbox array");
        WriteObject(output, dstSetOffset, dstSet);
        StoreRelativeString(output, dstSetOffset, offsetof(HitboxSet, nameIndex),
                            SourceRecordString(source, srcSetOffset, srcSet.nameIndex, "hitbox-set name"));
        dstSet.nameIndex = ReadObject<int32>(output, dstSetOffset + offsetof(HitboxSet, nameIndex), "hitbox-set name offset");
        if (srcSet.numHitboxes == 0) continue;
        const auto dstBoxesOffset = AppendZeroBytes(output, static_cast<size_t>(srcSet.numHitboxes) * sizeof(Hitbox52));
        dstSet.hitboxIndex = static_cast<int32>(dstBoxesOffset - dstSetOffset);
        WriteObject(output, dstSetOffset, dstSet);
        for (int32 j = 0; j < srcSet.numHitboxes; ++j) {
            const auto srcBoxOffset = static_cast<size_t>(sourceBoxesOffset) +
                                      static_cast<size_t>(j) * sizeof(Hitbox53);
            const auto srcBox = ReadObject<Hitbox53>(source, srcBoxOffset, "R2 hitbox");
            Hitbox52 dstBox{};
            dstBox.bone = srcBox.bone;
            dstBox.group = srcBox.group;
            dstBox.min = srcBox.min;
            dstBox.max = srcBox.max;
            const auto dstBoxOffset = static_cast<size_t>(dstBoxesOffset) + static_cast<size_t>(j) * sizeof(Hitbox52);
            WriteObject(output, dstBoxOffset, dstBox);
            StoreRelativeString(output, dstBoxOffset, offsetof(Hitbox52, nameIndex),
                                SourceRecordString(source, srcBoxOffset, srcBox.nameIndex, "hitbox name", false));
        }
    }
}

void AppendMappedTextures(std::span<const uint8> source, const Header53& in,
                          std::vector<uint8>& output, Header52& out) {
    if (in.numTextures == 0) {
        out.textureIndex = 0;
    } else {
        CheckArray(source, in.textureIndex, in.numTextures, sizeof(Texture53), "R2 texture array");
        const auto destination = AppendZeroBytes(output, static_cast<size_t>(in.numTextures) * sizeof(Texture52));
        out.textureIndex = destination;
        for (int32 i = 0; i < in.numTextures; ++i) {
            const auto srcOffset = static_cast<size_t>(in.textureIndex) + static_cast<size_t>(i) * sizeof(Texture53);
            const auto src = ReadObject<Texture53>(source, srcOffset, "R2 texture");
            Texture52 dst{};
            dst.flags = src.unusedFlags;
            dst.used = src.used;
            const auto dstOffset = static_cast<size_t>(destination) + static_cast<size_t>(i) * sizeof(Texture52);
            WriteObject(output, dstOffset, dst);
            StoreRelativeString(output, dstOffset, offsetof(Texture52, nameIndex),
                                SourceRecordString(source, srcOffset, src.nameIndex, "texture name"));
        }
    }
    // Every material of a converted model is renamed into the "r2m/" namespace so the provider can
    // serve it with a model shader (an R2 world material is LightmappedGeneric, which crashes R1's
    // studio renderer on entities) without clobbering the world material of the same name.
    if (in.numCdTextures == 0) {
        const auto destination = AppendZeroBytes(output, sizeof(TextureDir));
        out.cdTextureIndex = destination;
        out.numCdTextures = 1;
        WriteObject(output, static_cast<size_t>(destination), AppendString(output, std::string(kModelMaterialDirectory)));
    } else {
        CheckArray(source, in.cdTextureIndex, in.numCdTextures, sizeof(TextureDir), "R2 texture-directory array");
        const auto destination = AppendZeroBytes(output, static_cast<size_t>(in.numCdTextures) * sizeof(TextureDir));
        out.cdTextureIndex = destination;
        for (int32 i = 0; i < in.numCdTextures; ++i) {
            const auto src = ReadObject<TextureDir>(source, in.cdTextureIndex + static_cast<int64>(i) * sizeof(TextureDir), "R2 texture directory");
            auto text = SourceGlobalString(source, src.nameIndex, "texture-directory name");
            while (!text.empty() && (text.front() == '/' || text.front() == '\\')) text.erase(text.begin());
            const auto stringOffset = AppendString(output, std::string(kModelMaterialDirectory) + text);
            WriteObject(output, static_cast<size_t>(destination) + static_cast<size_t>(i) * sizeof(TextureDir), stringOffset);
        }
    }
}

// Rotating props. R2 spins these with script_mover_lightweight rotators (rotate_forever_speed degrees per second about
// the mover's local X axis, props linked by link_guid); R1 has no such entity, so the converted model carries one
// looping rotation sequence per (axis, speed) the 20 maps use and the entity rewrite sets DefaultAnim to its name.
// Label: r2spin_<p|n><x|y|z>_<degrees per second, 'p' for a decimal point>; the axis is in model space (the mover
// axis taken through the prop's own angles). The table is generated from the 20 maps' *_script.ent files by
// maps/homestead/spintable.py; the entity rewrite derives the same labels (entity_rewrite.cpp, SpinSequenceName).
struct SpinVariant {
    const char* label;
    int axis;       // 0 = X (roll), 1 = Y (pitch), 2 = Z (yaw)
    float direction;
    float dps;
};
struct SpinModel {
    const char* name;   // MDL internal name, "models/" prefix removed, lower case
    std::vector<SpinVariant> variants;
};
const std::vector<SpinModel>& SpinModels() {
    static const std::vector<SpinModel> table = {
    {"fixtures/fan_ceiling01.mdl", {{"r2spin_nx_225", 0, -1.0f, 225.0f}, {"r2spin_nz_150", 2, -1.0f, 150.0f}, {"r2spin_px_105", 0, 1.0f, 105.0f}, {"r2spin_px_180", 0, 1.0f, 180.0f}, {"r2spin_px_30", 0, 1.0f, 30.0f}, {"r2spin_px_60", 0, 1.0f, 60.0f}, {"r2spin_py_15", 1, 1.0f, 15.0f}}},
    {"homestead/homestead_wind_turbine.mdl", {{"r2spin_nz_50", 2, -1.0f, 50.0f}}},
    {"imc_base/imc_fan_large_01.mdl", {{"r2spin_nx_100", 0, -1.0f, 100.0f}, {"r2spin_nx_120", 0, -1.0f, 120.0f}, {"r2spin_nx_25", 0, -1.0f, 25.0f}, {"r2spin_pz_75", 2, 1.0f, 75.0f}, {"r2spin_pz_90", 2, 1.0f, 90.0f}}},
    {"imc_base/thumper_generator_center_bit_01.mdl", {{"r2spin_ny_270", 1, -1.0f, 270.0f}}},
    {"levels_terrain/mp_homestead/water_wheel.mdl", {{"r2spin_nx_35", 0, -1.0f, 35.0f}}},
    {"levels_terrain/mp_homestead/water_wheel_exterior.mdl", {{"r2spin_px_35", 0, 1.0f, 35.0f}}},
    {"levels_terrain/mp_homestead/water_wheel_machine_side_short.mdl", {{"r2spin_pz_35", 2, 1.0f, 35.0f}}},
    };
    return table;
}
constexpr int32 kSpinFrames = 72;                  // 5 degrees per frame; R1 interpolates between frames
constexpr float kSpinRotationScale = 0.0002f;             // radians per RLE unit: 2*pi stays inside an int16
int32 AppendSpinBlock(std::vector<uint8>& output, const SpinVariant& variant);

// R1's client-side animating entities index sequence 0 unconditionally, so the converted model
// keeps the one-frame @ref pose and the ref sequence instead of dropping them.
void AppendMappedStaticAnimation(std::span<const uint8> source, const Header53& in,
                                 std::vector<uint8>& output, Header52& out, bool degraded,
                                 const std::vector<SpinVariant>& spins = {}) {
    const auto animSource = static_cast<size_t>(in.localAnimIndex);
    const auto seqSource = static_cast<size_t>(in.localSeqIndex);
    AnimDesc53 anim{};
    Sequence53 seq{};
    // Empty one-frame animation data: a record whose bone byte is 0xff ends the list.
    uint8 sentinel[8]{};
    if (!degraded) {
        anim = ReadObject<AnimDesc53>(source, animSource, "R2 reference animation");
        seq = ReadObject<Sequence53>(source, seqSource, "R2 static reference sequence");
        const auto dataSource = RelativeAbsolute(animSource, anim.animIndex, "R2 reference animation data");
        const auto available = std::min<size_t>(sizeof(sentinel), source.size() - static_cast<size_t>(dataSource));
        std::memcpy(sentinel, source.data() + dataSource, available);
    } else {
        // The model has real animations (or a non-empty reference pose). R1 gets the same one-frame
        // empty @ref animation and `ref` sequence as a static prop: with no per-bone data every bone
        // takes its own rest position and rotation from the bone record, i.e. the bind pose.
        anim.fps = 30.0f;
        anim.numFrames = 1;
        sentinel[4] = 0xff;
        seq.flags = 0x80000;
        seq.activity = -1;
        seq.bbMin = in.hullMin;
        seq.bbMax = in.hullMax;
        seq.numBlends = 1;
        seq.groupSize[0] = seq.groupSize[1] = 1;
        seq.paramIndex[0] = seq.paramIndex[1] = -1;
        seq.fadeInTime = seq.fadeOutTime = 0.2f;
    }

    const auto tableCount = 1 + spins.size();
    const auto animDestination = static_cast<size_t>(AppendZeroBytes(output, sizeof(AnimDesc52) * tableCount));
    const auto seqDestination = static_cast<size_t>(AppendZeroBytes(output, sizeof(Sequence52) * tableCount));
    out.numLocalAnim = static_cast<int32>(tableCount);
    out.localAnimIndex = static_cast<int32>(animDestination);
    out.numLocalSeq = static_cast<int32>(tableCount);
    out.localSeqIndex = static_cast<int32>(seqDestination);

    const auto dataDestination = AppendBytes(output, sentinel, sizeof(sentinel));

    AnimDesc52 animOut{};
    animOut.fps = anim.fps;
    animOut.flags = anim.flags;
    animOut.numFrames = anim.numFrames;
    animOut.animIndex = static_cast<int32>(dataDestination - static_cast<int32>(animDestination));
    WriteObject(output, animDestination, animOut);
    StoreRelativeString(output, animDestination, offsetof(AnimDesc52, nameIndex), "@ref");

    Sequence52 seqOut{};
    seqOut.flags = seq.flags;
    seqOut.activity = seq.activity;
    seqOut.activityWeight = seq.activityWeight;
    seqOut.bbMin = seq.bbMin;
    seqOut.bbMax = seq.bbMax;
    seqOut.numBlends = 1;
    seqOut.groupSize[0] = seqOut.groupSize[1] = 1;
    seqOut.paramIndex[0] = seq.paramIndex[0];
    seqOut.paramIndex[1] = seq.paramIndex[1];
    seqOut.paramStart[0] = seq.paramStart[0];
    seqOut.paramStart[1] = seq.paramStart[1];
    seqOut.paramEnd[0] = seq.paramEnd[0];
    seqOut.paramEnd[1] = seq.paramEnd[1];
    seqOut.paramParent = seq.paramParent;
    seqOut.fadeInTime = seq.fadeInTime;
    seqOut.fadeOutTime = seq.fadeOutTime;
    seqOut.localEntryNode = seq.localEntryNode;
    seqOut.localExitNode = seq.localExitNode;
    seqOut.nodeFlags = seq.nodeFlags;
    seqOut.entryPhase = seq.entryPhase;
    seqOut.exitPhase = seq.exitPhase;
    seqOut.lastFrame = seq.lastFrame;
    seqOut.nextSequence = seq.nextSequence;
    seqOut.pose = seq.pose;
    seqOut.cyclePoseIndex = seq.cyclePoseIndex;
    seqOut.ikResetMask = seq.ikResetMask;
    seqOut.unknown1 = seq.unknown1;

    const int16 blend = 0;
    const auto blendDestination = AppendBytes(output, &blend, sizeof(blend), 2);
    seqOut.animIndexIndex = static_cast<int32>(blendDestination - static_cast<int32>(seqDestination));

    std::vector<float> weights(static_cast<size_t>(in.numBones), 1.0f);
    if (seq.weightListIndex != 0 && in.numBones > 0) {
        const auto weightsSource = ArrayOffset(source, seqSource, seq.weightListIndex, in.numBones,
                                               sizeof(float), "R2 sequence weight list");
        std::memcpy(weights.data(), source.data() + weightsSource, weights.size() * sizeof(float));
    }
    const auto weightsDestination = AppendBytes(output, weights.data(), weights.size() * sizeof(float));
    seqOut.weightListIndex = static_cast<int32>(weightsDestination - static_cast<int32>(seqDestination));

    WriteObject(output, seqDestination, seqOut);
    StoreRelativeString(output, seqDestination, offsetof(Sequence52, labelIndex),
                        degraded ? std::string("ref")
                                 : SourceRecordString(source, seqSource, seq.labelIndex, "R2 sequence label"));
    StoreRelativeString(output, seqDestination, offsetof(Sequence52, activityNameIndex),
                        degraded ? std::string()
                                 : SourceRecordString(source, seqSource, seq.activityNameIndex, "R2 sequence activity name", false));

    if (spins.empty()) return;
    // Rotation sequences: one looping animation (kSpinFrames frames, one bone-0 Euler track) per variant. The bone keeps
    // its rest pose and takes the rotation scale used by the track values.
    Require(in.numBones >= 1 && out.boneIndex != 0, "spin sequences need bone 0");
    const Vec3 rotationScale{{kSpinRotationScale, kSpinRotationScale, kSpinRotationScale}};
    WriteObject(output, static_cast<size_t>(out.boneIndex) + offsetof(Bone52, rotationScale), rotationScale);
    // Conservative rotated bounds: the radius of the box around the reference bounds, in every direction.
    float radius = 0.0f;
    for (int k = 0; k < 3; ++k) {
        const float extent = std::max(std::fabs(seq.bbMin.v[k]), std::fabs(seq.bbMax.v[k]));
        radius += extent * extent;
    }
    radius = std::sqrt(radius);
    for (size_t i = 0; i < spins.size(); ++i) {
        const auto& spin = spins[i];
        const auto animOffset = animDestination + (i + 1) * sizeof(AnimDesc52);
        const auto seqOffset = seqDestination + (i + 1) * sizeof(Sequence52);
        const auto block = AppendSpinBlock(output, spin);
        AnimDesc52 spinAnim{};
        spinAnim.basePtr = -static_cast<int32>(animOffset);
        spinAnim.fps = static_cast<float>(kSpinFrames) * spin.dps / 360.0f;
        spinAnim.flags = 1;   // looping
        spinAnim.numFrames = kSpinFrames;
        spinAnim.animIndex = block - static_cast<int32>(animOffset);
        WriteObject(output, animOffset, spinAnim);
        StoreRelativeString(output, animOffset, offsetof(AnimDesc52, nameIndex), std::string("@") + spin.label);

        Sequence52 spinSeq{};
        spinSeq.basePtr = -static_cast<int32>(seqOffset);
        spinSeq.flags = 1;   // looping
        spinSeq.activity = -1;
        spinSeq.bbMin = Vec3{{-radius, -radius, -radius}};
        spinSeq.bbMax = Vec3{{radius, radius, radius}};
        spinSeq.numBlends = 1;
        spinSeq.groupSize[0] = spinSeq.groupSize[1] = 1;
        spinSeq.paramIndex[0] = spinSeq.paramIndex[1] = -1;
        spinSeq.fadeInTime = spinSeq.fadeOutTime = 0.2f;
        const int16 spinBlend = static_cast<int16>(i + 1);
        const auto spinBlendAt = AppendBytes(output, &spinBlend, sizeof(spinBlend), 2);
        spinSeq.animIndexIndex = spinBlendAt - static_cast<int32>(seqOffset);
        const auto spinWeights = AppendBytes(output, weights.data(), weights.size() * sizeof(float));
        spinSeq.weightListIndex = spinWeights - static_cast<int32>(seqOffset);
        WriteObject(output, seqOffset, spinSeq);
        StoreRelativeString(output, seqOffset, offsetof(Sequence52, labelIndex), std::string(spin.label));
        StoreRelativeString(output, seqOffset, offsetof(Sequence52, activityNameIndex), std::string());
    }
}

// ---------------------------------------------------------------------------------------------
// Real animation conversion: R2 (v53) RLE bone animation -> R1 (v52) RLE bone animation.
//   R2 record: float posscale, u8 bone, u8 flags, 2 pad, then 24 data bytes {rot 8, pos 6, scale 6, s32 next}.
//   R1 record: u8 bone, u8 flags, s16 next, then packed data in the order rot, pos, scale.
// Animated channels are Source RLE runs (u8 valid, u8 total, s16 values[valid]) addressed by a valueptr
// {s16 offset[3]} whose offsets are relative to the valueptr itself. Offsets 0 mean "axis not animated".
// Position runs are scaled by the R2 record's posscale and by the R1 bone's positionScale.
// ---------------------------------------------------------------------------------------------
constexpr uint8 kR2Delta = 0x01, kR2RawPos = 0x02, kR2RawRot = 0x04, kR2RawScale = 0x08, kR2NoRot = 0x10;
constexpr uint8 kR1RawPos = 0x01, kR1RawRot48 = 0x02, kR1AnimPos = 0x04, kR1AnimRot = 0x08,
                       kR1Delta = 0x10, kR1RawRot64 = 0x20, kR1RawScale = 0x40, kR1AnimScale = 0x80;
constexpr size_t kR2RecordSize = 32;
constexpr uint32 kAnimFlagFrameAnim = 0x40;
constexpr uint32 kAnimFlagsCopied = 0x20027;    // looping, snap, delta, allzeros, first-in-v52 bit
constexpr uint32 kSeqFlagsCopied = 0x000a4d3f;  // looping..allzeros, realtime, hidden, override, world, v52 bits

enum class Channel : uint8 { None, Raw, Track };

struct AnimAxis {
    bool present = false;
    std::vector<int16> values;
    bool operator==(const AnimAxis&) const = default;
};
struct AnimRecord {
    uint8 bone = 0;
    bool delta = false;
    float posScale = 0.0f;   // R2 only: scale of this record's position track (R1 keeps it in the bone)
    Channel rotKind = Channel::None, posKind = Channel::None, scaleKind = Channel::None;
    uint8 rawRot[8]{}, rawPos[6]{}, rawScale[6]{};
    bool rawRot48 = false;   // R1 only: raw rotation is a Quaternion48 (6 bytes) instead of a Quaternion64
    AnimAxis rot[3], pos[3], scale[3];
};
using AnimBlock = std::vector<AnimRecord>;

float HalfToFloat(uint16 h) {
    const int sign = (h >> 15) & 1;
    const int exponent = (h >> 10) & 31;
    const int mantissa = h & 1023;
    float value;
    if (exponent == 0) value = std::ldexp(static_cast<float>(mantissa) / 1024.0f, -14);
    else if (exponent == 31) value = std::numeric_limits<float>::infinity();
    else value = std::ldexp(1.0f + static_cast<float>(mantissa) / 1024.0f, exponent - 15);
    return sign ? -value : value;
}

// Number of frames stored in each data block of an animation. Without sections there is one block.
// With sections (frames per section = sf): floor(n/sf) blocks of sf+1 frames (one frame of overlap), one block
// with the remaining frames, and one block with the final frame.
std::vector<int32> AnimBlockFrames(int32 numFrames, int32 sectionFrames) {
    if (sectionFrames == 0) return {numFrames};
    std::vector<int32> frames;
    const auto full = numFrames / sectionFrames;
    for (int32 i = 0; i < full; ++i) frames.push_back(sectionFrames + 1);
    frames.push_back(numFrames - full * sectionFrames);
    frames.push_back(1);
    return frames;
}

std::vector<int16> ReadRunTrack(std::span<const uint8> bytes, int64 start,
                                       int32 frames, std::string_view label) {
    std::vector<int16> values;
    values.reserve(static_cast<size_t>(frames));
    int64 position = start;
    while (static_cast<int32>(values.size()) < frames) {
        Require(Range(bytes.size(), position, 2), std::string(label) + " animation run header is outside the MDL");
        const auto valid = bytes[static_cast<size_t>(position)];
        const auto total = bytes[static_cast<size_t>(position) + 1];
        Require(valid >= 1 && total >= valid, std::string(label) + " animation run header is invalid");
        Require(Range(bytes.size(), position + 2, static_cast<uint64>(valid) * 2),
                std::string(label) + " animation run values are outside the MDL");
        int16 run[255];
        std::memcpy(run, bytes.data() + position + 2, static_cast<size_t>(valid) * 2);
        for (uint32 k = 0; k < total && static_cast<int32>(values.size()) < frames; ++k)
            values.push_back(k < valid ? run[k] : run[valid - 1]);
        position += 2 + static_cast<int64>(valid) * 2;
    }
    return values;
}

// Reads three axis tracks addressed by the valueptr at ptrOffset.
void ReadValuePtr(std::span<const uint8> bytes, int64 ptrOffset, int32 frames,
                  AnimAxis (&axes)[3], bool& any, std::string_view label) {
    any = false;
    int16 offsets[3];
    Require(Range(bytes.size(), ptrOffset, 6), std::string(label) + " value pointer is outside the MDL");
    std::memcpy(offsets, bytes.data() + ptrOffset, 6);
    for (int axis = 0; axis < 3; ++axis) {
        Require(offsets[axis] >= 0, std::string(label) + " value pointer offset is negative");
        axes[axis] = {};
        if (offsets[axis] == 0 || frames <= 0) continue;
        axes[axis].present = true;
        axes[axis].values = ReadRunTrack(bytes, ptrOffset + offsets[axis], frames, label);
        any = true;
    }
}

AnimBlock ParseR2Block(std::span<const uint8> source, int64 blockOffset, int32 frames,
                       int32 numBones) {
    AnimBlock block;
    int64 offset = blockOffset;
    for (size_t guard = 0; guard < kMaxRecords; ++guard) {
        Require(Range(source.size(), offset, kR2RecordSize), "R2 animation record is outside the MDL");
        const auto base = static_cast<size_t>(offset);
        float posScale;
        std::memcpy(&posScale, source.data() + base, 4);
        const auto bone = source[base + 4];
        const auto flags = source[base + 5];
        if (bone == 0xff) break;   // end-of-list sentinel used by the empty reference animation
        Require((flags & ~0x1fu) == 0, "R2 animation record has unsupported flags");
        Require(bone < numBones, "R2 animation record references an invalid bone");
        AnimRecord record;
        record.bone = bone;
        record.delta = (flags & kR2Delta) != 0;
        record.posScale = posScale;
        const auto data = offset + 8;
        bool any = false;
        if (flags & kR2RawRot) {
            record.rotKind = Channel::Raw;
            std::memcpy(record.rawRot, source.data() + base + 8, 8);
        } else if (!(flags & kR2NoRot)) {
            ReadValuePtr(source, data, frames, record.rot, any, "R2 rotation");
            record.rotKind = Channel::Track;
        }
        if (flags & kR2RawPos) {
            record.posKind = Channel::Raw;
            std::memcpy(record.rawPos, source.data() + base + 16, 6);
        } else {
            ReadValuePtr(source, data + 8, frames, record.pos, any, "R2 position");
            if (any) record.posKind = Channel::Track;
        }
        if (flags & kR2RawScale) {
            record.scaleKind = Channel::Raw;
            std::memcpy(record.rawScale, source.data() + base + 22, 6);
        } else {
            ReadValuePtr(source, data + 14, frames, record.scale, any, "R2 scale");
            if (any) record.scaleKind = Channel::Track;
        }
        int32 next;
        std::memcpy(&next, source.data() + base + 28, 4);
        block.push_back(std::move(record));
        if (next == 0) break;
        Require(next > 0, "R2 animation record chain goes backwards");
        offset += next;
    }
    return block;
}

// Source RLE encoder: constant stretches of three or more frames become (1, n); everything else is literal.
void AppendRuns(std::vector<uint8>& output, const std::vector<int16>& v) {
    const auto n = v.size();
    size_t i = 0;
    auto emit = [&](size_t valid, size_t total, size_t from) {
        output.push_back(static_cast<uint8>(valid));
        output.push_back(static_cast<uint8>(total));
        for (size_t k = 0; k < valid; ++k) {
            const auto value = static_cast<uint16>(v[from + k]);
            output.push_back(static_cast<uint8>(value & 0xff));
            output.push_back(static_cast<uint8>(value >> 8));
        }
    };
    auto runAt = [&](size_t at, size_t cap) {
        size_t r = 1;
        while (at + r < n && r < cap && v[at + r] == v[at]) ++r;
        return r;
    };
    while (i < n) {
        const auto r = runAt(i, 255);
        if (r >= 3) {
            emit(1, r, i);
            i += r;
            continue;
        }
        size_t j = i;
        while (j < n && j - i < 255) {
            if (j > i && runAt(j, 3) >= 3) break;
            ++j;
        }
        emit(j - i, j - i, i);
        i = j;
    }
}

// Writes one R1 record chain; returns the absolute offset of the block start.
int32 AppendR1Block(std::vector<uint8>& output, const AnimBlock& block) {
    AppendAlignment(output, 4);
    const auto blockStart = static_cast<int32>(output.size());
    if (block.empty()) {
        const uint8 empty[4]{0, 0, 0, 0};   // bone 0, no flags, no next: leaves every bone at its default
        output.insert(output.end(), empty, empty + 4);
    }
    for (size_t index = 0; index < block.size(); ++index) {
        const auto& rec = block[index];
        const auto recStart = output.size();
        uint8 flags = 0;
        if (rec.delta) flags |= kR1Delta;
        if (rec.rotKind == Channel::Raw) flags |= rec.rawRot48 ? kR1RawRot48 : kR1RawRot64;
        else if (rec.rotKind == Channel::Track) flags |= kR1AnimRot;
        if (rec.posKind == Channel::Raw) flags |= kR1RawPos;
        else if (rec.posKind == Channel::Track) flags |= kR1AnimPos;
        if (rec.scaleKind == Channel::Raw) flags |= kR1RawScale;
        else if (rec.scaleKind == Channel::Track) flags |= kR1AnimScale;
        output.push_back(rec.bone);
        output.push_back(flags);
        output.push_back(0);
        output.push_back(0);
        size_t ptrAt[3] = {0, 0, 0};
        const AnimAxis* axes[3] = {rec.rot, rec.pos, rec.scale};
        const Channel kinds[3] = {rec.rotKind, rec.posKind, rec.scaleKind};
        for (int c = 0; c < 3; ++c) {
            if (kinds[c] == Channel::None) continue;
            if (kinds[c] == Channel::Raw) {
                const uint8* raw = c == 0 ? rec.rawRot : c == 1 ? rec.rawPos : rec.rawScale;
                const size_t size = c == 0 ? (rec.rawRot48 ? 6 : 8) : 6;
                output.insert(output.end(), raw, raw + size);
            } else {
                ptrAt[c] = output.size();
                output.insert(output.end(), 6, 0);
            }
        }
        for (int c = 0; c < 3; ++c) {
            if (kinds[c] != Channel::Track) continue;
            for (int axis = 0; axis < 3; ++axis) {
                if (!axes[c][axis].present) continue;
                const auto trackAt = output.size();
                const auto relative = static_cast<int64>(trackAt) - static_cast<int64>(ptrAt[c]);
                Require(relative > 0 && relative <= 32767, "animation record is too large for 16-bit track offsets");
                const auto stored = static_cast<int16>(relative);
                std::memcpy(output.data() + ptrAt[c] + static_cast<size_t>(axis) * 2, &stored, 2);
                AppendRuns(output, axes[c][axis].values);
            }
        }
        if (index + 1 < block.size()) {
            const auto size = output.size() - recStart;
            Require(size <= 32767, "animation record is too large for a 16-bit next offset");
            const auto next = static_cast<int16>(size);
            std::memcpy(output.data() + recStart + 2, &next, 2);
        }
    }
    // The RLE reader may look one value past the last run of a track; keep that inside the MDL.
    output.insert(output.end(), 4, 0);
    return blockStart;
}

// One looping rotation about a principal axis: bone 0, rotation track on the Euler axis, RLE values in radians / scale.
int32 AppendSpinBlock(std::vector<uint8>& output, const SpinVariant& variant) {
    AnimRecord record;
    record.bone = 0;
    record.rotKind = Channel::Track;
    auto& axis = record.rot[variant.axis];
    axis.present = true;
    for (int32 frame = 0; frame < kSpinFrames; ++frame) {
        const double angle = variant.direction * 2.0 * 3.14159265358979323846 * frame / kSpinFrames;
        axis.values.push_back(static_cast<int16>(std::lround(angle / kSpinRotationScale)));
    }
    return AppendR1Block(output, AnimBlock{record});
}

AnimBlock ParseR1Block(std::span<const uint8> mdl, int64 blockOffset, int32 frames,
                       int32 numBones) {
    AnimBlock block;
    int64 offset = blockOffset;
    for (size_t guard = 0; guard < kMaxRecords; ++guard) {
        Require(Range(mdl.size(), offset, 4), "R1 animation record is outside the MDL");
        const auto base = static_cast<size_t>(offset);
        const auto bone = mdl[base];
        const auto flags = mdl[base + 1];
        int16 next;
        std::memcpy(&next, mdl.data() + base + 2, 2);
        Require(bone < numBones, "R1 animation record references an invalid bone");
        Require(next >= 0, "R1 animation record chain goes backwards");
        AnimRecord record;
        record.bone = bone;
        record.delta = (flags & kR1Delta) != 0;
        auto position = offset + 4;
        bool any = false;
        if (flags & kR1RawRot48) {
            Require(Range(mdl.size(), position, 6), "R1 raw rotation is outside the MDL");
            record.rotKind = Channel::Raw; record.rawRot48 = true;
            std::memcpy(record.rawRot, mdl.data() + position, 6);
            position += 6;
        } else if (flags & kR1RawRot64) {
            Require(Range(mdl.size(), position, 8), "R1 raw rotation is outside the MDL");
            record.rotKind = Channel::Raw;
            std::memcpy(record.rawRot, mdl.data() + position, 8);
            position += 8;
        } else if (flags & kR1AnimRot) {
            ReadValuePtr(mdl, position, frames, record.rot, any, "R1 rotation");
            record.rotKind = Channel::Track;
            position += 6;
        }
        if (flags & kR1RawPos) {
            Require(Range(mdl.size(), position, 6), "R1 raw position is outside the MDL");
            record.posKind = Channel::Raw;
            std::memcpy(record.rawPos, mdl.data() + position, 6);
            position += 6;
        } else if (flags & kR1AnimPos) {
            ReadValuePtr(mdl, position, frames, record.pos, any, "R1 position");
            record.posKind = Channel::Track;
            position += 6;
        }
        if (flags & kR1RawScale) {
            Require(Range(mdl.size(), position, 6), "R1 raw scale is outside the MDL");
            record.scaleKind = Channel::Raw;
            std::memcpy(record.rawScale, mdl.data() + position, 6);
            position += 6;
        } else if (flags & kR1AnimScale) {
            ReadValuePtr(mdl, position, frames, record.scale, any, "R1 scale");
            record.scaleKind = Channel::Track;
            position += 6;
        }
        block.push_back(std::move(record));
        if (next == 0) break;
        offset += next;
    }
    return block;
}

bool SameRecord(const AnimRecord& a, const AnimRecord& b) {
    if (a.bone != b.bone || a.delta != b.delta || a.rotKind != b.rotKind || a.posKind != b.posKind ||
        a.scaleKind != b.scaleKind)
        return false;
    if (a.rotKind == Channel::Raw && std::memcmp(a.rawRot, b.rawRot, a.rawRot48 ? 6 : 8) != 0) return false;
    if (a.posKind == Channel::Raw && std::memcmp(a.rawPos, b.rawPos, 6) != 0) return false;
    if (a.scaleKind == Channel::Raw && std::memcmp(a.rawScale, b.rawScale, 6) != 0) return false;
    for (int axis = 0; axis < 3; ++axis)
        if (!(a.rot[axis] == b.rot[axis]) || !(a.pos[axis] == b.pos[axis]) || !(a.scale[axis] == b.scale[axis]))
            return false;
    return true;
}

struct ConvertedAnim {
    int32 source = 0;
    std::string name;
    AnimDesc53 desc{};
    std::vector<int32> frames;   // frames stored per block
    std::vector<AnimBlock> blocks;
};

struct ConvertedSeq {
    int32 source = 0;
    int32 animation = 0;   // index into the converted animation list
    std::string label;
    Sequence53 desc{};
    std::vector<float> weights;
};

void CheckAnimSupported(std::span<const uint8> source, size_t animOffset, const AnimDesc53& anim) {
    Require(anim.fps > 0.0f && anim.numFrames >= 1, "animation has no frames or a non-positive frame rate");
    // Movement and frame-movement data only drive entity motion (NPC locomotion, scripted sequences); the bone
    // pose does not depend on it, so it is dropped and the animation flag that announces it is cleared.
    Require(anim.numIkRules == 0 && anim.ikRuleIndex == 0, "animation has IK rules");
    Require(anim.numLocalHierarchy == 0 && anim.localHierarchyIndex == 0, "animation has local hierarchy data");
    Require((static_cast<uint32>(anim.flags) & kAnimFlagFrameAnim) == 0, "animation uses the frame-anim layout");
    Require(anim.sectionFrames >= 0 && (anim.sectionFrames == 0) == (anim.sectionIndex == 0),
            "animation section table is inconsistent");
    (void)source;
    (void)animOffset;
}

// Returns the note describing the converted animation set. Throws ConvertFailure when the model cannot be
// converted; the caller then falls back to the bind-pose-only animation.
std::string AppendConvertedAnimations(std::span<const uint8> source, const Header53& in,
                                      std::vector<uint8>& output, Header52& out) {
    Require(in.numLocalAnim >= 1 && in.numLocalSeq >= 1, "model has no animations or sequences");
    Require(static_cast<size_t>(in.numLocalAnim) <= 4096 && static_cast<size_t>(in.numLocalSeq) <= 4096,
            "model has too many animations or sequences");
    CheckArray(source, in.localAnimIndex, in.numLocalAnim, sizeof(AnimDesc53), "R2 animation description");
    CheckArray(source, in.localSeqIndex, in.numLocalSeq, sizeof(Sequence53), "R2 sequence description");
    const auto numBones = in.numBones;

    // 1. Which sequences (and the animations they select) can be converted.
    std::vector<ConvertedSeq> seqs;
    std::vector<std::string> dropped;
    std::vector<std::string> animProblem(static_cast<size_t>(in.numLocalAnim));
    for (int32 a = 0; a < in.numLocalAnim; ++a) {
        const auto offset = static_cast<size_t>(in.localAnimIndex) + static_cast<size_t>(a) * sizeof(AnimDesc53);
        try {
            CheckAnimSupported(source, offset, ReadObject<AnimDesc53>(source, offset, "R2 animation"));
        } catch (const ConvertFailure& failure) {
            animProblem[static_cast<size_t>(a)] = failure.what();
        }
    }
    for (int32 s = 0; s < in.numLocalSeq; ++s) {
        const auto offset = static_cast<size_t>(in.localSeqIndex) + static_cast<size_t>(s) * sizeof(Sequence53);
        std::string label = "#" + std::to_string(s);
        try {
            const auto seq = ReadObject<Sequence53>(source, offset, "R2 sequence");
            label = SourceRecordString(source, offset, seq.labelIndex, "R2 sequence label");
            Require(seq.numBlends == 1 && seq.groupSize[0] == 1 && seq.groupSize[1] == 1,
                    "sequence blends several animations");
            Require(seq.numIkRules == 0 && seq.numIkLocks == 0, "sequence has IK rules or locks");
            Require(seq.numAutoLayers == 0, "sequence has auto layers");
            // Blend movement arrays are likewise dropped.
            const auto selector = ArrayOffset(source, offset, seq.animIndexIndex, 1, sizeof(int16),
                                              "R2 sequence animation index");
            const auto anim = ReadObject<int16>(source, selector, "R2 sequence animation index");
            Require(anim >= 0 && anim < in.numLocalAnim, "sequence selects an invalid animation");
            Require(animProblem[static_cast<size_t>(anim)].empty(),
                    "animation: " + animProblem[static_cast<size_t>(anim)]);
            ConvertedSeq converted;
            converted.source = s;
            converted.animation = anim;
            converted.label = label;
            converted.desc = seq;
            converted.weights.assign(static_cast<size_t>(numBones), 1.0f);
            if (seq.weightListIndex != 0 && numBones > 0) {
                const auto weightsSource = ArrayOffset(source, offset, seq.weightListIndex, numBones,
                                                       sizeof(float), "R2 sequence weight list");
                std::memcpy(converted.weights.data(), source.data() + weightsSource,
                            converted.weights.size() * sizeof(float));
            }
            seqs.push_back(std::move(converted));
        } catch (const ConvertFailure& failure) {
            if (s == 0) throw ConvertFailure("reference sequence: " + std::string(failure.what()));
            dropped.push_back(label + " (" + failure.what() + ")");
        }
    }
    Require(!seqs.empty() && seqs.front().source == 0, "reference sequence was not converted");

    // 2. Parse the used animations.
    std::vector<int32> remap(static_cast<size_t>(in.numLocalAnim), -1);
    std::vector<ConvertedAnim> anims;
    for (auto& seq : seqs) {
        if (remap[static_cast<size_t>(seq.animation)] < 0) {
            remap[static_cast<size_t>(seq.animation)] = 0;   // placeholder, final order assigned below
        }
    }
    for (int32 a = 0; a < in.numLocalAnim; ++a) {
        if (remap[static_cast<size_t>(a)] < 0) continue;
        const auto animOffset = static_cast<size_t>(in.localAnimIndex) + static_cast<size_t>(a) * sizeof(AnimDesc53);
        ConvertedAnim anim;
        anim.source = a;
        anim.desc = ReadObject<AnimDesc53>(source, animOffset, "R2 animation");
        anim.name = SourceRecordString(source, animOffset, anim.desc.nameIndex, "R2 animation name");
        anim.frames = AnimBlockFrames(anim.desc.numFrames, anim.desc.sectionFrames);
        try {
            if (anim.desc.sectionFrames != 0) {
                const auto sectionCount = static_cast<int32>(anim.frames.size());
                const auto table = ArrayOffset(source, animOffset, anim.desc.sectionIndex, sectionCount,
                                               sizeof(int32), "R2 animation section table");
                for (int32 i = 0; i < sectionCount; ++i) {
                    const auto relative = ReadObject<int32>(source, table + static_cast<int64>(i) * 4,
                                                                   "R2 animation section");
                    anim.blocks.push_back(ParseR2Block(source, RelativeAbsolute(animOffset, relative, "R2 section data"),
                                                       anim.frames[static_cast<size_t>(i)], numBones));
                }
            } else if (anim.desc.animIndex != 0) {
                anim.blocks.push_back(ParseR2Block(source, RelativeAbsolute(animOffset, anim.desc.animIndex, "R2 animation data"),
                                                   anim.desc.numFrames, numBones));
            } else {
                anim.blocks.emplace_back();
            }
        } catch (const ConvertFailure& failure) {
            if (anim.source == seqs.front().animation) throw ConvertFailure("reference " + std::string(failure.what()));
            // Drop the sequences that use this animation.
            std::vector<ConvertedSeq> kept;
            for (auto& seq : seqs) {
                if (seq.animation == a) dropped.push_back(seq.label + " (" + failure.what() + ")");
                else kept.push_back(std::move(seq));
            }
            seqs = std::move(kept);
            remap[static_cast<size_t>(a)] = -1;
            continue;
        }
        anims.push_back(std::move(anim));
    }
    // R1 keeps one position scale per bone. Where animations disagree, step 3 re-quantizes to the largest scale;
    // animations that would lose more than 0.1 units of position precision that way are refused.
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<float> scale(static_cast<size_t>(numBones), 0.0f);
        std::vector<bool> mixed(static_cast<size_t>(numBones), false);
        for (const auto& anim : anims)
            for (const auto& block : anim.blocks)
                for (const auto& rec : block) {
                    if (rec.posKind != Channel::Track || !(rec.posScale > 0.0f)) continue;
                    auto& current = scale[rec.bone];
                    if (current > 0.0f && std::fabs(rec.posScale - current) > 1e-6f * current) mixed[rec.bone] = true;
                    current = std::max(current, rec.posScale);
                }
        std::vector<int32> bad;
        for (const auto& anim : anims) {
            bool refuse = false;
            for (const auto& block : anim.blocks)
                for (const auto& rec : block)
                    if (rec.posKind == Channel::Track && rec.posScale > 0.0f && mixed[rec.bone] &&
                        rec.posScale != scale[rec.bone] && scale[rec.bone] > 0.2f)
                        refuse = true;
            if (refuse) bad.push_back(anim.source);
        }
        if (bad.empty()) break;
        for (const auto badSource : bad) {
            Require(badSource != seqs.front().animation,
                    "reference position tracks need a coarser shared scale than one R1 bone can hold");
            anims.erase(std::remove_if(anims.begin(), anims.end(),
                            [&](const ConvertedAnim& anim) { return anim.source == badSource; }), anims.end());
            std::vector<ConvertedSeq> kept;
            for (auto& seq : seqs) {
                if (seq.animation == badSource) dropped.push_back(seq.label + " (position tracks need a coarser shared scale than one R1 bone can hold)");
                else kept.push_back(std::move(seq));
            }
            seqs = std::move(kept);
        }
    }
    // The reference sequence selects animation 0, as in every R1 model.
    {
        const auto reference = std::find_if(anims.begin(), anims.end(),
            [&](const ConvertedAnim& anim) { return anim.source == seqs.front().animation; });
        Require(reference != anims.end(), "reference animation was not converted");
        std::rotate(anims.begin(), reference, reference + 1);
    }
    for (size_t i = 0; i < anims.size(); ++i) remap[static_cast<size_t>(anims[i].source)] = static_cast<int32>(i);
    for (auto& seq : seqs) seq.animation = remap[static_cast<size_t>(seq.animation)];

    // 3. R1 keeps the position scale in the bone. Bones whose position tracks share one record scale use it
    //    unchanged; otherwise the largest scale wins and the smaller ones are re-quantized.
    std::vector<float> bonePosScale(static_cast<size_t>(numBones), 0.0f);
    std::vector<bool> boneRequantize(static_cast<size_t>(numBones), false);
    std::vector<bool> boneAnimatedPos(static_cast<size_t>(numBones), false);
    for (auto& anim : anims)
        for (auto& block : anim.blocks)
            for (auto& rec : block) {
                if (rec.posKind != Channel::Track) continue;
                if (!(rec.posScale > 0.0f)) { rec.posKind = Channel::None; continue; }   // zero scale: position is the default
                const auto bone = static_cast<size_t>(rec.bone);
                auto& current = bonePosScale[bone];
                if (!boneAnimatedPos[bone]) { boneAnimatedPos[bone] = true; current = rec.posScale; continue; }
                if (std::fabs(rec.posScale - current) > 1e-6f * current) boneRequantize[bone] = true;
                current = std::max(current, rec.posScale);
            }
    std::vector<Bone53> sourceBones(static_cast<size_t>(numBones));
    for (int32 i = 0; i < numBones; ++i)
        sourceBones[static_cast<size_t>(i)] = ReadObject<Bone53>(
            source, static_cast<size_t>(in.boneIndex) + static_cast<size_t>(i) * sizeof(Bone53), "R2 bone");
    for (auto& anim : anims)
        for (auto& block : anim.blocks)
            for (auto& rec : block) {
                const auto bone = static_cast<size_t>(rec.bone);
                if (rec.posKind == Channel::Track && boneRequantize[bone] && rec.posScale != bonePosScale[bone]) {
                    const auto ratio = static_cast<double>(rec.posScale) / static_cast<double>(bonePosScale[bone]);
                    for (auto& axis : rec.pos)
                        for (auto& value : axis.values)
                            value = static_cast<int16>(std::clamp<long>(std::lround(static_cast<double>(value) * ratio),
                                                                               -32768, 32767));
                }
                if (rec.rotKind == Channel::Raw) rec.rawRot48 = false;
                if (rec.scaleKind == Channel::Raw && !rec.delta) {
                    const auto& base = sourceBones[bone].scale;
                    uint16 halves[3];
                    std::memcpy(halves, rec.rawScale, 6);
                    bool isDefault = true;
                    for (int k = 0; k < 3; ++k)
                        if (std::fabs(HalfToFloat(halves[k]) - base.v[k]) > 1e-3f) isDefault = false;
                    if (isDefault) rec.scaleKind = Channel::None;
                }
                if (rec.scaleKind == Channel::Track) {
                    bool animated = false;
                    for (auto& axis : rec.scale) animated = animated || axis.present;
                    if (!animated) rec.scaleKind = Channel::None;
                }
            }

    // 4. Write animation descriptions, sequence descriptions, then their data.
    const auto animCount = static_cast<int32>(anims.size());
    const auto seqCount = static_cast<int32>(seqs.size());
    const auto animTable = AppendZeroBytes(output, static_cast<size_t>(animCount) * sizeof(AnimDesc52));
    const auto seqTable = AppendZeroBytes(output, static_cast<size_t>(seqCount) * sizeof(Sequence52));
    out.numLocalAnim = animCount;
    out.localAnimIndex = animTable;
    out.numLocalSeq = seqCount;
    out.localSeqIndex = seqTable;

    size_t blockCount = 0;
    for (int32 a = 0; a < animCount; ++a) {
        const auto& anim = anims[static_cast<size_t>(a)];
        const auto descOffset = static_cast<size_t>(animTable) + static_cast<size_t>(a) * sizeof(AnimDesc52);
        AnimDesc52 desc{};
        desc.basePtr = -static_cast<int32>(descOffset);
        desc.fps = anim.desc.fps;
        auto flags = static_cast<uint32>(anim.desc.flags) & kAnimFlagsCopied;
        desc.flags = static_cast<int32>(flags);
        desc.numFrames = anim.desc.numFrames;
        desc.sectionFrames = anim.desc.sectionFrames;
        std::vector<int32> blockOffsets;
        for (const auto& block : anim.blocks) {
            blockOffsets.push_back(AppendR1Block(output, block));
            ++blockCount;
        }
        if (anim.desc.sectionFrames != 0) {
            AppendAlignment(output, 4);
            const auto tableOffset = AppendZeroBytes(output, blockOffsets.size() * 8);
            for (size_t i = 0; i < blockOffsets.size(); ++i) {
                const int32 entry[2] = {0, blockOffsets[i] - static_cast<int32>(descOffset)};
                std::memcpy(output.data() + tableOffset + i * 8, entry, 8);
            }
            desc.sectionIndex = tableOffset - static_cast<int32>(descOffset);
        }
        desc.animIndex = blockOffsets.front() - static_cast<int32>(descOffset);
        WriteObject(output, descOffset, desc);
        StoreRelativeString(output, descOffset, offsetof(AnimDesc52, nameIndex), anim.name);
    }

    for (int32 s = 0; s < seqCount; ++s) {
        const auto& seq = seqs[static_cast<size_t>(s)];
        const auto descOffset = static_cast<size_t>(seqTable) + static_cast<size_t>(s) * sizeof(Sequence52);
        Sequence52 desc{};
        desc.basePtr = -static_cast<int32>(descOffset);
        desc.flags = static_cast<int32>(static_cast<uint32>(seq.desc.flags) & kSeqFlagsCopied);
        desc.activity = -1;
        desc.bbMin = seq.desc.bbMin;
        desc.bbMax = seq.desc.bbMax;
        desc.numBlends = 1;
        desc.groupSize[0] = desc.groupSize[1] = 1;
        desc.paramIndex[0] = desc.paramIndex[1] = -1;
        desc.paramStart[0] = seq.desc.paramStart[0]; desc.paramStart[1] = seq.desc.paramStart[1];
        desc.paramEnd[0] = seq.desc.paramEnd[0]; desc.paramEnd[1] = seq.desc.paramEnd[1];
        desc.paramParent = seq.desc.paramParent;
        desc.fadeInTime = seq.desc.fadeInTime;
        desc.fadeOutTime = seq.desc.fadeOutTime;
        desc.localEntryNode = 0;
        desc.localExitNode = 0;
        desc.entryPhase = seq.desc.entryPhase;
        desc.exitPhase = seq.desc.exitPhase;
        desc.lastFrame = seq.desc.lastFrame;
        desc.cyclePoseIndex = seq.desc.cyclePoseIndex;
        const int16 blend = static_cast<int16>(seq.animation);
        const auto blendOffset = AppendBytes(output, &blend, sizeof(blend), 2);
        desc.animIndexIndex = blendOffset - static_cast<int32>(descOffset);
        const auto weightsOffset = AppendBytes(output, seq.weights.data(), seq.weights.size() * sizeof(float));
        desc.weightListIndex = weightsOffset - static_cast<int32>(descOffset);
        WriteObject(output, descOffset, desc);
        StoreRelativeString(output, descOffset, offsetof(Sequence52, labelIndex), seq.label);
        StoreRelativeString(output, descOffset, offsetof(Sequence52, activityNameIndex), std::string());
    }

    // 5. Re-read what was written and compare with what was meant to be written.
    for (int32 a = 0; a < animCount; ++a) {
        const auto& anim = anims[static_cast<size_t>(a)];
        const auto descOffset = static_cast<size_t>(animTable) + static_cast<size_t>(a) * sizeof(AnimDesc52);
        const auto desc = ReadObject<AnimDesc52>(output, descOffset, "R1 animation");
        for (size_t b = 0; b < anim.blocks.size(); ++b) {
            int32 relative = desc.animIndex;
            if (desc.sectionIndex != 0) {
                const auto entry = ReadObject<int32>(output, static_cast<size_t>(desc.sectionIndex) + descOffset + b * 8 + 4,
                                                            "R1 animation section");
                relative = entry;
            }
            const auto parsed = ParseR1Block(output, static_cast<int64>(descOffset) + relative, anim.frames[b], numBones);
            Require(anim.blocks[b].empty() ? parsed.size() == 1 : parsed.size() == anim.blocks[b].size(),
                    "internal error: converted animation record count differs");
            for (size_t r = 0; r < anim.blocks[b].size(); ++r)
                Require(SameRecord(anim.blocks[b][r], parsed[r]), "internal error: converted animation record differs from its source");
        }
    }

    // 6. R1 reads the position scale from the bone; the bone array was written earlier.
    for (int32 bone = 0; bone < numBones; ++bone) {
        if (!boneAnimatedPos[static_cast<size_t>(bone)]) continue;
        const auto offset = static_cast<size_t>(out.boneIndex) + static_cast<size_t>(bone) * sizeof(Bone52) +
                            offsetof(Bone52, positionScale);
        const float scale = bonePosScale[static_cast<size_t>(bone)];
        const Vec3 value{{scale, scale, scale}};
        WriteObject(output, offset, value);
    }

    std::string note = "animated: " + std::to_string(animCount) + " animations, " + std::to_string(seqCount) + " sequences";
    if (!dropped.empty()) {
        note += "; dropped " + std::to_string(dropped.size()) + ":";
        for (size_t i = 0; i < dropped.size() && i < 6; ++i) note += (i ? ", " : " ") + dropped[i];
        if (dropped.size() > 6) note += ", ...";
    }
    (void)blockCount;
    return note;
}
void AppendMappedAttachments(std::span<const uint8> source, int32 sourceIndex,
                             int32 count, std::vector<uint8>& output,
                             Header52& out) {
    if (count == 0) {
        out.localAttachmentIndex = 0;
        return;
    }
    CheckArray(source, sourceIndex, count, sizeof(Attachment), "R2 local attachment array");
    const auto destination = AppendZeroBytes(output, static_cast<size_t>(count) * sizeof(Attachment));
    out.localAttachmentIndex = destination;
    for (int32 i = 0; i < count; ++i) {
        const auto sourceOffset = static_cast<size_t>(sourceIndex) +
                                  static_cast<size_t>(i) * sizeof(Attachment);
        const auto destinationOffset = static_cast<size_t>(destination) +
                                      static_cast<size_t>(i) * sizeof(Attachment);
        auto attachment = ReadObject<Attachment>(source, sourceOffset, "R2 local attachment");
        const auto name = SourceRecordString(source, sourceOffset, attachment.nameIndex, "local attachment name");
        attachment.nameIndex = 0;
        WriteObject(output, destinationOffset, attachment);
        StoreRelativeString(output, destinationOffset, offsetof(Attachment, nameIndex), name);
    }
}

void AppendMappedBodyParts(std::span<const uint8> source, const Header53& in,
                           std::vector<uint8>& output, Header52& out) {
    CheckArray(source, in.bodyPartIndex, in.numBodyParts, sizeof(BodyPart), "R2 bodypart array");
    const auto bodyPartsOffset = AppendZeroBytes(output, static_cast<size_t>(in.numBodyParts) * sizeof(BodyPart));
    out.bodyPartIndex = bodyPartsOffset;
    for (int32 b = 0; b < in.numBodyParts; ++b) {
        const auto srcBodyOffset = static_cast<size_t>(in.bodyPartIndex) + static_cast<size_t>(b) * sizeof(BodyPart);
        const auto srcBody = ReadObject<BodyPart>(source, srcBodyOffset, "R2 bodypart");
        const auto dstBodyOffset = static_cast<size_t>(bodyPartsOffset) + static_cast<size_t>(b) * sizeof(BodyPart);
        BodyPart dstBody{0, srcBody.numModels, srcBody.base, 0};
        WriteObject(output, dstBodyOffset, dstBody);
        const auto sourceModelsOffset = ArrayOffset(source, srcBodyOffset, srcBody.modelIndex,
                                                    srcBody.numModels, sizeof(Model53), "R2 model array");
        const auto modelsOffset = AppendZeroBytes(output, static_cast<size_t>(srcBody.numModels) * sizeof(Model52));
        dstBody.modelIndex = static_cast<int32>(modelsOffset - dstBodyOffset);
        WriteObject(output, dstBodyOffset, dstBody);
        StoreRelativeString(output, dstBodyOffset, offsetof(BodyPart, nameIndex),
                            SourceRecordString(source, srcBodyOffset, srcBody.nameIndex, "bodypart name"));
        for (int32 m = 0; m < srcBody.numModels; ++m) {
            const auto srcModelOffset = static_cast<size_t>(sourceModelsOffset) +
                                        static_cast<size_t>(m) * sizeof(Model53);
            const auto srcModel = ReadObject<Model53>(source, srcModelOffset, "R2 model");
            const auto dstModelOffset = static_cast<size_t>(modelsOffset) + static_cast<size_t>(m) * sizeof(Model52);
            Model52 dstModel{};
            std::memcpy(dstModel.name, srcModel.name, sizeof(dstModel.name));
            dstModel.type = srcModel.type;
            dstModel.boundingRadius = srcModel.boundingRadius;
            dstModel.numMeshes = srcModel.numMeshes;
            dstModel.numVertices = srcModel.numVertices;
            dstModel.vertexIndex = srcModel.vertexIndex;
            dstModel.tangentsIndex = srcModel.tangentsIndex;
            dstModel.numAttachments = srcModel.numAttachments;
            std::copy(std::begin(srcModel.pad), std::end(srcModel.pad), std::begin(dstModel.pad));
            dstModel.colorIndex = srcModel.colorIndex;
            dstModel.uv2Index = srcModel.uv2Index;
            std::copy(std::begin(srcModel.unused), std::end(srcModel.unused), std::begin(dstModel.unused));
            dstModel.numEyeballs = srcModel.numEyeballs;
            Require(srcModel.numEyeballs == 0, "unsupported eyeball model data in a static prop");
            WriteObject(output, dstModelOffset, dstModel);
            const auto sourceMeshesOffset = ArrayOffset(source, srcModelOffset, srcModel.meshIndex,
                                                        srcModel.numMeshes, sizeof(Mesh53), "R2 mesh array");
            const auto meshesOffset = AppendZeroBytes(output, static_cast<size_t>(srcModel.numMeshes) * sizeof(Mesh52));
            dstModel.meshIndex = static_cast<int32>(meshesOffset - dstModelOffset);
            WriteObject(output, dstModelOffset, dstModel);
            for (int32 meshIndex = 0; meshIndex < srcModel.numMeshes; ++meshIndex) {
                const auto srcMeshOffset = static_cast<size_t>(sourceMeshesOffset) +
                                           static_cast<size_t>(meshIndex) * sizeof(Mesh53);
                const auto srcMesh = ReadObject<Mesh53>(source, srcMeshOffset, "R2 mesh");
                Require(srcMesh.numFlexes == 0, "unsupported vertex-flex mesh; static conversion requires zero mesh flexes");
                Mesh52 dstMesh{};
                dstMesh.material = srcMesh.material;
                dstMesh.modelIndex = static_cast<int32>(dstModelOffset) - static_cast<int32>(meshesOffset + static_cast<size_t>(meshIndex) * sizeof(Mesh52));
                dstMesh.numVertices = srcMesh.numVertices;
                dstMesh.vertexOffset = srcMesh.vertexOffset;
                dstMesh.materialType = srcMesh.materialType;
                dstMesh.materialParam = srcMesh.materialParam;
                dstMesh.meshID = srcMesh.meshID;
                dstMesh.center = srcMesh.center;
                dstMesh.vertexLODData = srcMesh.vertexLODData;
                const auto dstMeshOffset = static_cast<size_t>(meshesOffset) + static_cast<size_t>(meshIndex) * sizeof(Mesh52);
                WriteObject(output, dstMeshOffset, dstMesh);
            }
            if (srcModel.numAttachments != 0) {
                const auto sourceAttachmentsOffset = ArrayOffset(source, srcModelOffset, srcModel.attachmentIndex,
                                                                 srcModel.numAttachments, sizeof(Attachment),
                                                                 "R2 model attachment array");
                const auto attachmentsOffset = AppendZeroBytes(output, static_cast<size_t>(srcModel.numAttachments) * sizeof(Attachment));
                dstModel.attachmentIndex = static_cast<int32>(attachmentsOffset - dstModelOffset);
                WriteObject(output, dstModelOffset, dstModel);
                for (int32 a = 0; a < srcModel.numAttachments; ++a) {
                    const auto srcAttachmentOffset = static_cast<size_t>(sourceAttachmentsOffset) +
                                                     static_cast<size_t>(a) * sizeof(Attachment);
                    const auto attachment = ReadObject<Attachment>(source, srcAttachmentOffset, "R2 attachment");
                    const auto dstAttachmentOffset = static_cast<size_t>(attachmentsOffset) + static_cast<size_t>(a) * sizeof(Attachment);
                    Attachment copy = attachment;
                    copy.nameIndex = 0;
                    WriteObject(output, dstAttachmentOffset, copy);
                    StoreRelativeString(output, dstAttachmentOffset, offsetof(Attachment, nameIndex),
                                        SourceRecordString(source, srcAttachmentOffset, attachment.nameIndex, "attachment name"));
                }
            }
        }
    }
}

int32 LinearBoneByteExtent(std::span<const uint8> source, int32 absoluteOffset,
                                  const LinearBone& linear) {
    Require(linear.numBones >= 0 && linear.numBones <= 256, "linear-bone count is invalid");
    uint64 end = sizeof(LinearBone);
    const std::array<std::pair<int32, size_t>, 9> arrays{{
        {linear.flagsIndex, sizeof(int32)}, {linear.parentIndex, sizeof(int32)},
        {linear.positionIndex, sizeof(Vec3)}, {linear.quaternionIndex, sizeof(Quaternion)},
        {linear.rotationIndex, sizeof(Euler)}, {linear.poseToBoneIndex, sizeof(Matrix3x4)},
        {linear.positionScaleIndex, sizeof(Vec3)}, {linear.rotationScaleIndex, sizeof(Vec3)},
        {linear.alignmentIndex, sizeof(Quaternion)}}};
    for (const auto& [offset, elementSize] : arrays) {
        if (offset == 0) continue;
        Require(offset >= static_cast<int32>(sizeof(LinearBone)), "linear-bone array overlaps its header");
        const auto bytes = ArrayBytes(linear.numBones, elementSize, "linear-bone array");
        Require(Range(source.size(), static_cast<int64>(absoluteOffset) + offset, bytes),
                "linear-bone array is outside the R2 MDL");
        end = std::max(end, static_cast<uint64>(offset) + bytes);
    }
    Require(end <= static_cast<uint64>(std::numeric_limits<int32>::max()), "linear-bone block is too large");
    return static_cast<int32>(end);
}

void AppendMappedSecondaryHeader(std::span<const uint8> source, const Header53& in,
                                 std::vector<uint8>& output, Header52& out,
                                 size_t hdr2Offset, Header2R1& hdr2, bool degraded) {
    hdr2.numSrcBoneTransform = in.numSrcBoneTransform;
    hdr2.illumPositionAttachmentIndex = in.illumPositionAttachmentIndex;
    hdr2.numBoneFlexDrivers = 0;
    hdr2.boneFlexDriverIndex = 0;
    hdr2.nameIndex = 0;
    if (in.numSrcBoneTransform != 0) {
        CheckArray(source, in.srcBoneTransformIndex, in.numSrcBoneTransform, sizeof(SourceBoneTransform), "R2 source-bone transform array");
        const auto destination = AppendZeroBytes(output, static_cast<size_t>(in.numSrcBoneTransform) * sizeof(SourceBoneTransform));
        hdr2.srcBoneTransformIndex = static_cast<int32>(destination - hdr2Offset);
        for (int32 i = 0; i < in.numSrcBoneTransform; ++i) {
            const auto srcOffset = static_cast<size_t>(in.srcBoneTransformIndex) + static_cast<size_t>(i) * sizeof(SourceBoneTransform);
            auto value = ReadObject<SourceBoneTransform>(source, srcOffset, "R2 source-bone transform");
            const auto dstOffset = static_cast<size_t>(destination) + static_cast<size_t>(i) * sizeof(SourceBoneTransform);
            value.nameIndex = 0;
            WriteObject(output, dstOffset, value);
            StoreRelativeString(output, dstOffset, offsetof(SourceBoneTransform, nameIndex),
                                SourceRecordString(source, srcOffset, ReadObject<SourceBoneTransform>(source, srcOffset, "R2 source-bone transform").nameIndex,
                                                   "source-bone transform name"));
        }
    } else {
        hdr2.srcBoneTransformIndex = 0;
    }
    if (in.linearBoneIndex != 0 && !degraded) {
        const auto linear = ReadObject<LinearBone>(source, in.linearBoneIndex, "R2 linear-bone header");
        const auto extent = LinearBoneByteExtent(source, in.linearBoneIndex, linear);
        Require(Range(source.size(), in.linearBoneIndex, static_cast<uint64>(extent)), "R2 linear-bone block is outside the MDL");
        const auto destination = AppendBytes(output, source.data() + in.linearBoneIndex, static_cast<size_t>(extent));
        hdr2.linearBoneIndex = static_cast<int32>(destination - hdr2Offset);
    } else {
        hdr2.linearBoneIndex = 0;
    }
    // Animated R2 models carry per-triangle collision blocks of other versions; R1 reads version 2
    // only, so a degraded model without a valid block simply has no per-triangle collision.
    bool keepPerTri = in.perTriIndex != 0;
    if (degraded && keepPerTri) {
        try {
            keepPerTri = in.perTriNodeCount >= 0 && in.perTriLeafCount >= 0 && in.perTriVertCount >= 0 &&
                ReadObject<PerTriHeader>(source, in.perTriIndex, "R2 per-triangle collision header").version == 2 &&
                Range(source.size(), in.perTriIndex, sizeof(PerTriHeader) +
                    static_cast<uint64>(in.perTriNodeCount) * 0x14u +
                    static_cast<uint64>(in.perTriLeafCount) * 0x70u +
                    static_cast<uint64>(in.perTriVertCount) * 6u);
        } catch (const ConvertFailure&) {
            keepPerTri = false;
        }
    }
    if (degraded && !keepPerTri) {
        hdr2.perTriIndex = 0;
    } else if (in.perTriIndex != 0) {
        Require(in.perTriNodeCount >= 0 && in.perTriLeafCount >= 0 && in.perTriVertCount >= 0,
                "per-triangle collision counts are negative");
        const auto pertri = ReadObject<PerTriHeader>(source, in.perTriIndex, "R2 per-triangle collision header");
        Require(pertri.version == 2, "unsupported per-triangle collision version; R1 accepts version 2 only");
        const uint64 dataSize = sizeof(PerTriHeader) +
            static_cast<uint64>(in.perTriNodeCount) * 0x14u +
            static_cast<uint64>(in.perTriLeafCount) * 0x70u +
            static_cast<uint64>(in.perTriVertCount) * 6u;
        Require(Range(source.size(), in.perTriIndex, dataSize), "R2 per-triangle collision block is outside the MDL");
        const auto destination = AppendBytes(output, source.data() + in.perTriIndex, static_cast<size_t>(dataSize));
        hdr2.perTriIndex = static_cast<int32>(destination - hdr2Offset);
        hdr2.perTriNodeCount = in.perTriNodeCount;
        hdr2.perTriLeafCount = in.perTriLeafCount;
        hdr2.perTriVertCount = in.perTriVertCount;
    } else {
        Require(in.perTriNodeCount == 0 && in.perTriLeafCount == 0 && in.perTriVertCount == 0,
                "per-triangle collision counts are present without their data block");
        hdr2.perTriIndex = 0;
    }
    if (in.unknownStringOffset != 0) {
        const auto unknown = SourceGlobalString(source, in.unknownStringOffset, "R2 secondary-header string");
        const auto stringOffset = AppendString(output, unknown);
        hdr2.unknownStringOffset = static_cast<int32>(stringOffset - hdr2Offset);
    } else {
        hdr2.unknownStringOffset = 0;
    }
    const auto modelName = SourceGlobalString(source, in.nameOffset, "R2 model name");
    const auto modelNameOffset = AppendString(output, modelName);
    hdr2.nameIndex = static_cast<int32>(modelNameOffset - hdr2Offset);
    out.studioHdr2Index = static_cast<int32>(hdr2Offset);
}

// Subset requirements that still apply when the animation data is dropped.
void CheckR2DegradedSubset(const Header53& hdr) {
    const auto flags = static_cast<uint32>(hdr.flags);
    Require((flags & kStudioExtraWeightsOrFlexes) == 0, "unsupported extra bone weights or flex flag in R2 MDL");
    Require((flags & kStudioSubdivisionSurface) == 0, "unsupported subdivision-surface mesh data");
    Require(hdr.numBodyParts > 0, "model has no bodyparts");
    Require(hdr.numBones >= 0 && hdr.numBones <= 256, "R2 bone count is outside the supported 0..256 range");
    Require(hdr.numTextures >= 0 && hdr.numTextures <= 168,
            "R1 texture count exceeds the loader limit of 168");
    Require(hdr.numSkinRef >= 0 && hdr.numSkinFamilies >= 0, "skin-table counts are negative");
    if (hdr.numSkinFamilies != 0)
        Require(hdr.numSkinRef != 0, "skin families are present without skin references");
}

void CheckR2StaticSubset(const Header53& hdr, std::span<const uint8> source) {
    Require(hdr.numLocalAnim == 1 && hdr.numLocalSeq == 1,
            "unsupported animation layout; static subset requires one reference animation and sequence");
    CheckArray(source, hdr.localAnimIndex, hdr.numLocalAnim, sizeof(AnimDesc53), "R2 animation description");
    CheckArray(source, hdr.localSeqIndex, hdr.numLocalSeq, sizeof(Sequence53), "R2 sequence description");
    const auto animOffset = static_cast<size_t>(hdr.localAnimIndex);
    const auto anim = ReadObject<AnimDesc53>(source, animOffset, "R2 reference animation");
    Require(SourceRecordString(source, animOffset, anim.nameIndex, "R2 animation name") == "@ref",
            "unsupported animation; expected the single @ref static pose");
    Require(anim.numFrames == 1 && anim.fps > 0.0f,
            "unsupported animation; static reference pose must have one frame and a positive frame rate");
    Require(anim.numMovements == 0 && anim.movementIndex == 0 && anim.frameMovementIndex == 0,
            "unsupported movement animation data in the static reference pose");
    Require(anim.numIkRules == 0 && anim.ikRuleIndex == 0 &&
            anim.numLocalHierarchy == 0 && anim.localHierarchyIndex == 0 &&
            anim.sectionIndex == 0 && anim.sectionFrames == 0,
            "unsupported IK, hierarchy, or section data in the static reference pose");
    Require(anim.animIndex != 0, "static reference pose has no empty animation sentinel");
    const auto animDataOffset = RelativeAbsolute(animOffset, anim.animIndex, "R2 reference animation data");
    Require(Range(source.size(), animDataOffset, 6), "R2 reference animation sentinel is outside the MDL");
    const auto sentinelBone = ReadObject<uint8>(source, animDataOffset + 4, "R2 reference animation sentinel");
    const auto sentinelFlags = ReadObject<uint8>(source, animDataOffset + 5, "R2 reference animation sentinel");
    Require(sentinelBone == 0xff && sentinelFlags == 0,
            "unsupported animated reference pose; only the empty one-frame static sentinel is supported");

    const auto seqOffset = static_cast<size_t>(hdr.localSeqIndex);
    const auto seq = ReadObject<Sequence53>(source, seqOffset, "R2 static reference sequence");
    Require(SourceRecordString(source, seqOffset, seq.labelIndex, "R2 sequence label") == "ref",
            "unsupported sequence; expected the single ref static sequence");
    Require(seq.numEvents == 0 && seq.numBlends == 1 && seq.groupSize[0] == 1 && seq.groupSize[1] == 1,
            "unsupported static sequence events or blend layout");
    Require(seq.numIkRules == 0 && seq.numAutoLayers == 0 && seq.numIkLocks == 0 &&
            seq.numActivityModifiers == 0 && seq.keyValueSize == 0 && seq.movementIndex == 0,
            "unsupported IK, layer, activity, keyvalue, or movement data in the static sequence");
    const auto animIndexOffset = ArrayOffset(source, seqOffset, seq.animIndexIndex, 1,
                                             sizeof(int16), "R2 sequence animation index");
    Require(ReadObject<int16>(source, animIndexOffset, "R2 sequence animation index") == 0,
            "static sequence does not select the @ref animation");

    Require(hdr.numBoneControllers == 0, "unsupported bone controllers in a static prop");
    Require(hdr.numLocalNodes == 0, "unsupported animation transition nodes in a static prop");
    Require(hdr.numFlexDesc == 0 && hdr.numFlexControllers == 0 && hdr.numFlexRules == 0,
            "unsupported flex descriptors/controllers/rules in a static prop");
    Require(hdr.numIkChains == 0, "unsupported IK chains in a static prop");
    Require(hdr.numLocalPoseParameters == 0, "unsupported pose parameters in a static prop");
    Require(hdr.numLocalIkAutoPlayLocks == 0, "unsupported IK autoplay locks in a static prop");
    Require(hdr.numIncludeModels == 0, "unsupported included models in a static prop");
    Require(hdr.uiPanelCount == 0, "unsupported R2 UI panel model data");
    Require(hdr.numBoneFlexDrivers == 0, "unsupported bone-flex driver data");
    Require(hdr.boneFollowerCount == 0, "unsupported R2 bone followers");
    const auto flags = static_cast<uint32>(hdr.flags);
    Require((flags & kStudioStaticProp) != 0, "input MDL is not marked as a static prop");
    Require((flags & kStudioExtraWeightsOrFlexes) == 0, "unsupported extra bone weights or flex flag in R2 MDL");
    Require((flags & kStudioSubdivisionSurface) == 0, "unsupported subdivision-surface mesh data");
    Require((flags & ~(kR1StudioFlagMask | kR2OnlyFlag)) == 0,
            "R2 MDL contains flags not recognized by the static converter");
    Require(hdr.numBodyParts > 0, "model has no bodyparts");
    Require(hdr.numBones >= 0 && hdr.numBones <= 256, "R2 bone count is outside the supported 0..256 range");
    Require(hdr.numTextures >= 0 && hdr.numTextures <= 168,
            "R1 texture count exceeds the loader limit of 168");
    Require(hdr.numSkinRef >= 0 && hdr.numSkinFamilies >= 0, "skin-table counts are negative");
    if (hdr.numSkinFamilies != 0)
        Require(hdr.numSkinRef != 0, "skin families are present without skin references");
}

bool IsStaticReferenceLayout(const Header53& hdr, std::span<const uint8> source) {
    try {
        CheckR2StaticSubset(hdr, source);
        return true;
    } catch (const ConvertFailure&) {
        return false;
    }
}
Header52 ConvertHeader(const Header53& in) {
    Header52 out{};
    out.id = kIDST;
    out.version = kModelVersionR1;
    out.checksum = in.checksum;
    std::memcpy(out.name, in.name, sizeof(out.name));
    out.eyePosition = in.eyePosition;
    out.illumPosition = in.illumPosition;
    out.hullMin = in.hullMin;
    out.hullMax = in.hullMax;
    out.viewMin = in.viewMin;
    out.viewMax = in.viewMax;
    out.flags = (in.flags & static_cast<int32>(kR1StudioFlagMask)) | kStudioUsesEnvCubemap;
    out.numBones = in.numBones;
    out.numBoneControllers = 0;
    out.numHitboxSets = in.numHitboxSets;
    out.numLocalAnim = 0;
    out.numLocalSeq = 0;
    out.activityListVersion = 0;
    out.eventsIndexed = 0;
    out.numTextures = in.numTextures;
    out.numCdTextures = in.numCdTextures;
    out.numSkinRef = in.numSkinRef;
    out.numSkinFamilies = in.numSkinFamilies;
    out.numBodyParts = in.numBodyParts;
    out.numLocalAttachments = in.numLocalAttachments;
    out.numLocalNodes = 0;
    out.numFlexDesc = out.numFlexControllers = out.numFlexRules = 0;
    out.numIkChains = 0;
    out.numMouths = 0;
    out.numLocalPoseParameters = 0;
    out.keyValueSize = in.keyValueSize;
    out.mass = in.mass;
    out.contents = in.contents;
    out.numIncludeModels = 0;
    out.constantDirectionalLightDot = in.constantDirectionalLightDot;
    out.rootLOD = in.rootLOD;
    out.numAllowedRootLODs = in.numAllowedRootLODs;
    out.defaultFadeDist = in.defaultFadeDist;
    out.vertAnimFixedPointScale = in.vertAnimFixedPointScale;
    return out;
}

// Material names texture `textureIndex` resolves to, as ListModelMaterials writes them (without the r2m/ prefix).
std::vector<std::string> TextureMaterialNames(std::span<const uint8> source, const Header53& in, int32 textureIndex) {
    std::vector<std::string> names;
    if (textureIndex < 0 || textureIndex >= in.numTextures) return names;
    const auto offset = static_cast<size_t>(in.textureIndex) + static_cast<size_t>(textureIndex) * sizeof(Texture53);
    const auto texture = ReadObject<Texture53>(source, offset, "R2 texture");
    const auto textureName = SourceRecordString(source, offset, texture.nameIndex, "texture name");
    std::vector<std::string> directories;
    for (int32 i = 0; i < in.numCdTextures; ++i) {
        const auto dir = ReadObject<TextureDir>(source, in.cdTextureIndex + static_cast<int64>(i) * sizeof(TextureDir),
                                                "R2 texture directory");
        directories.push_back(SourceGlobalString(source, dir.nameIndex, "texture-directory name"));
    }
    if (directories.empty()) directories.emplace_back();
    for (const auto& directory : directories) {
        std::string name = directory + textureName;
        std::replace(name.begin(), name.end(), '\\', '/');
        while (!name.empty() && name.front() == '/') name.erase(name.begin());
        if (!name.empty()) names.push_back(std::move(name));
    }
    return names;
}

// Writes the R2 opacity of blend-to-transparent overlay meshes into the VVC vertex alpha (ModelInput::fadeMaterial).
// Vertices: VVD records of 48 bytes (UV at 40) from Model::vertexIndex, colours from Model::colorIndex, both + Mesh::vertexOffset;
// those are LOD 0 indices, which the VVD fixup table (when present) maps to the stored order of the VVD and VVC data alike.
void ApplyFadeAlpha(std::span<const uint8> source, const Header53& in, const std::vector<uint8>& vvd,
                    std::vector<uint8>& vvc, const ModelInput& input) {
    constexpr size_t kVertexBytes = 48, kUvOffset = 40;
    if (!input.fadeMaterial || vvc.empty()) return;
    const auto vvdHeader = ReadObject<VVDHeader>(vvd, 0, "VVD header");
    const auto vvcHeader = ReadObject<VVCHeader>(vvc, 0, "VVC header");
    if (vvcHeader.colorDataStart == 0) return;
    const size_t vertexCount = static_cast<size_t>(vvdHeader.numLODVertices[0]);
    std::vector<size_t> stored;   // LOD 0 index -> stored index; empty = identity
    for (int32 f = 0; f < vvdHeader.numFixups; ++f) {
        struct Fixup { int32 lod, sourceVertexID, numVertices; };
        const auto fixup = ReadObject<Fixup>(vvd, vvdHeader.fixupTableStart + static_cast<int64>(f) * sizeof(Fixup), "VVD fixup");
        Require(fixup.sourceVertexID >= 0 && fixup.numVertices >= 0, "VVD fixup out of range");
        for (int32 v = 0; v < fixup.numVertices; ++v) stored.push_back(static_cast<size_t>(fixup.sourceVertexID) + v);
    }
    std::unordered_map<int32, std::optional<FadeMask>> fades;
    auto fadeFor = [&](int32 material) -> const FadeMask* {
        int32 textureIndex = material;
        if (in.numSkinRef > 0 && in.numSkinFamilies > 0 && material >= 0 && material < in.numSkinRef)
            textureIndex = ReadObject<int16>(source, static_cast<size_t>(in.skinIndex) +
                                                    static_cast<size_t>(material) * sizeof(int16), "R2 skin table");
        auto [it, inserted] = fades.try_emplace(textureIndex);
        if (inserted) {
            for (const auto& name : TextureMaterialNames(source, in, textureIndex)) {
                FadeMask fade;
                if (input.fadeMaterial(name, fade) && fade.width && fade.height &&
                    fade.plane.size() == static_cast<size_t>(fade.width) * fade.height) {
                    it->second = std::move(fade);
                    break;
                }
            }
        }
        return it->second ? &*it->second : nullptr;
    };
    auto sample = [](const FadeMask& f, float u, float v) {
        const float x = u * static_cast<float>(f.width) - 0.5f, y = v * static_cast<float>(f.height) - 0.5f;
        const float fx = std::floor(x), fy = std::floor(y);
        const float tx = x - fx, ty = y - fy;
        auto at = [&](int64 px, int64 py) {
            const int64 w = f.width, h = f.height;
            px = ((px % w) + w) % w;
            py = ((py % h) + h) % h;
            return static_cast<float>(f.plane[static_cast<size_t>(py * w + px)]) / 255.0f;
        };
        const auto ix = static_cast<int64>(fx), iy = static_cast<int64>(fy);
        return (at(ix, iy) * (1 - tx) + at(ix + 1, iy) * tx) * (1 - ty) + (at(ix, iy + 1) * (1 - tx) + at(ix + 1, iy + 1) * tx) * ty;
    };
    for (int32 b = 0; b < in.numBodyParts; ++b) {
        const auto bodyOffset = static_cast<size_t>(in.bodyPartIndex) + static_cast<size_t>(b) * sizeof(BodyPart);
        const auto body = ReadObject<BodyPart>(source, bodyOffset, "R2 bodypart");
        const auto modelsOffset = ArrayOffset(source, bodyOffset, body.modelIndex, body.numModels, sizeof(Model53), "R2 model array");
        for (int32 m = 0; m < body.numModels; ++m) {
            const auto modelOffset = static_cast<size_t>(modelsOffset) + static_cast<size_t>(m) * sizeof(Model53);
            const auto model = ReadObject<Model53>(source, modelOffset, "R2 model");
            const auto meshesOffset = ArrayOffset(source, modelOffset, model.meshIndex, model.numMeshes, sizeof(Mesh53), "R2 mesh array");
            for (int32 k = 0; k < model.numMeshes; ++k) {
                const auto mesh = ReadObject<Mesh53>(source, static_cast<size_t>(meshesOffset) + static_cast<size_t>(k) * sizeof(Mesh53),
                                                     "R2 mesh");
                const FadeMask* fade = fadeFor(mesh.material);
                if (!fade) continue;
                const float ramp = std::max(0.0f, fade->ramp);
                for (int32 i = 0; i < mesh.numVertices; ++i) {
                    const auto vertex = static_cast<size_t>(model.vertexIndex) / kVertexBytes + static_cast<size_t>(mesh.vertexOffset) + i;
                    const auto colour = static_cast<size_t>(model.colorIndex) / 4 + static_cast<size_t>(mesh.vertexOffset) + i;
                    Require(vertex < vertexCount && colour < vertexCount && (stored.empty() || (vertex < stored.size() && colour < stored.size())),
                            "overlay mesh vertices are outside the LOD 0 vertices");
                    const size_t vertexStored = stored.empty() ? vertex : stored[vertex];
                    const size_t colourStored = stored.empty() ? colour : stored[colour];
                    const auto uvAt = static_cast<size_t>(vvdHeader.vertexDataStart) + vertexStored * kVertexBytes + kUvOffset;
                    const auto alphaAt = static_cast<size_t>(vvcHeader.colorDataStart) + colourStored * 4 + 3;
                    Require(uvAt + 8 <= vvd.size() && alphaAt < vvc.size(), "overlay mesh vertices are outside the VVD / VVC data");
                    float uv[2];
                    std::memcpy(uv, vvd.data() + uvAt, sizeof(uv));
                    const float a = static_cast<float>(vvc[alphaAt]) / 255.0f;
                    const float w = std::clamp((ramp + 1.0f) * a - ramp * (1.0f - sample(*fade, uv[0], uv[1])), 0.0f, 1.0f);
                    vvc[alphaAt] = static_cast<uint8>(std::lround(255.0f * (1.0f - w)));
                }
            }
        }
    }
}

} // namespace

bool ConvertModelR2ToR1(const ModelInput& input, ModelOutput& output, std::string& error) {
    output = {};
    error.clear();
    try {
        const auto in = ReadObject<Header53>(input.mdl, 0, "R2 MDL header");
        Require(in.id == kIDST && in.version == kModelVersionR2, "input is not an IDST MDL version 53 file");
        Require(in.length >= static_cast<int32>(sizeof(Header53)) &&
                static_cast<size_t>(in.length) <= input.mdl.size(), "R2 MDL declared length is outside its input buffer");
        const auto sourceMDL = input.mdl.first(static_cast<size_t>(in.length));
        Require(in.nameOffset != 0, "R2 MDL has a null internal model-name offset");
        (void)SourceGlobalString(sourceMDL, in.nameOffset, "R2 model name");
        // A model with real animations (or a non-empty reference pose) is degraded to its bind pose
        // instead of being refused: see IsStaticReferenceLayout / AppendMappedStaticAnimation.
        const bool degraded = !IsStaticReferenceLayout(in, sourceMDL);
        if (degraded)
            CheckR2DegradedSubset(in);
        else
            CheckR2StaticSubset(in, sourceMDL);
        Require(in.keyValueSize >= 0, "R2 keyvalue data size is negative");
        if (in.keyValueSize != 0)
            Require(Range(static_cast<size_t>(in.length), in.keyValueIndex, static_cast<uint64>(in.keyValueSize)),
                    "R2 keyvalue data is outside the MDL");
        if (in.surfacePropIndex != 0)
            (void)SourceGlobalString(sourceMDL, in.surfacePropIndex, "R2 surface property");

        const auto vvdBytes = EmbeddedOrExternal(sourceMDL, in.vvdOffset, in.vvdSize, input.vvd, "R2 VVD");
        const auto vtxBytes = EmbeddedOrExternal(sourceMDL, in.vtxOffset, in.vtxSize, input.vtx, "R2 VTX");
        const auto vvcBytes = EmbeddedOrExternal(sourceMDL, in.vvcOffset, in.vvcSize, input.vvc, "R2 VVC");
        const auto phyBytes = EmbeddedOrExternal(sourceMDL, in.phyOffset, in.phySize, input.phy, "R2 PHY");
        const auto flags = static_cast<uint32>(in.flags);
        Require((flags & (kStudioVVC | kStudioUV2)) == 0 || !vvcBytes.empty(),
                "R2 MDL requires a VVC companion, but none was supplied or embedded");
        Require(in.phySize == 0 || !phyBytes.empty(), "R2 PHY section is missing");
        Require(in.numBones == 0 || in.boneIndex != 0, "R2 bone count is nonzero but bone array offset is null");
        CheckArray(sourceMDL, in.boneIndex, in.numBones, sizeof(Bone53), "R2 bone array");
        if (in.numBoneControllers != 0)
            CheckArray(sourceMDL, in.boneControllerIndex, in.numBoneControllers, 0x24, "R2 bone-controller array");
        const auto skinEntries = static_cast<uint64>(in.numSkinRef) *
                                 static_cast<uint64>(in.numSkinFamilies);
        Require(skinEntries <= kMaxRecords, "R2 skin table exceeds the converter limit");
        if (skinEntries != 0)
            CheckArray(sourceMDL, in.skinIndex, static_cast<int32>(skinEntries),
                       sizeof(int16), "R2 skin table");

        std::vector<uint8> mdl(sizeof(Header52) + sizeof(Header2R1), 0);
        Header52 outHdr = ConvertHeader(in);
        Header2R1 outHdr2{};
        const size_t hdr2Offset = sizeof(Header52);
        outHdr2.maxEyeDeflection = 0.0f;

        if (in.numBones != 0) {
            const auto destination = AppendZeroBytes(mdl, static_cast<size_t>(in.numBones) * sizeof(Bone52));
            outHdr.boneIndex = destination;
            for (int32 i = 0; i < in.numBones; ++i) {
                const auto sourceOffset = static_cast<size_t>(in.boneIndex) + static_cast<size_t>(i) * sizeof(Bone53);
                const auto sourceBone = ReadObject<Bone53>(sourceMDL, sourceOffset, "R2 bone");
                Require(sourceBone.parent == -1 || (sourceBone.parent >= 0 && sourceBone.parent < in.numBones),
                        "R2 bone parent index is outside the bone array");
                AppendMappedBone(sourceMDL, sourceOffset, mdl,
                    static_cast<int32>(destination + static_cast<size_t>(i) * sizeof(Bone52)), degraded);
            }
        } else {
            outHdr.boneIndex = 0;
        }

        AppendMappedHitboxes(sourceMDL, in, mdl, outHdr);
        AppendMappedTextures(sourceMDL, in, mdl, outHdr);
        if (degraded) {
            const auto savedSize = mdl.size();
            const Header52 savedHeader = outHdr;
            try {
                output.note = AppendConvertedAnimations(sourceMDL, in, mdl, outHdr);
            } catch (const ConvertFailure& failure) {
                mdl.resize(savedSize);
                outHdr = savedHeader;
                AppendMappedStaticAnimation(sourceMDL, in, mdl, outHdr, true);
                output.note = std::string("bind pose only: ") + failure.what();
            }
        } else {
            std::vector<SpinVariant> spins;
            const std::string internalName = SourceGlobalString(sourceMDL, in.nameOffset, "R2 model name");
            std::string lowered(internalName);
            for (auto& ch : lowered) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            std::replace(lowered.begin(), lowered.end(), '\\', '/');
            for (const auto& model : SpinModels())
                if (lowered == model.name) spins = model.variants;
            AppendMappedStaticAnimation(sourceMDL, in, mdl, outHdr, false, spins);
            if (!spins.empty()) {
                // STUDIOHDR_FLAGS_STATIC_PROP models are drawn in their reference pose and never animated.
                outHdr.flags &= ~static_cast<int32>(kStudioStaticProp);
                output.note = "spin: " + std::to_string(spins.size()) + " rotation sequences";
            }
        }
        AppendMappedAttachments(sourceMDL, in.localAttachmentIndex, in.numLocalAttachments, mdl, outHdr);
        AppendMappedBodyParts(sourceMDL, in, mdl, outHdr);

        if (skinEntries != 0) {
            const auto skinBytes = static_cast<size_t>(skinEntries) * sizeof(int16);
            outHdr.skinIndex = AppendBytes(mdl, sourceMDL.data() + in.skinIndex, skinBytes);
        } else {
            outHdr.skinIndex = 0;
        }
        if (in.surfacePropIndex != 0) {
            outHdr.surfacePropIndex = AppendString(mdl, SourceGlobalString(sourceMDL, in.surfacePropIndex, "R2 surface property"));
        }
        if (in.keyValueSize != 0) {
            outHdr.keyValueIndex = AppendBytes(mdl, sourceMDL.data() + in.keyValueIndex, static_cast<size_t>(in.keyValueSize));
        } else {
            outHdr.keyValueIndex = 0;
            outHdr.keyValueSize = 0;
        }

        AppendMappedSecondaryHeader(sourceMDL, in, mdl, outHdr, hdr2Offset, outHdr2, degraded);
        WriteObject(mdl, hdr2Offset, outHdr2);
        outHdr.length = static_cast<int32>(mdl.size());
        WriteObject(mdl, 0, outHdr);

        CopyAndSetChecksum(vvdBytes, output.vvd, offsetof(VVDHeader, checksum), in.checksum, "R2 VVD");
        CopyAndSetChecksum(vtxBytes, output.vtx, offsetof(VTXHeader, checksum), in.checksum, "R2 VTX");
        if (!vvcBytes.empty())
            CopyAndSetChecksum(vvcBytes, output.vvc, offsetof(VVCHeader, checksum), in.checksum, "R2 VVC");
        ApplyFadeAlpha(sourceMDL, in, output.vvd, output.vvc, input);
        const auto vvdHeader = ValidateVVD(output.vvd, in.checksum);
        if (!output.vvc.empty()) ValidateVVC(output.vvc, vvdHeader, in.checksum, flags);
        ValidateVTX(output.vtx, mdl, outHdr);
        if (!phyBytes.empty()) {
            ValidatePHY(phyBytes);
            output.phy.assign(phyBytes.begin(), phyBytes.end());
        }
        output.mdl = std::move(mdl);
        if (!VerifyModelR1(output, error)) {
            output = {};
            return false;
        }
        return true;
    } catch (const ConvertFailure& failure) {
        output = {};
        error = failure.what();
        return false;
    } catch (const std::exception& failure) {
        output = {};
        error = std::string("internal conversion error: ") + failure.what();
        return false;
    }
}

bool ListModelMaterials(std::span<const uint8> r2Mdl, std::vector<std::string>& names, std::string& error) {
    names.clear();
    error.clear();
    try {
        const auto in = ReadObject<Header53>(r2Mdl, 0, "R2 MDL header");
        Require(in.id == kIDST && in.version == kModelVersionR2, "input is not an IDST MDL version 53 file");
        Require(in.length >= static_cast<int32>(sizeof(Header53)) &&
                static_cast<size_t>(in.length) <= r2Mdl.size(), "R2 MDL declared length is outside its input buffer");
        const auto source = r2Mdl.first(static_cast<size_t>(in.length));
        Require(in.numTextures >= 0 && in.numTextures <= 168, "R2 texture count is outside 0..168");
        Require(in.numCdTextures >= 0 && in.numCdTextures <= 64, "R2 texture-directory count is outside 0..64");
        if (in.numTextures == 0)
            return true;
        CheckArray(source, in.textureIndex, in.numTextures, sizeof(Texture53), "R2 texture array");
        std::vector<std::string> directories;
        if (in.numCdTextures != 0) {
            CheckArray(source, in.cdTextureIndex, in.numCdTextures, sizeof(TextureDir), "R2 texture-directory array");
            for (int32 i = 0; i < in.numCdTextures; ++i) {
                const auto dir = ReadObject<TextureDir>(source,
                    in.cdTextureIndex + static_cast<int64>(i) * sizeof(TextureDir), "R2 texture directory");
                directories.push_back(SourceGlobalString(source, dir.nameIndex, "texture-directory name"));
            }
        } else {
            directories.emplace_back();
        }
        for (int32 i = 0; i < in.numTextures; ++i) {
            const auto offset = static_cast<size_t>(in.textureIndex) + static_cast<size_t>(i) * sizeof(Texture53);
            const auto texture = ReadObject<Texture53>(source, offset, "R2 texture");
            const auto textureName = SourceRecordString(source, offset, texture.nameIndex, "texture name");
            for (const auto& directory : directories) {
                std::string name = directory + textureName;
                for (char& c : name) {
                    if (c == '\\') c = '/';
                }
                while (!name.empty() && name.front() == '/') name.erase(name.begin());
                if (name.empty()) continue;
                name.insert(0, "r2m/");
                bool seen = false;
                for (const auto& existing : names) seen = seen || existing == name;
                if (!seen) names.push_back(std::move(name));
            }
        }
        return true;
    } catch (const std::exception& exception) {
        names.clear();
        error = exception.what();
        return false;
    }
}


bool VerifyModelR1(const ModelOutput& model, std::string& error) {
    error.clear();
    try {
        const std::span<const uint8> mdl(model.mdl);
        const auto hdr = ReadObject<Header52>(mdl, 0, "R1 MDL header");
        Require(hdr.id == kIDST && hdr.version == kModelVersionR1,
                "output is not an IDST MDL version 52 file");
        Require(hdr.length >= static_cast<int32>(sizeof(Header52)) &&
                static_cast<size_t>(hdr.length) == mdl.size(),
                "R1 MDL length does not match the output buffer");
        Require(hdr.numLocalAnim >= 1 && hdr.numLocalSeq >= 1 && hdr.numLocalAnim <= 4096 && hdr.numLocalSeq <= 4096,
                "R1 output needs at least the reference animation and sequence");
        CheckArray(mdl, hdr.localAnimIndex, hdr.numLocalAnim, sizeof(AnimDesc52), "R1 animation description");
        CheckArray(mdl, hdr.localSeqIndex, hdr.numLocalSeq, sizeof(Sequence52), "R1 sequence description");
        for (int32 a = 0; a < hdr.numLocalAnim; ++a) {
            const auto animOffset = static_cast<size_t>(hdr.localAnimIndex) + static_cast<size_t>(a) * sizeof(AnimDesc52);
            const auto anim = ReadObject<AnimDesc52>(mdl, animOffset, "R1 animation");
            (void)SourceRecordString(mdl, animOffset, anim.nameIndex, "R1 animation name");
            Require(anim.numFrames >= 1 && anim.fps > 0.0f, "R1 animation has no frames or a non-positive frame rate");
            Require(anim.numMovements == 0 && anim.numIkRules == 0 && anim.numLocalHierarchy == 0 && anim.animBlock == 0,
                    "R1 animation has unsupported movement, IK, hierarchy, or block data");
            Require(anim.animIndex != 0, "R1 animation has no data");
            Require(anim.sectionFrames >= 0 && (anim.sectionFrames == 0) == (anim.sectionIndex == 0),
                    "R1 animation section table is inconsistent");
            const auto frames = AnimBlockFrames(anim.numFrames, anim.sectionFrames);
            if (anim.sectionFrames == 0) {
                const auto blockOffset = RelativeAbsolute(animOffset, anim.animIndex, "R1 animation data");
                (void)ParseR1Block(mdl, blockOffset, anim.numFrames, hdr.numBones);
            } else {
                const auto table = ArrayOffset(mdl, animOffset, anim.sectionIndex, static_cast<int32>(frames.size()),
                                               8, "R1 animation section table");
                for (size_t i = 0; i < frames.size(); ++i) {
                    const auto entry = ReadObject<std::array<int32, 2>>(mdl, table + static_cast<int64>(i) * 8,
                                                                               "R1 animation section");
                    Require(entry[0] == 0, "R1 animation section uses an animation block");
                    (void)ParseR1Block(mdl, RelativeAbsolute(animOffset, entry[1], "R1 section data"), frames[i], hdr.numBones);
                }
            }
        }
        for (int32 s = 0; s < hdr.numLocalSeq; ++s) {
            const auto seqOffset = static_cast<size_t>(hdr.localSeqIndex) + static_cast<size_t>(s) * sizeof(Sequence52);
            const auto seq = ReadObject<Sequence52>(mdl, seqOffset, "R1 sequence");
            (void)SourceRecordString(mdl, seqOffset, seq.labelIndex, "R1 sequence label");
            Require(seq.numBlends == 1 && seq.groupSize[0] == 1 && seq.groupSize[1] == 1 && seq.numEvents == 0 &&
                    seq.numIkRules == 0 && seq.numAutoLayers == 0 && seq.numIkLocks == 0,
                    "R1 sequence is not a single event-free blend");
            const auto blendOffset = ArrayOffset(mdl, seqOffset, seq.animIndexIndex, 1, sizeof(int16),
                                                 "R1 sequence animation index");
            const auto selected = ReadObject<int16>(mdl, blendOffset, "R1 sequence animation index");
            Require(selected >= 0 && selected < hdr.numLocalAnim, "R1 sequence selects an invalid animation");
            if (s == 0)
                Require(selected == 0, "R1 reference sequence does not select the reference animation");
            (void)ArrayOffset(mdl, seqOffset, seq.weightListIndex, hdr.numBones, sizeof(float), "R1 sequence weight list");
        }
        Require(hdr.numBoneControllers == 0 && hdr.numIkChains == 0 &&
                hdr.numLocalPoseParameters == 0,
                "R1 output contains unsupported controllers, IK, or pose parameters");
        Require(hdr.numFlexDesc == 0 && hdr.numFlexControllers == 0 &&
                hdr.numFlexRules == 0 && hdr.numFlexControllerUI == 0,
                "R1 output contains unsupported flex data");
        Require(hdr.numBones >= 0 && hdr.numBones <= 256 && hdr.numTextures <= 168,
                "R1 bone or texture count exceeds the supported loader limits");
        Require(hdr.numSkinRef >= 0 && hdr.numSkinFamilies >= 0,
                "R1 skin counts are negative");
        const auto skinEntries = static_cast<uint64>(hdr.numSkinRef) *
                                 static_cast<uint64>(hdr.numSkinFamilies);
        Require(skinEntries <= kMaxRecords, "R1 skin table exceeds the verifier limit");

        CheckArray(mdl, hdr.boneIndex, hdr.numBones, sizeof(Bone52), "R1 bone array");
        CheckArray(mdl, hdr.hitboxSetIndex, hdr.numHitboxSets, sizeof(HitboxSet), "R1 hitbox-set array");
        CheckArray(mdl, hdr.textureIndex, hdr.numTextures, sizeof(Texture52), "R1 texture array");
        CheckArray(mdl, hdr.cdTextureIndex, hdr.numCdTextures, sizeof(TextureDir), "R1 texture-directory array");
        CheckArray(mdl, hdr.localAttachmentIndex, hdr.numLocalAttachments, sizeof(Attachment),
                   "R1 local attachment array");
        CheckArray(mdl, hdr.bodyPartIndex, hdr.numBodyParts, sizeof(BodyPart), "R1 bodypart array");
        CheckArray(mdl, hdr.skinIndex, static_cast<int32>(skinEntries),
                   sizeof(int16), "R1 skin table");
        if (hdr.surfacePropIndex != 0) (void)SourceGlobalString(mdl, hdr.surfacePropIndex, "R1 surface property");
        if (hdr.keyValueSize != 0) {
            Require(hdr.keyValueSize > 0 &&
                    Range(mdl.size(), hdr.keyValueIndex, static_cast<uint64>(hdr.keyValueSize)),
                    "R1 keyvalue data is outside the MDL");
        }

        for (int32 i = 0; i < hdr.numBones; ++i) {
            const auto offset = static_cast<size_t>(hdr.boneIndex) +
                                static_cast<size_t>(i) * sizeof(Bone52);
            const auto bone = ReadObject<Bone52>(mdl, offset, "R1 bone");
            Require(bone.parent == -1 || (bone.parent >= 0 && bone.parent < hdr.numBones),
                    "R1 bone parent index is outside the bone array");
            Require(bone.procedureType == 0, "R1 output contains an unsupported procedural bone");
            (void)SourceRecordString(mdl, offset, bone.nameIndex, "R1 bone name");
            if (bone.surfacePropIndex != 0)
                (void)SourceRecordString(mdl, offset, bone.surfacePropIndex, "R1 bone surface property", false);
        }
        for (int32 i = 0; i < hdr.numHitboxSets; ++i) {
            const auto setOffset = static_cast<size_t>(hdr.hitboxSetIndex) +
                                   static_cast<size_t>(i) * sizeof(HitboxSet);
            const auto set = ReadObject<HitboxSet>(mdl, setOffset, "R1 hitbox set");
            (void)SourceRecordString(mdl, setOffset, set.nameIndex, "R1 hitbox-set name");
            const auto boxesOffset = ArrayOffset(mdl, setOffset, set.hitboxIndex,
                                                 set.numHitboxes, sizeof(Hitbox52), "R1 hitbox array");
            for (int32 j = 0; j < set.numHitboxes; ++j) {
                const auto offset = static_cast<size_t>(boxesOffset) +
                                    static_cast<size_t>(j) * sizeof(Hitbox52);
                const auto box = ReadObject<Hitbox52>(mdl, offset, "R1 hitbox");
                Require(box.bone >= 0 && box.bone < hdr.numBones,
                        "R1 hitbox references an invalid bone");
                if (box.nameIndex != 0)
                    (void)SourceRecordString(mdl, offset, box.nameIndex, "R1 hitbox name", false);
            }
        }
        for (int32 i = 0; i < hdr.numTextures; ++i) {
            const auto offset = static_cast<size_t>(hdr.textureIndex) +
                                static_cast<size_t>(i) * sizeof(Texture52);
            const auto texture = ReadObject<Texture52>(mdl, offset, "R1 texture");
            (void)SourceRecordString(mdl, offset, texture.nameIndex, "R1 texture name");
        }
        for (int32 i = 0; i < hdr.numCdTextures; ++i) {
            const auto directory = ReadObject<TextureDir>(mdl,
                hdr.cdTextureIndex + static_cast<int64>(i) * sizeof(TextureDir),
                "R1 texture directory");
            (void)SourceGlobalString(mdl, directory.nameIndex, "R1 texture-directory name");
        }
        for (int32 i = 0; i < hdr.numLocalAttachments; ++i) {
            const auto offset = static_cast<size_t>(hdr.localAttachmentIndex) +
                                static_cast<size_t>(i) * sizeof(Attachment);
            const auto attachment = ReadObject<Attachment>(mdl, offset, "R1 local attachment");
            (void)SourceRecordString(mdl, offset, attachment.nameIndex, "R1 local attachment name");
            Require(attachment.localBone >= 0 && attachment.localBone < hdr.numBones,
                    "R1 local attachment references an invalid bone");
        }

        Require(hdr.studioHdr2Index != 0 &&
                Range(mdl.size(), hdr.studioHdr2Index, sizeof(Header2R1)),
                "R1 secondary header is missing or outside the MDL");
        const auto hdr2Offset = static_cast<size_t>(hdr.studioHdr2Index);
        const auto hdr2 = ReadObject<Header2R1>(mdl, hdr2Offset, "R1 secondary header");
        (void)SourceRecordString(mdl, hdr2Offset, hdr2.nameIndex, "R1 secondary-header model name");
        Require(hdr2.numBoneFlexDrivers == 0, "R1 output contains unsupported bone-flex drivers");
        if (hdr2.numSrcBoneTransform != 0) {
            const auto transformsOffset = ArrayOffset(mdl, hdr2Offset, hdr2.srcBoneTransformIndex,
                hdr2.numSrcBoneTransform, sizeof(SourceBoneTransform), "R1 source-bone transform array");
            for (int32 i = 0; i < hdr2.numSrcBoneTransform; ++i) {
                const auto offset = static_cast<size_t>(transformsOffset) +
                                    static_cast<size_t>(i) * sizeof(SourceBoneTransform);
                const auto transform = ReadObject<SourceBoneTransform>(mdl, offset, "R1 source-bone transform");
                (void)SourceRecordString(mdl, offset, transform.nameIndex, "R1 source-bone transform name");
            }
        }
        if (hdr2.linearBoneIndex != 0) {
            const auto offset = RelativeAbsolute(hdr2Offset, hdr2.linearBoneIndex, "R1 linear-bone header");
            const auto linear = ReadObject<LinearBone>(mdl, offset, "R1 linear-bone header");
            Require(linear.numBones == hdr.numBones,
                    "R1 linear-bone count does not match the MDL bone count");
            (void)LinearBoneByteExtent(mdl, static_cast<int32>(offset), linear);
        }
        if (hdr2.perTriIndex != 0) {
            Require(hdr2.perTriNodeCount >= 0 && hdr2.perTriLeafCount >= 0 &&
                    hdr2.perTriVertCount >= 0, "R1 per-triangle collision counts are negative");
            const auto offset = RelativeAbsolute(hdr2Offset, hdr2.perTriIndex, "R1 per-triangle collision block");
            const auto perTri = ReadObject<PerTriHeader>(mdl, offset, "R1 per-triangle collision header");
            Require(perTri.version == 2, "R1 per-triangle collision version is not 2");
            const auto bytes = sizeof(PerTriHeader) +
                static_cast<uint64>(hdr2.perTriNodeCount) * 0x14u +
                static_cast<uint64>(hdr2.perTriLeafCount) * 0x70u +
                static_cast<uint64>(hdr2.perTriVertCount) * 6u;
            Require(Range(mdl.size(), offset, bytes),
                    "R1 per-triangle collision block is outside the MDL");
        } else {
            Require(hdr2.perTriNodeCount == 0 && hdr2.perTriLeafCount == 0 &&
                    hdr2.perTriVertCount == 0,
                    "R1 per-triangle collision counts exist without data");
        }
        if (hdr2.unknownStringOffset != 0)
            (void)ReadCString(mdl, RelativeAbsolute(hdr2Offset, hdr2.unknownStringOffset,
                                                   "R1 secondary-header string"),
                              "R1 secondary-header string");

        for (int32 bodyIndex = 0; bodyIndex < hdr.numBodyParts; ++bodyIndex) {
            const auto bodyOffset = static_cast<size_t>(hdr.bodyPartIndex) +
                                    static_cast<size_t>(bodyIndex) * sizeof(BodyPart);
            const auto body = ReadObject<BodyPart>(mdl, bodyOffset, "R1 bodypart");
            (void)SourceRecordString(mdl, bodyOffset, body.nameIndex, "R1 bodypart name");
            const auto modelsOffset = ArrayOffset(mdl, bodyOffset, body.modelIndex,
                                                  body.numModels, sizeof(Model52), "R1 model array");
            for (int32 modelIndex = 0; modelIndex < body.numModels; ++modelIndex) {
                const auto modelOffset = static_cast<size_t>(modelsOffset) +
                                         static_cast<size_t>(modelIndex) * sizeof(Model52);
                const auto modelData = ReadObject<Model52>(mdl, modelOffset, "R1 model");
                Require(std::memchr(modelData.name, '\0', sizeof(modelData.name)) != nullptr,
                        "R1 model name is not NUL-terminated");
                Require(modelData.numVertices >= 0 && modelData.numAttachments >= 0 &&
                        modelData.numEyeballs == 0,
                        "R1 model has unsupported vertex, attachment, or eyeball counts");
                const auto meshesOffset = ArrayOffset(mdl, modelOffset, modelData.meshIndex,
                                                      modelData.numMeshes, sizeof(Mesh52), "R1 mesh array");
                for (int32 meshIndex = 0; meshIndex < modelData.numMeshes; ++meshIndex) {
                    const auto meshOffset = static_cast<size_t>(meshesOffset) +
                                            static_cast<size_t>(meshIndex) * sizeof(Mesh52);
                    const auto mesh = ReadObject<Mesh52>(mdl, meshOffset, "R1 mesh");
                    Require(mesh.modelIndex == static_cast<int32>(modelOffset) -
                                              static_cast<int32>(meshOffset),
                            "R1 mesh back-reference does not point to its owning model");
                    Require(mesh.numVertices >= 0 && mesh.vertexOffset >= 0 &&
                            static_cast<uint64>(mesh.vertexOffset) +
                                static_cast<uint64>(mesh.numVertices) <=
                                static_cast<uint64>(modelData.numVertices),
                            "R1 mesh vertex range exceeds its model vertex count");
                    Require(mesh.numFlexes == 0, "R1 mesh contains unsupported flex data");
                    Require(hdr.numTextures > 0 && mesh.material >= 0 && mesh.material < hdr.numTextures,
                            "R1 mesh material index is outside the texture table");
                }
                if (modelData.numAttachments != 0) {
                    const auto attachmentsOffset = ArrayOffset(mdl, modelOffset, modelData.attachmentIndex,
                        modelData.numAttachments, sizeof(Attachment), "R1 model attachment array");
                    for (int32 i = 0; i < modelData.numAttachments; ++i) {
                        const auto offset = static_cast<size_t>(attachmentsOffset) +
                                            static_cast<size_t>(i) * sizeof(Attachment);
                        const auto attachment = ReadObject<Attachment>(mdl, offset, "R1 model attachment");
                        (void)SourceRecordString(mdl, offset, attachment.nameIndex, "R1 model attachment name");
                        Require(attachment.localBone >= 0 && attachment.localBone < hdr.numBones,
                                "R1 model attachment references an invalid bone");
                    }
                }
            }
        }

        Require(!model.vvd.empty() && !model.vtx.empty(),
                "R1 output is missing its required VVD or VTX companion");
        const auto vvdHeader = ValidateVVD(model.vvd, hdr.checksum);
        const auto flags = static_cast<uint32>(hdr.flags);
        if ((flags & (kStudioVVC | kStudioUV2)) != 0)
            Require(!model.vvc.empty(), "R1 output is missing its required VVC companion");
        if (!model.vvc.empty()) ValidateVVC(model.vvc, vvdHeader, hdr.checksum, flags);
        ValidateVTX(model.vtx, mdl, hdr);
        if (!model.phy.empty()) ValidatePHY(model.phy);
        return true;
    } catch (const ConvertFailure& failure) {
        error = failure.what();
        return false;
    } catch (const std::exception& failure) {
        error = std::string("internal verification error: ") + failure.what();
        return false;
    }
}
} // namespace r2port::modelconv
