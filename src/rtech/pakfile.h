// RPak v7 disk layouts follow IonLauncher (MIT, R2Northstar and contributors).
// Offline R2 family/index policy originated in r2port/r2tex (GPL-3.0).
// See THIRD_PARTY_NOTICES.txt for the complete IonLauncher license.
#pragma once
#include "tier0/platform.h"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rtech {

constexpr uint16 PAK_HEADER_FLAGS_RTECH_ENCODED = 1u << 8;
constexpr uint16 PAK_HEADER_FLAGS_ZSTD_ENCODED = 1u << 15;
constexpr uint32 PAK_ASSET_TXTR = 0x72747874u;
constexpr uint32 PAK_ASSET_MATL = 0x6c74616du;
constexpr uint32 PAK_ASSET_SHDS = 0x73646873u;

#pragma pack(push, 1)
struct RPakHeaderV7_s {
    uint32 magic;
    uint16 version;
    uint16 flags;
    uint64 fileTime; // Serialized FILETIME; not a host Windows dependency.
    uint64 unknown10;
    uint64 compressedSize;
    uint64 unknown20;
    uint64 decompressedSize;
    uint64 unknown30;
    uint16 starpakPathsSize;
    uint16 memSlabCount;
    uint16 memPageCount;
    uint16 patchIndex;
    uint32 pointerCount;
    uint32 assetCount;
    uint32 assetUsesCount;
    uint32 assetDependentsCount;
    uint32 unknownTableCount;
    uint32 unknownDataSize;
};
struct RPakPatchMetadata_s { uint32 pageDataSkipSize, unknown04; };
struct RPakPatchFileHeader_s { uint64 compressedSize, decompressedSize; };
struct RPakSlabHeader_s { int32 flags, alignment; uint64 dataSize; };
struct RPakPageHeader_s { int32 slabIndex, alignment, dataSize; };
struct RPakPagePtr_s { uint32 pageIndex, offset; };
struct RPakAssetEntryV7_s {
    uint64 guid;
    byte unknown08[8];
    RPakPagePtr_s headerPtr;
    RPakPagePtr_s cpuPtr;
    int64 packedStarpakOffset;
    uint16 pageEnd;
    int16 internalDependencyCount;
    uint32 dependentsIndex;
    uint32 usesIndex;
    uint32 dependentsCount;
    uint32 usesCount;
    uint32 headerSize;
    uint32 version;
    uint32 assetType;
};
#pragma pack(pop)
static_assert(sizeof(RPakHeaderV7_s) == 0x58);
static_assert(offsetof(RPakHeaderV7_s, fileTime) == 0x08);
static_assert(offsetof(RPakHeaderV7_s, unknown10) == 0x10);
static_assert(offsetof(RPakHeaderV7_s, compressedSize) == 0x18);
static_assert(offsetof(RPakHeaderV7_s, decompressedSize) == 0x28);
static_assert(offsetof(RPakHeaderV7_s, starpakPathsSize) == 0x38);
static_assert(offsetof(RPakHeaderV7_s, patchIndex) == 0x3e);
static_assert(offsetof(RPakHeaderV7_s, assetUsesCount) == 0x48);
static_assert(offsetof(RPakHeaderV7_s, unknownDataSize) == 0x54);
static_assert(sizeof(RPakPatchMetadata_s) == 0x08);
static_assert(sizeof(RPakPatchFileHeader_s) == 0x10);
static_assert(sizeof(RPakSlabHeader_s) == 0x10);
static_assert(sizeof(RPakPageHeader_s) == 0x0c);
static_assert(sizeof(RPakPagePtr_s) == 0x08);
static_assert(sizeof(RPakAssetEntryV7_s) == 0x48);
static_assert(offsetof(RPakAssetEntryV7_s, headerPtr) == 0x10);
static_assert(offsetof(RPakAssetEntryV7_s, cpuPtr) == 0x18);
static_assert(offsetof(RPakAssetEntryV7_s, packedStarpakOffset) == 0x20);
static_assert(offsetof(RPakAssetEntryV7_s, internalDependencyCount) == 0x2a);
static_assert(offsetof(RPakAssetEntryV7_s, usesCount) == 0x38);
static_assert(offsetof(RPakAssetEntryV7_s, assetType) == 0x44);

// Immutable index facts. Page coordinates always refer to the owning patch version.
struct PakAssetRef {
    uint64 guid = 0;
    uint32 assetType = 0;
    uint32 ownerPak = 0;
    uint32 assetIndex = 0;
    RPakPagePtr_s headerPtr{};
    RPakPagePtr_s cpuPtr{};
    int64 packedStarpakOffset = -1;
    uint32 version = 0;
    uint32 headerSize = 0;
    std::string name;
    uint32 family = 0; // Derived from ownerPak; not an additional cache-file field.
};

namespace detail { struct Database; struct Family; struct PakData; }

// Retains the decoded family for the complete extraction/conversion, including across LRU eviction.
// No package state or host-fixed-up pointers are exposed to the format consumer.
class PakAssetReader {
public:
    explicit operator bool() const noexcept { return m_Owner != nullptr; }
    bool ReadHeader(std::vector<byte>& out, std::string& error) const;
    bool ReadPageRange(RPakPagePtr_s ptr, size_t count, std::vector<byte>& out, std::string& error) const;
    bool ReadString(RPakPagePtr_s ptr, std::string& out) const;
    // Packed starpak address resolution belongs here. A missing file/short range sets unavailable;
    // other failures do not. The filename is returned for conversion-side low-resolution accounting.
    bool ReadStarpakRange(size_t count, std::vector<byte>& out, std::string& filename,
                          bool& unavailable, std::string& error) const;
private:
    friend class PakRepository;
    std::shared_ptr<detail::Database> m_Database;
    std::shared_ptr<detail::Family> m_Family;
    const detail::PakData* m_Owner = nullptr;
    const PakAssetRef* m_Asset = nullptr;
};

// A cheap shared handle to the immutable index and its synchronized family cache.
// References returned by lookups remain valid while this handle or a reader is held.
class PakRepository {
public:
    explicit operator bool() const noexcept { return m_Database != nullptr; }
    const PakAssetRef* FindAsset(uint64 guid, uint32 assetType) const;
    const PakAssetRef* FindTextureByName(const std::string& cleanedName) const;
    const PakAssetRef* FindTexture(const std::string& cleanedName) const;
    PakAssetReader ReadAsset(const PakAssetRef& asset, std::string& error) const;
    bool IsExtraPak(const PakAssetRef& asset) const;
    std::vector<const PakAssetRef*> ListAssets(uint32 assetType) const;
private:
    friend PakRepository GetPakRepository();
    std::shared_ptr<detail::Database> m_Database;
};

uint64 PakAssetGuid(std::string_view name);
uint64 TextureAssetGuid(std::string_view name);
uint64 MaterialAssetGuid(std::string_view name, const char* variant);
std::string NormalizeAssetName(std::string_view name, bool removeExtension);
bool IsValidAssetName(const std::string& name);

// installDir is the R2 directory containing paks/Win64. Existing R2TEX_* environment controls,
// r2tex.index v12 bytes/identity and patch-only-family overlay policy are deliberately retained.
bool Open(const std::filesystem::path& installDir, const std::filesystem::path& cacheDir,
          std::string* error = nullptr, bool* cacheHit = nullptr,
          const std::vector<std::filesystem::path>& extraPakDirectories = {});
PakRepository GetPakRepository();
void SetFamilyCacheLimitMiB(uint32 megabytes) noexcept;
bool IsFamilyResident(uint32 family);
bool IsFamilyLoading(uint32 family);
void PinFamily(uint32 family);
void UnpinFamily(uint32 family);
size_t FamilyDecodedBytes(uint32 family);
size_t ResidentFamilyBytes(bool pinnedOnly = false);
void ReleaseUnpinnedFamilies() noexcept;
void GetFamilyLoadStats(uint64& loads, uint64& microseconds);
std::vector<std::string> IndexProblems();

} // namespace rtech
