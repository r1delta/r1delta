// Origin: C:\Users\r3muxd\tmp\r2port\r2tex. R2 texture conversion library bundled with r1delta under GPL-3.0.
#include "rtech/bsp/bsp_materials.h"
#include "rtech/bsp/bspfile.h"
#include "rtech/pakfile.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>

namespace rtech::bsp {
namespace fs = std::filesystem;
namespace {
constexpr uint32 kBspTextureData = 2;
constexpr uint32 kBspTextureNameData = 43;
constexpr uint32 kBspTextureNameTable = 44;

// Only the material-name index is established here; the other texdata fields are opaque.
#pragma pack(push, 1)
struct TextureDataDisk {
    byte unknown00[12];
    int32 nameStringTableId;
    byte unknown10[20];
};
#pragma pack(pop)
static_assert(sizeof(TextureDataDisk) == 36);
static_assert(offsetof(TextureDataDisk, nameStringTableId) == 12);

uint32 u32(const uint8* p) { uint32 v; std::memcpy(&v, p, 4); return v; }
bool readWholeFile(const fs::path& path, std::vector<uint8>& out, std::string& error) {
    std::error_code ec;
    const auto length = fs::file_size(path, ec);
    if (ec || length > std::numeric_limits<size_t>::max()) {
        error = "cannot size file: " + path.u8string();
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = "cannot open: " + path.u8string(); return false; }
    out.resize(static_cast<size_t>(length));
    if (!out.empty() && !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) {
        error = "short read: " + path.u8string();
        out.clear();
        return false;
    }
    return true;
}

bool parseBspNames(const uint8* data, size_t byteCount,
                   std::vector<std::string>& names, std::string& error) {
    if (!data && byteCount) { error = "null BSP buffer"; return false; }
    if (byteCount < sizeof(HeaderDisk) || !data || std::memcmp(data, "rBSP", 4) != 0) {
        error = "not a Titanfall Respawn BSP";
        return false;
    }
    const auto* header = reinterpret_cast<const HeaderDisk*>(data);
    if (header->version < 29 || header->version > 0x10000 || header->lastLump != 127) {
        error = "unsupported Respawn BSP header";
        return false;
    }
    for (const LumpHeaderDisk& lump : header->lumps) {
        if (lump.offset > byteCount || lump.length > byteCount - lump.offset) {
            error = "BSP lump outside file";
            return false;
        }
    }
    const LumpHeaderDisk& td = header->lumps[kBspTextureData];
    const LumpHeaderDisk& stringData = header->lumps[kBspTextureNameData];
    const LumpHeaderDisk& stringTable = header->lumps[kBspTextureNameTable];
    if (td.length % sizeof(TextureDataDisk) || stringTable.length % sizeof(uint32)) {
        error = "invalid BSP texture lump sizes";
        return false;
    }
    const uint8* stringBytes = data + stringData.offset;
    const uint32 tableCount = stringTable.length / 4;
    std::vector<uint32> offsets(tableCount);
    for (uint32 i = 0; i < tableCount; ++i)
        offsets[i] = u32(data + stringTable.offset + i * 4);
    std::set<std::string> unique;
    const uint32 recordCount = td.length / sizeof(TextureDataDisk);
    for (uint32 i = 0; i < recordCount; ++i) {
        const int32 index = static_cast<int32>(u32(data + td.offset + i * sizeof(TextureDataDisk) + offsetof(TextureDataDisk, nameStringTableId)));
        if (index < 0 || static_cast<uint32>(index) >= tableCount) continue;
        const uint32 offset = offsets[static_cast<uint32>(index)];
        if (offset >= stringData.length) continue;
        const char* start = reinterpret_cast<const char*>(stringBytes + offset);
        const size_t avail = stringData.length - offset;
        const void* end = std::memchr(start, 0, avail);
        if (!end) continue;
        const size_t nameSize = static_cast<const char*>(end) - start;
        if (!nameSize || nameSize > 4096) continue;
        std::string name(start, nameSize);
        name = NormalizeAssetName(name, true);
        if (IsValidAssetName(name)) unique.insert(std::move(name));
    }
    names.assign(unique.begin(), unique.end());
    if (names.empty()) { error = "BSP contains no material names"; return false; }
    error.clear();
    return true;
}

bool parseBspNames(const fs::path& path, std::vector<std::string>& names, std::string& error) {
    std::vector<uint8> bytes;
    if (!readWholeFile(path, bytes, error)) return false;
    return parseBspNames(bytes.data(), bytes.size(), names, error);
}

} // namespace

bool ListMapMaterials(const std::filesystem::path& bspPath, std::vector<std::string>& names, std::string* error) {
    names.clear();
    std::string why;
    try {
        if (!parseBspNames(bspPath, names, why)) { if (error) *error = why; return false; }
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        names.clear();
        return false;
    }
}

bool ListMapMaterials(const uint8* bspBytes, size_t size,
                      std::vector<std::string>& names, std::string* error) {
    names.clear();
    std::string why;
    try {
        if (!parseBspNames(bspBytes, size, names, why)) { if (error) *error = why; return false; }
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        names.clear();
        return false;
    }
}

} // namespace rtech::bsp
