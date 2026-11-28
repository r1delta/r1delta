// Origin: C:\Users\r3muxd\tmp\r2port\r2tex. R2 texture conversion library bundled with r1delta under GPL-3.0.
// Offline R2 package extraction; family cache size remains configurable (4096 MiB default).
#include "tier0/platform.h"
#include "rtech/pakfile.h"
#include "rtech/pakdecode.h"
#include "rtech/asset_headers/texture.h"
#include "rtech/asset_headers/material.h"
#include "rtech/asset_headers/shaderset.h"
// R2PORT_PROFILE stage timers (engine build only: the header is not on the include path of the standalone r2tex CLI).
#if __has_include("engine/r2port/r2_profile.h")
#include "engine/r2port/r2_profile.h"
#else
#include <string_view>
struct R2pNoProfile {
    void SetBytes(unsigned long long) {}
    unsigned long long Bytes() const { return 0; }
    void SetLabel(std::string_view) {}
};
#define R2P_SCOPE(stage) ((void)0)
#define R2P_SCOPE_L(stage, label) ((void)0)
#define R2P_SCOPE_B(var, stage, label) R2pNoProfile var
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <iostream>
#include <list>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

#include <new>
#include <stdexcept>
#include <type_traits>

namespace rtech {
namespace fs = std::filesystem;
namespace detail {
constexpr uint32 kTxtr = PAK_ASSET_TXTR;
constexpr uint32 kMatl = PAK_ASSET_MATL;
constexpr uint32 kShds = PAK_ASSET_SHDS;
constexpr size_t kMaxPakDecompressed = 1024ull * 1024ull * 1024ull;
constexpr size_t kMaximumFamilyCacheLimit = 8192ull * 1024ull * 1024ull;
std::atomic<size_t> gFamilyCacheLimit{4096ull * 1024ull * 1024ull};
constexpr char kIndexMagic[8] = {'R','2','T','E','X','I','D','X'};
constexpr uint32 kIndexVersion = 12;   // 12: an index built while a family was unreadable is no longer saved; earlier releases saved such indexes (missing textures until the paks changed)


bool validUtf8(std::string_view text) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.data());
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = bytes[i++];
        if (lead <= 0x7f) continue;
        uint32 codepoint = 0;
        size_t continuationCount = 0;
        if (lead >= 0xc2 && lead <= 0xdf) { codepoint = lead & 0x1fu; continuationCount = 1; }
        else if (lead >= 0xe0 && lead <= 0xef) { codepoint = lead & 0x0fu; continuationCount = 2; }
        else if (lead >= 0xf0 && lead <= 0xf4) { codepoint = lead & 0x07u; continuationCount = 3; }
        else return false;
        if (continuationCount > text.size() - i) return false;
        for (size_t j = 0; j < continuationCount; ++j) {
            const unsigned char next = bytes[i++];
            if ((next & 0xc0u) != 0x80u) return false;
            if (j == 0 && ((lead == 0xe0 && next < 0xa0) || (lead == 0xed && next >= 0xa0) ||
                           (lead == 0xf0 && next < 0x90) || (lead == 0xf4 && next >= 0x90))) return false;
            codepoint = (codepoint << 6) | (next & 0x3fu);
        }
        if (codepoint > 0x10ffffu || (codepoint >= 0xd800u && codepoint <= 0xdfffu)) return false;
    }
    return true;
}

uint64 nextPowerMask(uint64 n) {
    if (n <= 1) return 0;
    uint64 v = 1;
    while (v < n) {
        if (v > (std::numeric_limits<uint64>::max() >> 1)) throw std::runtime_error("pak size overflow");
        v <<= 1;
    }
    return v - 1;
}

struct PakInfo {
    fs::path path;
    std::string relativeName;
    std::string familyName;
    uint64 fileSize = 0;
    uint64 decodedSize = 0;   // RPak header decompressedSize (the file size for an uncompressed pak): what a decoded pak occupies in memory
    int64 contentKey = 0;     // local identity mix of fileTime, unknown10 and compressedSize (unknown10 is not a proven CRC): identifies the pak's content, survives a copy/touch
    uint32 family = 0;
    uint16 patchIndex = 0;
};

// Allocator whose value-less construct() leaves trivial elements uninitialised, so vector::resize on pak-sized
// buffers does not touch (zero fill) memory that is about to be overwritten by a file read or the decoder.
template<class T>
struct DefaultInitAllocator : std::allocator<T> {
    template<class U> struct rebind { using other = DefaultInitAllocator<U>; };
    DefaultInitAllocator() = default;
    template<class U> DefaultInitAllocator(const DefaultInitAllocator<U>&) noexcept {}
    template<class U> void construct(U* p) noexcept(std::is_nothrow_default_constructible_v<U>) { ::new (static_cast<void*>(p)) U; }
    template<class U, class... Args> void construct(U* p, Args&&... args) { ::new (static_cast<void*>(p)) U(std::forward<Args>(args)...); }
};
using PakBytes = std::vector<uint8, DefaultInitAllocator<uint8>>;
constexpr size_t kPakTailBytes = 128;

struct PakData {
    uint32 infoIndex = 0;
    RPakHeaderV7_s header{};
    // Decoded pak bytes. A pak reached through a warm index starts without bytes (its layout comes from the index) and decodes
    // on first use (loadPakBytes); `loaded` is the release/acquire flag that publishes `bytes`.
    mutable PakBytes bytes;
    mutable std::atomic<bool> loaded{false};
    mutable std::mutex loadMutex;
    size_t pageHeadersOffset = 0;
    size_t assetTableOffset = 0;
    uint32 firstPage = 0;
    int64 patchStreamSize = 0;
    std::vector<size_t> pageOffsets;
    std::vector<int32> pageSizes;
    std::vector<std::string> starpaks;
    size_t layoutBytes() const { return pageOffsets.capacity() * sizeof(size_t) + pageSizes.capacity() * sizeof(int32); }
    size_t memoryBytes() const { return layoutBytes() + (loaded.load(std::memory_order_acquire) ? bytes.size() : 0); }
};

// Everything about a pak that does not need its decoded bytes: the header, the page tables and the starpak list. Persisted in
// r2tex.pageIndex so a warm start knows which pak owns which page without decoding any pak.
struct PakMeta {
    bool valid = false;
    RPakHeaderV7_s header{};
    size_t assetTableOffset = 0;
    uint32 firstPage = 0;
    int64 patchStreamSize = 0;
    std::vector<size_t> pageOffsets;
    std::vector<int32> pageSizes;
    std::vector<std::string> starpaks;
};
PakMeta metaOf(const PakData& pak) {
    PakMeta meta;
    meta.valid = true;
    meta.header = pak.header;
    meta.assetTableOffset = pak.assetTableOffset;
    meta.firstPage = pak.firstPage;
    meta.patchStreamSize = pak.patchStreamSize;
    meta.pageOffsets = pak.pageOffsets;
    meta.pageSizes = pak.pageSizes;
    meta.starpaks = pak.starpaks;
    return meta;
}
void applyMeta(PakData& pak, const PakMeta& meta) {
    pak.header = meta.header;
    pak.assetTableOffset = meta.assetTableOffset;
    pak.firstPage = meta.firstPage;
    pak.patchStreamSize = meta.patchStreamSize;
    pak.pageOffsets = meta.pageOffsets;
    pak.pageSizes = meta.pageSizes;
    pak.starpaks = meta.starpaks;
}

std::string lowerAscii(std::string s) {
    for (char& c : s) {
        const auto b = static_cast<unsigned char>(c);
        if (b >= 'A' && b <= 'Z') c = static_cast<char>(b + ('a' - 'A'));
        else if (c == '\\') c = '/';
    }
    return s;
}

std::string familyNameFor(const std::string& filename) {
    std::string base = fs::u8path(filename).stem().u8string();
    const auto open = base.rfind('(');
    if (open != std::string::npos && !base.empty() && base.back() == ')' && open + 2 < base.size()) {
        bool digits = true;
        for (size_t i = open + 1; i + 1 < base.size(); ++i)
            if (base[i] < '0' || base[i] > '9') digits = false;
        if (digits) base.resize(open);
    }
    return lowerAscii(base);
}

bool readPakInfo(const fs::path& path, PakInfo& info, std::string& error) {
    std::error_code ec;
    info.path = path;
    info.relativeName = path.filename().u8string();
    info.familyName = familyNameFor(info.relativeName);
    info.fileSize = fs::file_size(path, ec);
    if (ec) { error = "cannot stat pak " + path.u8string(); return false; }
    std::ifstream in(path, std::ios::binary);
    RPakHeaderV7_s h{};
    if (!in.read(reinterpret_cast<char*>(&h), sizeof(h))) {
        error = "short pak header: " + path.u8string(); return false;
    }
    if (h.magic != 0x6b615052u || h.version != 7) {
        error = "not RPak v7: " + path.u8string(); return false;
    }
    info.patchIndex = h.patchIndex;
    info.contentKey = static_cast<int64>(h.fileTime * 0x9e3779b97f4a7c15ull ^ h.unknown10 ^ (h.compressedSize << 1));
    info.decodedSize = (h.flags & PAK_HEADER_FLAGS_RTECH_ENCODED) ? h.decompressedSize : info.fileSize;
    return true;
}

// Reads a whole pak straight into `out`, an uninitialised buffer of exactly file size + kPakTailBytes whose tail is
// zeroed (the RTech decoder reads up to 8 bytes past the compressed stream). `fileSize` receives the real file size.
bool readPakFile(const fs::path& path, PakBytes& out, size_t& fileSize, std::string& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) { error = "cannot open: " + path.u8string(); return false; }
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length) || length.QuadPart < 0 ||
        static_cast<uint64>(length.QuadPart) > std::numeric_limits<size_t>::max() - kPakTailBytes) {
        CloseHandle(file);
        error = "cannot size file: " + path.u8string();
        return false;
    }
    fileSize = static_cast<size_t>(length.QuadPart);
    out.resize(fileSize + kPakTailBytes);
    size_t done = 0;
    while (done < fileSize) {
        const DWORD want = static_cast<DWORD>(std::min<size_t>(1u << 30, fileSize - done));
        DWORD got = 0;
        if (!ReadFile(file, out.data() + done, want, &got, nullptr) || got == 0) {
            CloseHandle(file);
            out = PakBytes();
            error = "short read: " + path.u8string();
            return false;
        }
        done += got;
    }
    CloseHandle(file);
    std::memset(out.data() + fileSize, 0, kPakTailBytes);
    return true;
}

std::atomic<uint64> gPakDecodeCount{0};   // paks read+decoded since the process started
std::atomic<uint64> gPakDecodeBytes{0};   // decoded bytes of those paks
std::atomic<uint64> gPakDecodeMicros{0};  // thread time spent in read + decode of those paks

// Reads and (RTech) decodes a whole pak into `bytes`; `header` receives the RPak header.
bool decodePak(const PakInfo& info, PakBytes& bytes, RPakHeaderV7_s& header, std::string& error) {
    const auto decodeStart = std::chrono::steady_clock::now();
    PakBytes input;
    size_t inputSize = 0;
    {
        R2P_SCOPE_B(profileRead, "d.pak.read", info.relativeName);
        if (!readPakFile(info.path, input, inputSize, error)) return false;
        profileRead.SetBytes(inputSize);
    }
    if (inputSize < sizeof(RPakHeaderV7_s)) { error = "short RPak: " + info.relativeName; return false; }
    std::memcpy(&header, input.data(), sizeof(RPakHeaderV7_s));
    if (header.magic != 0x6b615052u || header.version != 7) {
        error = "bad RPak header: " + info.relativeName; return false;
    }
    if (header.flags & 0x8000u) { error = "unsupported Zstd RPak: " + info.relativeName; return false; }
    if (header.flags & 0x100u) {
        if (!header.decompressedSize || header.decompressedSize > kMaxPakDecompressed || header.compressedSize > inputSize) {
            error = "invalid RTech size: " + info.relativeName; return false;
        }
        // The masks stay the power-of-two masks the decoder expects; positions never exceed the real sizes, so the
        // buffers themselves are only as large as the data (plus the zeroed/slack tail), never zero filled.
        const auto inMask = nextPowerMask(inputSize + 64);
        const auto outMask = nextPowerMask(header.decompressedSize + 64);
        if (inMask > std::numeric_limits<size_t>::max() - 64 || outMask > std::numeric_limits<size_t>::max() - 64) {
            error = "RPak allocation overflow: " + info.relativeName; return false;
        }
        PakBytes output;
        output.resize(static_cast<size_t>(header.decompressedSize) + kPakTailBytes);
        RTechDecodeState_s decoder{};
        decoder.decodeMode = MODE_RTECH;
        decoder.fileSize = input.size();
        decoder.inputBuf = input.data();
        decoder.outputBuf = output.data();
        decoder.inputMask = inMask;
        decoder.outputMask = outMask;
        decoder.inBufBytePos = sizeof(RPakHeaderV7_s);
        decoder.outBufBytePos = sizeof(RPakHeaderV7_s);
        R2P_SCOPE_B(profileRtech, "d.pak.rtech", info.relativeName);
        profileRtech.SetBytes(header.decompressedSize);
        const auto decodedHeader = Pak_RTechDecoderInit(&decoder, input.data(), inMask,
            static_cast<size_t>(header.compressedSize), 0, sizeof(RPakHeaderV7_s));
        if (decodedHeader != header.decompressedSize) { error = "RTech size mismatch: " + info.relativeName; return false; }
        const bool complete = Pak_RTechStreamDecode(&decoder, static_cast<size_t>(header.compressedSize),
            static_cast<size_t>(header.decompressedSize));
        if (!complete || decoder.outBufBytePos != header.decompressedSize) {
            error = "incomplete RTech stream: " + info.relativeName; return false;
        }
        std::memcpy(output.data(), &header, sizeof(RPakHeaderV7_s));
        output.resize(static_cast<size_t>(header.decompressedSize));
        bytes = std::move(output);
        PakBytes().swap(input);
    } else {
        input.resize(inputSize);
        bytes = std::move(input);
    }
    gPakDecodeCount.fetch_add(1, std::memory_order_relaxed);
    gPakDecodeBytes.fetch_add(bytes.size(), std::memory_order_relaxed);
    gPakDecodeMicros.fetch_add(static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - decodeStart).count()), std::memory_order_relaxed);
    return true;
}

// Typed cursor over the serialized v7 tables. Unused tables retain their disk record types.
class PakSectionCursor {
public:
    PakSectionCursor(const byte* data, size_t size, size_t offset) : m_Data(data), m_Size(size), m_Offset(offset) {}
    bool CanTake(uint64 count) const { return count <= m_Size && m_Offset <= m_Size - static_cast<size_t>(count); }
    bool SkipBytes(uint64 count) {
        if (!CanTake(count)) return false;
        m_Offset += static_cast<size_t>(count);
        return true;
    }
    template<class T> bool Skip(uint32 count) { return SkipBytes(static_cast<uint64>(sizeof(T)) * count); }
    template<class T> bool Read(T& value) {
        if (!CanTake(sizeof(T))) return false;
        std::memcpy(&value, m_Data + m_Offset, sizeof(T));
        m_Offset += sizeof(T);
        return true;
    }
    size_t Offset() const { return m_Offset; }
private:
    const byte* m_Data;
    size_t m_Size, m_Offset;
};

// Parses the section tables of a decoded pak into its page layout and starpak paths.
bool parsePakLayout(const PakInfo& info, PakData& pak, std::string& error) {
    const byte* b = pak.bytes.data();
    const size_t n = pak.bytes.size();
    PakSectionCursor cursor(b, n, sizeof(RPakHeaderV7_s));
    if (pak.header.patchIndex) {
        const uint64 patchHeaderBytes = sizeof(RPakPatchMetadata_s) +
            static_cast<uint64>(sizeof(RPakPatchFileHeader_s) + sizeof(uint16)) * pak.header.patchIndex;
        if (!cursor.CanTake(patchHeaderBytes)) { error = "truncated patch header: " + info.relativeName; return false; }
        RPakPatchMetadata_s metadata{};
        cursor.Read(metadata);
        const int32 patchBytes = static_cast<int32>(metadata.pageDataSkipSize);
        // Ion names this word unknown04. Its use as the first local page is observed R2 overlay policy.
        const int32 firstPage = static_cast<int32>(metadata.unknown04);
        if (patchBytes < 0 || firstPage < 0) { error = "invalid patch header: " + info.relativeName; return false; }
        pak.patchStreamSize = patchBytes;
        pak.firstPage = static_cast<uint32>(firstPage);
        cursor.Skip<RPakPatchFileHeader_s>(pak.header.patchIndex);
        cursor.Skip<uint16>(pak.header.patchIndex);
    }
    if (pak.firstPage > pak.header.memPageCount) { error = "invalid first patch page: " + info.relativeName; return false; }
    if (!cursor.CanTake(pak.header.starpakPathsSize)) { error = "truncated starpak path list: " + info.relativeName; return false; }
    size_t pathOffset = cursor.Offset();
    const size_t starEnd = pathOffset + pak.header.starpakPathsSize;
    while (pathOffset < starEnd) {
        const auto end = std::find(b + pathOffset, b + starEnd, static_cast<byte>(0));
        if (end == b + starEnd) { error = "unterminated starpak path: " + info.relativeName; return false; }
        pak.starpaks.emplace_back(reinterpret_cast<const char*>(b + pathOffset), static_cast<size_t>(end - (b + pathOffset)));
        pathOffset = static_cast<size_t>(end - b) + 1;
    }
    cursor.SkipBytes(pak.header.starpakPathsSize);
    const uint64 tableBytes = static_cast<uint64>(sizeof(RPakSlabHeader_s)) * pak.header.memSlabCount +
        static_cast<uint64>(sizeof(RPakPageHeader_s)) * pak.header.memPageCount +
        static_cast<uint64>(sizeof(RPakPagePtr_s)) * pak.header.pointerCount +
        static_cast<uint64>(sizeof(RPakAssetEntryV7_s)) * pak.header.assetCount +
        static_cast<uint64>(sizeof(RPakPagePtr_s)) * pak.header.assetUsesCount +
        static_cast<uint64>(sizeof(uint32)) * pak.header.assetDependentsCount;
    if (!cursor.CanTake(tableBytes)) { error = "truncated RPak section tables: " + info.relativeName; return false; }
    cursor.Skip<RPakSlabHeader_s>(pak.header.memSlabCount);
    pak.pageHeadersOffset = cursor.Offset();
    pak.pageSizes.resize(pak.header.memPageCount);
    for (uint32 i = 0; i < pak.header.memPageCount; ++i) {
        RPakPageHeader_s page{};
        cursor.Read(page);
        if (page.dataSize < 0) { error = "invalid page size: " + info.relativeName; return false; }
        pak.pageSizes[i] = page.dataSize;
    }
    cursor.Skip<RPakPagePtr_s>(pak.header.pointerCount);
    pak.assetTableOffset = cursor.Offset();
    cursor.Skip<RPakAssetEntryV7_s>(pak.header.assetCount);
    cursor.Skip<RPakPagePtr_s>(pak.header.assetUsesCount);
    cursor.Skip<uint32>(pak.header.assetDependentsCount);
    if (pak.header.unknownTableCount) {
        const uint64 unknownBytes = static_cast<uint64>(sizeof(uint32)) * pak.header.unknownTableCount + pak.header.unknownDataSize;
        if (!cursor.CanTake(unknownBytes)) { error = "truncated external refs: " + info.relativeName; return false; }
        cursor.Skip<uint32>(pak.header.unknownTableCount);
        cursor.SkipBytes(pak.header.unknownDataSize);
    }
    if (pak.patchStreamSize < 0 || !cursor.SkipBytes(static_cast<uint64>(pak.patchStreamSize))) {
        error = "truncated patch stream: " + info.relativeName; return false;
    }
    pak.pageOffsets.assign(pak.header.memPageCount, std::numeric_limits<size_t>::max());
    for (uint32 i = pak.firstPage; i < pak.header.memPageCount; ++i) {
        const auto pageSize = static_cast<size_t>(pak.pageSizes[i]);
        const size_t offset = cursor.Offset();
        if (!cursor.SkipBytes(pageSize)) { error = "truncated page data: " + info.relativeName; return false; }
        pak.pageOffsets[i] = offset;
    }
    if (cursor.Offset() != n) { error = "RPak section sum mismatch: " + info.relativeName; return false; }
    return true;
}

// Decodes a whole pak and parses its layout (the first-launch index scan, and a pak without a persisted layout).
bool loadPak(const PakInfo& info, uint32 infoIndex, PakData& pak, std::string& error) {
    pak.infoIndex = infoIndex;
    if (!decodePak(info, pak.bytes, pak.header, error)) return false;
    if (!parsePakLayout(info, pak, error)) return false;
    pak.loaded.store(true, std::memory_order_release);
    return true;
}

// Decodes the bytes of a pak whose layout is already known (persisted in the index). Thread safe: concurrent callers for
// the same pak wait for the one decode. `added` receives the bytes this call made resident (0 when it was already loaded).
bool loadPakBytes(const PakInfo& info, const PakData& pak, size_t& added, std::string& error) {
    added = 0;
    std::lock_guard<std::mutex> lock(pak.loadMutex);
    if (pak.loaded.load(std::memory_order_acquire)) return true;
    PakBytes bytes;
    RPakHeaderV7_s header{};
    if (!decodePak(info, bytes, header, error)) return false;
    if (std::memcmp(&header, &pak.header, sizeof(RPakHeaderV7_s)) != 0 || bytes.size() != info.decodedSize) {
        error = "RPak changed since it was indexed: " + info.relativeName; return false;
    }
    pak.bytes = std::move(bytes);
    pak.loaded.store(true, std::memory_order_release);
    added = pak.bytes.size();
    return true;
}

struct PageLocation {
    const PakData* pak = nullptr;
    size_t offset = 0;
    size_t size = 0;
};
struct Database;
struct Family {
    uint32 id = 0;
    Database* db = nullptr;   // the owner; lazy pak decodes account their bytes there (the Database outlives every Family)
    std::vector<std::shared_ptr<PakData>> paks;
    std::vector<PageLocation> pages;
    // Layout bytes plus the bytes of the paks decoded so far; grows while paks decode lazily (updated under Database::familyMutex).
    mutable std::atomic<size_t> bytes{0};
};
// Decodes the listed paks of the family that are not resident yet, concurrently under the global pak-load cap (defined after Database).
bool ensurePaksLoaded(const Family& family, const std::vector<const PakData*>& need, std::string& error);
const PakData* findPakOwner(const Family& family, uint32 infoIndex) {
    for (const auto& pak : family.paks)
        if (pak->infoIndex == infoIndex) return pak.get();
    return nullptr;
}


bool resolvePageAtVersion(const Family& family, const PakData& owner, uint32 page,
                          PageLocation& location) {
    if (page >= family.pages.size()) return false;
    size_t ownerIndex = family.paks.size();
    for (size_t i = 0; i < family.paks.size(); ++i) {
        if (family.paks[i].get() == &owner) { ownerIndex = i; break; }
    }
    if (ownerIndex == family.paks.size()) return false;
    for (size_t i = 0; i <= ownerIndex; ++i) {
        const PakData& pak = *family.paks[i];
        if (page >= pak.pageOffsets.size() || pak.pageOffsets[page] == std::numeric_limits<size_t>::max()) continue;
        location = {&pak, pak.pageOffsets[page], static_cast<size_t>(pak.pageSizes[page])};
    }
    return location.pak != nullptr;
}

bool readPageRange(const Family& family, const PakData& owner, RPakPagePtr_s ptr, size_t length,
                   std::vector<uint8>& out, std::string& error) {
    if (ptr.pageIndex == 0xffffffffu || ptr.pageIndex >= family.pages.size()) { error = "invalid page index"; return false; }
    {
        // Which paks hold the pages of the range is known from the layout alone; decode the missing ones together.
        std::vector<const PakData*> need;
        size_t remaining = length;
        uint32 page = ptr.pageIndex;
        size_t pageOffset = ptr.offset;
        while (remaining) {
            PageLocation loc;
            if (!resolvePageAtVersion(family, owner, page, loc) || pageOffset > loc.size) break;   // reported below
            if (!loc.pak->loaded.load(std::memory_order_acquire) && std::find(need.begin(), need.end(), loc.pak) == need.end())
                need.push_back(loc.pak);
            const size_t available = loc.size - pageOffset;
            if (!available) break;
            remaining -= std::min(available, remaining);
            pageOffset = 0;
            if (remaining) {
                if (page + 1 >= family.pages.size()) break;
                ++page;
            }
        }
        if (!need.empty() && !ensurePaksLoaded(family, need, error)) return false;
    }
    out.resize(length);
    size_t remaining = length, dest = 0;
    uint32 page = ptr.pageIndex;
    size_t pageOffset = ptr.offset;
    while (remaining) {
        PageLocation loc;
        if (!resolvePageAtVersion(family, owner, page, loc) || pageOffset > loc.size) {
            error = "missing page in patch chain"; return false;
        }
        const size_t available = loc.size - pageOffset;
        if (!available) { error = "empty page in patch chain"; return false; }
        const size_t chunk = std::min(available, remaining);
        std::memcpy(out.data() + dest, loc.pak->bytes.data() + loc.offset + pageOffset, chunk);
        dest += chunk;
        remaining -= chunk;
        pageOffset = 0;
        if (remaining) {
            if (page + 1 >= family.pages.size()) { error = "asset range past final page"; return false; }
            ++page;
        }
    }
    return true;
}

bool readCString(const Family& family, const PakData& owner, RPakPagePtr_s ptr, std::string& value) {
    if (ptr.pageIndex == 0xffffffffu || ptr.pageIndex >= family.pages.size()) return false;
    PageLocation loc;
    if (!resolvePageAtVersion(family, owner, ptr.pageIndex, loc) || ptr.offset >= loc.size) return false;
    if (!loc.pak->loaded.load(std::memory_order_acquire)) {
        std::string ignored;
        if (!ensurePaksLoaded(family, {loc.pak}, ignored)) return false;
    }
    const char* data = reinterpret_cast<const char*>(loc.pak->bytes.data() + loc.offset + ptr.offset);
    const size_t maximum = loc.size - ptr.offset;
    const void* nul = std::memchr(data, 0, maximum);
    if (!nul) return false;
    const auto length = static_cast<const char*>(nul) - data;
    if (length <= 0 || length > 4096) return false;
    value.assign(data, static_cast<size_t>(length));
    return true;
}


bool readPageHeader(const Family& family, const PakData& owner, RPakPagePtr_s ptr, size_t length,
                    std::vector<uint8>& header) {
    std::string ignored;
    return readPageRange(family, owner, ptr, length, header, ignored);
}


struct AssetKey {
    uint64 guid;
    uint32 assetType;
    bool operator==(const AssetKey& o) const noexcept { return guid == o.guid && assetType == o.assetType; }
};
struct AssetKeyHash {
    size_t operator()(const AssetKey& k) const noexcept {
        uint64 x = k.guid ^ (static_cast<uint64>(k.assetType) << 32);
        x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33;
        return static_cast<size_t>(x);
    }
};
bool readAssetEnt(const PakData& pak, uint32 index, RPakAssetEntryV7_s& asset) {
    if (index >= pak.header.assetCount) return false;
    const size_t off = pak.assetTableOffset + static_cast<size_t>(index) * sizeof(RPakAssetEntryV7_s);
    if (off > pak.bytes.size() || sizeof(RPakAssetEntryV7_s) > pak.bytes.size() - off) return false;
    std::memcpy(&asset, pak.bytes.data() + off, sizeof(asset));
    return true;
}

bool readHeaderAndName(const Family& family, const PakData& owner, const RPakAssetEntryV7_s& asset,
                       std::vector<uint8>& header, std::string& name) {
    const size_t required = asset.assetType == kTxtr ? sizeof(TextureAssetHeaderV8_s) :
        asset.assetType == kMatl ? sizeof(MaterialAssetHeaderV12_s) : sizeof(ShaderSetAssetHeaderV8_s);
    if (asset.headerSize && asset.headerSize < required) return false;
    if (!readPageHeader(family, owner, asset.headerPtr, required, header)) return false;
    const size_t ptrOffset = asset.assetType == kMatl ? offsetof(MaterialAssetHeaderV12_s, namePtr) :
        asset.assetType == kTxtr ? offsetof(TextureAssetHeaderV8_s, namePtr) : offsetof(ShaderSetAssetHeaderV8_s, namePtr);
    if (ptrOffset + sizeof(RPakPagePtr_s) > header.size()) return false;
    RPakPagePtr_s namePtr{};
    std::memcpy(&namePtr, header.data() + ptrOffset, sizeof(RPakPagePtr_s));
    if (!readCString(family, owner, namePtr, name)) return false;
    if (!validUtf8(name)) return false;
    for (unsigned char c : name) if (c < 0x20u || c == 0x7fu) return false;
    return true;
}

bool writeString(std::ofstream& out, const std::string& s) {
    if (s.size() > 0xffffffffu) return false;
    const uint32 n = static_cast<uint32>(s.size());
    out.write(reinterpret_cast<const char*>(&n), sizeof(n));
    if (n) out.write(s.data(), n);
    return static_cast<bool>(out);
}
bool readString(std::ifstream& in, std::string& s, uint32 max = 1u << 20) {
    uint32 n = 0;
    if (!in.read(reinterpret_cast<char*>(&n), sizeof(n)) || n > max) return false;
    s.resize(n);
    return !n || static_cast<bool>(in.read(s.data(), n));
}

template<class T> bool writePod(std::ofstream& out, const T& v) {
    out.write(reinterpret_cast<const char*>(&v), sizeof(v)); return static_cast<bool>(out);
}
template<class T> bool readPod(std::ifstream& in, T& v) {
    return static_cast<bool>(in.read(reinterpret_cast<char*>(&v), sizeof(v)));
}

struct CacheEntry {
    std::shared_ptr<Family> family;
    std::list<uint32>::iterator age;
};
std::atomic<uint64> gFamilyLoadCount{0};
std::atomic<uint64> gFamilyLoadMicroseconds{0};

// Process-wide cap on pak loads running at once (read + RTech decode). Every getFamily caller always makes progress
// on its own thread and counts as one active load; helper threads are only started while the count is below the cap,
// and nothing ever blocks waiting for a slot, so concurrent families (provider workers, index scan threads) share the
// cap without deadlock or oversubscription.
std::atomic<unsigned> gPakLoadsActive{0};
// Set on the index scan threads: their pak decode helpers run below normal priority so a first-launch index build (a few seconds of
// every core) does not compete with the engine start-up and the main menu.
thread_local bool tLowPriorityLoad = false;
unsigned pakLoadLimit() {
    static const unsigned limit = [] {
        const unsigned hardware = std::thread::hardware_concurrency();
        return hardware > 3u ? hardware - 2u : 1u;
    }();
    return limit;
}

// R2TEX_LAZY_PAKS=0 decodes every pak of a family when the family is first used (the behavior before the pak layout was persisted in
// the index); the default decodes only the paks that own a page that is read.
bool lazyPaksEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("R2TEX_LAZY_PAKS");
        return !(value && value[0] == '0');
    }();
    return enabled;
}

// Runs fn(slot) for every slot in `order` (claimed in that order) on the calling thread plus helper threads while the process-wide
// cap allows. An exception thrown by fn is rethrown here after every claimed slot finished.
template<class Fn>
void runPakLoads(const std::vector<size_t>& order, Fn&& fn) {
    const size_t count = order.size();
    std::atomic<size_t> next{0};
    std::exception_ptr failure;
    std::mutex failureMutex;
    // Claims and runs one slot; false once every slot is claimed.
    const auto loadNext = [&]() {
        const size_t k = next.fetch_add(1, std::memory_order_relaxed);
        if (k >= count) return false;
        try {
            fn(order[k]);
        } catch (...) {
            std::lock_guard<std::mutex> lock(failureMutex);
            if (!failure) failure = std::current_exception();
        }
        return true;
    };
    std::vector<std::thread> helpers;
    const bool lowPriority = tLowPriorityLoad;
    gPakLoadsActive.fetch_add(1, std::memory_order_relaxed);   // the calling thread
    const auto spawnHelpers = [&]() {
        const unsigned limit = pakLoadLimit();
        while (helpers.size() + 1 < count && next.load(std::memory_order_relaxed) < count) {
            unsigned active = gPakLoadsActive.load(std::memory_order_relaxed);
            if (active >= limit) return;
            if (!gPakLoadsActive.compare_exchange_weak(active, active + 1, std::memory_order_relaxed)) continue;
            try {
                helpers.emplace_back([&, lowPriority]() {
                    if (lowPriority) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    while (loadNext()) {}
                    gPakLoadsActive.fetch_sub(1, std::memory_order_relaxed);
                });
            } catch (...) {
                gPakLoadsActive.fetch_sub(1, std::memory_order_relaxed);
                return;
            }
        }
    };
    // The caller loads one at a time and re-checks for free slots between them.
    spawnHelpers();
    while (loadNext()) spawnHelpers();
    for (auto& helper : helpers) helper.join();
    gPakLoadsActive.fetch_sub(1, std::memory_order_relaxed);
    if (failure) std::rethrow_exception(failure);
}

// Loads the given paks (indices into `paks`) in full and returns the ones that loaded, in the order of `members`.
// A pak that fails to load is skipped; the first failure (pak name and reason) is stored in `firstFailure` when given.
// Largest paks are claimed first so the biggest decode starts immediately.
std::vector<std::shared_ptr<PakData>> loadPaksConcurrent(const std::vector<PakInfo>& paks, const std::vector<uint32>& members,
                                                         std::string* firstFailure = nullptr) {
    const size_t count = members.size();
    std::vector<std::shared_ptr<PakData>> loaded(count);
    std::vector<std::string> failures(count);
    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return paks[members[a]].fileSize > paks[members[b]].fileSize;
    });
    runPakLoads(order, [&](size_t slot) {
        auto pak = std::make_shared<PakData>();
        std::string why;
        if (loadPak(paks[members[slot]], members[slot], *pak, why)) loaded[slot] = std::move(pak);
        else failures[slot] = paks[members[slot]].relativeName + ": " + (why.empty() ? std::string("decode failed") : why);
    });
    std::vector<std::shared_ptr<PakData>> result;
    result.reserve(count);
    for (auto& pak : loaded) if (pak) result.push_back(std::move(pak));
    if (firstFailure)
        for (const auto& failure : failures)
            if (!failure.empty()) { *firstFailure = failure; break; }
    return result;
}

struct Database {
    fs::path installDir;
    fs::path pakDir;
    std::vector<fs::path> extraPakDirs;   // rpaks outside the install (map mods); indexed with the install's own
    fs::path cacheFile;
    std::string installIdentity;
    std::vector<PakInfo> paks;
    std::vector<std::vector<uint32>> familyMembers;
    std::vector<std::string> familyNames;
    std::unordered_map<AssetKey, PakAssetRef, AssetKeyHash> assets;
    std::mutex familyMutex;
    std::unordered_map<uint32, CacheEntry> families;
    std::list<uint32> lru;
    size_t familyBytes = 0;
    std::unordered_map<uint32, int> familyPins;       // family -> queued-work pin count (see pinFamily)
    std::unordered_map<uint32, int> loadingFamilies;  // family -> decodes running in it right now (family creation or lazy pak decode)
    // Families the index scan could not read (name and reason). Their assets are missing from `assets`: such an index serves this
    // session and is reported (IndexProblems), but is never persisted, because a saved partial index would hide those textures
    // until the paks change.
    std::vector<std::string> indexProblems;
    std::vector<PakMeta> pakMeta;                            // per pak (index order): layout persisted in r2tex.pageIndex

    std::unordered_map<uint32, std::shared_ptr<std::mutex>> familyLoadLocks;
    // Lower-case, slash-normalized asset name -> guid, built on first use, for texture records whose guid is
    // not hash("texture/<name>.rpak") (the per-map overview images "overviews\<map>").
    std::once_flag textureNamesOnce;
    std::unordered_map<std::string, uint64> textureNames;

    // True while the family object is cached and nothing is decoding in it. With a persisted layout the object itself costs nothing,
    // paks decode lazily when a page they own is read; a family a worker is decoding into is "loading", not "resident".
    bool isFamilyResident(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        return families.find(id) != families.end() && loadingFamilies.find(id) == loadingFamilies.end();
    }
    void beginLoading(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        ++loadingFamilies[id];
    }
    void endLoading(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        const auto it = loadingFamilies.find(id);
        if (it != loadingFamilies.end() && --it->second <= 0) loadingFamilies.erase(it);
    }
    // A lazy pak decode made `added` more bytes of the family resident.
    void addFamilyBytes(const Family& family, size_t added) {
        std::lock_guard<std::mutex> lock(familyMutex);
        family.bytes.fetch_add(added, std::memory_order_relaxed);
        const auto found = families.find(family.id);
        if (found == families.end() || found->second.family.get() != &family) return;   // already evicted: only the holder keeps it
        familyBytes += added;
        evictLocked(family.id);
    }

    // Families are built under a per-family lock (not familyMutex), so workers needing different families build them in parallel.
    // Builds (or returns the cached) family. With a persisted pak layout the family is created without decoding anything: a pak is
    // read and RTech-decoded the first time a page it owns is read (ensurePaksLoaded). `eager` (the index scan, or a pak without a
    // persisted layout) decodes every pak now and records its layout in pakMeta.
    std::shared_ptr<Family> getFamily(uint32 id, std::string& error, bool eager = false) {
        std::shared_ptr<std::mutex> loadLock;
        {
            std::lock_guard<std::mutex> lock(familyMutex);
            auto found = families.find(id);
            if (found != families.end()) {
                lru.splice(lru.begin(), lru, found->second.age);
                return found->second.family;
            }
            if (id >= familyMembers.size()) { error = "invalid package family"; return {}; }
            auto& slot = familyLoadLocks[id];
            if (!slot) slot = std::make_shared<std::mutex>();
            loadLock = slot;
        }
        std::unique_lock<std::mutex> loading(*loadLock, std::defer_lock);
        {
            R2P_SCOPE_L("d.fam.wait", familyNames[id]);
            loading.lock();
        }
        {
            std::lock_guard<std::mutex> lock(familyMutex);
            auto found = families.find(id);
            if (found != families.end()) {
                lru.splice(lru.begin(), lru, found->second.age);
                return found->second.family;
            }
        }
        beginLoading(id);
        struct LoadingGuard {
            Database& db; uint32 id;
            ~LoadingGuard() { db.endLoading(id); }
        } loadingGuard{*this, id};
        R2P_SCOPE_B(profileFamily, "d.fam.load", familyNames[id]);
        const auto familyLoadStart = std::chrono::steady_clock::now();
        auto family = std::make_shared<Family>();
        family->id = id;
        family->db = this;
        const auto& members = familyMembers[id];
        family->paks.resize(members.size());
        std::vector<size_t> eagerSlots;
        for (size_t slot = 0; slot < members.size(); ++slot) {
            const uint32 ownerPak = members[slot];
            if (!eager && lazyPaksEnabled() && pakMeta[ownerPak].valid) {
                auto pak = std::make_shared<PakData>();
                pak->infoIndex = ownerPak;
                applyMeta(*pak, pakMeta[ownerPak]);
                family->paks[slot] = std::move(pak);
            } else {
                eagerSlots.push_back(slot);
            }
        }
        if (!eagerSlots.empty()) {
            std::vector<uint32> eagerMembers;
            eagerMembers.reserve(eagerSlots.size());
            for (const size_t slot : eagerSlots) eagerMembers.push_back(members[slot]);
            std::string pakFailure;
            for (auto& loaded : loadPaksConcurrent(paks, eagerMembers, &pakFailure)) {
                for (const size_t slot : eagerSlots) {
                    if (members[slot] != loaded->infoIndex) continue;
                    pakMeta[loaded->infoIndex] = metaOf(*loaded);
                    family->paks[slot] = std::move(loaded);
                    break;
                }
            }
            // The index scan (eager) must see every pak of the family: a patch pak that is skipped silently leaves its assets out of the
            // index, and the persisted index would hide them until the paks change.
            if (eager && !pakFailure.empty()) { error = pakFailure; return {}; }
        }
        family->paks.erase(std::remove(family->paks.begin(), family->paks.end(), std::shared_ptr<PakData>()), family->paks.end());
        uint32 maxPages = 0;
        size_t familyBytesNow = 0;
        for (const auto& pak : family->paks) {
            familyBytesNow += pak->memoryBytes();
            maxPages = std::max(maxPages, static_cast<uint32>(pak->pageOffsets.size()));
        }
        family->bytes.store(familyBytesNow, std::memory_order_relaxed);
        family->pages.resize(maxPages);
        for (const auto& pak : family->paks) {
            for (uint32 page = pak->firstPage; page < pak->pageOffsets.size(); ++page) {
                const size_t pageOffset = pak->pageOffsets[page];
                if (pageOffset == std::numeric_limits<size_t>::max()) continue;
                family->pages[page] = {pak.get(), pageOffset, static_cast<size_t>(pak->pageSizes[page])};
            }
        }
        if (family->paks.empty()) { error = "cannot load any pak in family " + familyNames[id]; return {}; }
        profileFamily.SetBytes(familyBytesNow);
        gFamilyLoadCount.fetch_add(1, std::memory_order_relaxed);
        gFamilyLoadMicroseconds.fetch_add(static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - familyLoadStart).count()), std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(familyMutex);
        lru.push_front(id);
        families.emplace(id, CacheEntry{family, lru.begin()});
        familyBytes += familyBytesNow;
        evictLocked(id);
        return family;
    }

    // Evicts least recently used families until the cache fits its limit. A family the caller pinned (queued work still needs
    // it) and `keep` (the family that was just loaded) stay; when everything left is pinned the cache is over its limit rather
    // than thrashing.
    void evictLocked(uint32 keep) {
        evictDownToLocked(gFamilyCacheLimit.load(std::memory_order_relaxed), keep);
    }

    void evictDownToLocked(size_t limit, uint32 keep) {
        for (auto it = lru.end(); familyBytes > limit && it != lru.begin();) {
            --it;
            const uint32 oldId = *it;
            if (oldId == keep) continue;
            const auto pin = familyPins.find(oldId);
            if (pin != familyPins.end() && pin->second > 0) continue;
            auto old = families.find(oldId);
            if (old != families.end()) {
                familyBytes -= old->second.family->bytes;
                families.erase(old);
            }
            it = lru.erase(it);
        }
    }

    // Drops every family no caller has pinned (a worker that still holds one keeps it alive until it is done).
    void releaseUnpinnedFamilies() {
        std::lock_guard<std::mutex> lock(familyMutex);
        evictDownToLocked(0, std::numeric_limits<uint32>::max());
    }

    void dropCachedFamilies() {
        std::lock_guard<std::mutex> lock(familyMutex);
        families.clear();
        lru.clear();
        familyBytes = 0;
    }

    // Pins keep a family resident while the provider has queued work for it (nested calls count).
    void pinFamily(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        ++familyPins[id];
    }
    void unpinFamily(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        const auto pin = familyPins.find(id);
        if (pin == familyPins.end() || pin->second <= 0) return;
        if (--pin->second == 0) {
            familyPins.erase(pin);
            evictLocked(std::numeric_limits<uint32>::max());
        }
    }
    bool isFamilyLoading(uint32 id) {
        std::lock_guard<std::mutex> lock(familyMutex);
        return loadingFamilies.find(id) != loadingFamilies.end();
    }
    size_t residentBytes(bool pinnedOnly) {
        std::lock_guard<std::mutex> lock(familyMutex);
        if (!pinnedOnly) return familyBytes;
        size_t total = 0;
        for (const auto& pair : families) {
            const auto pin = familyPins.find(pair.first);
            if (pin != familyPins.end() && pin->second > 0) total += pair.second.family->bytes;
        }
        return total;
    }
    // What decoding the family costs in memory (the sum of its paks' decoded sizes).
    size_t decodedBytes(uint32 id) const {
        size_t total = 0;
        if (id < familyMembers.size())
            for (const uint32 ownerPak : familyMembers[id]) total += static_cast<size_t>(paks[ownerPak].decodedSize);
        return total;
    }
};

bool ensurePaksLoaded(const Family& family, const std::vector<const PakData*>& need, std::string& error) {
    Database& db = *family.db;
    std::vector<const PakData*> todo;
    for (const PakData* pak : need)
        if (!pak->loaded.load(std::memory_order_acquire) && std::find(todo.begin(), todo.end(), pak) == todo.end()) todo.push_back(pak);
    if (todo.empty()) return true;
    db.beginLoading(family.id);
    struct LoadingGuard {
        Database& db; uint32 id;
        ~LoadingGuard() { db.endLoading(id); }
    } loadingGuard{db, family.id};
    R2P_SCOPE_B(profileLoad, "d.fam.paks", db.familyNames[family.id]);
    const auto start = std::chrono::steady_clock::now();
    std::vector<size_t> order(todo.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return db.paks[todo[a]->infoIndex].fileSize > db.paks[todo[b]->infoIndex].fileSize;
    });
    std::atomic<size_t> added{0};
    std::mutex errorMutex;
    std::string firstError;
    runPakLoads(order, [&](size_t k) {
        size_t bytesAdded = 0;
        std::string why;
        if (!loadPakBytes(db.paks[todo[k]->infoIndex], *todo[k], bytesAdded, why)) {
            std::lock_guard<std::mutex> lock(errorMutex);
            if (firstError.empty()) firstError = why.empty() ? "pak decode failed" : why;
            return;
        }
        if (bytesAdded) {
            added.fetch_add(bytesAdded, std::memory_order_relaxed);
            db.addFamilyBytes(family, bytesAdded);
        }
    });
    profileLoad.SetBytes(added.load(std::memory_order_relaxed));
    gFamilyLoadMicroseconds.fetch_add(static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
    if (!firstError.empty()) { error = firstError; return false; }
    return true;
}

std::mutex g_openMutex;
std::shared_ptr<Database> g_database;

// True when the pak `ownerPak` comes from one of the extra directories (a map mod) rather than from the install.
bool isExtraPak(const Database& db, size_t ownerPak) {
    const fs::path directory = db.paks[ownerPak].path.parent_path();
    return std::find(db.extraPakDirs.begin(), db.extraPakDirs.end(), directory) != db.extraPakDirs.end();
}

bool enumeratePaks(Database& db, std::string& error) {
    db.pakDir = db.installDir / L"paks" / L"Win64";
    std::error_code ec;
    if (!fs::is_directory(db.pakDir, ec)) { error = "R2 install has no paks/Win64 directory: " + db.pakDir.u8string(); return false; }
    std::vector<fs::path> paths;
    std::vector<fs::path> directories{ db.pakDir };
    directories.insert(directories.end(), db.extraPakDirs.begin(), db.extraPakDirs.end());
    for (const fs::path& directory : directories) {
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            if (lowerAscii(it->path().extension().u8string()) == ".rpak") paths.push_back(it->path());
        }
        if (ec) { error = "cannot enumerate rpaks in " + directory.u8string() + ": " + ec.message(); return false; }
    }
    std::sort(paths.begin(), paths.end(), [](const fs::path& a, const fs::path& b) {
        return lowerAscii(a.filename().u8string()) < lowerAscii(b.filename().u8string());
    });
    if (paths.empty()) { error = "no rpaks found in " + db.pakDir.u8string(); return false; }
    std::map<std::string, std::vector<uint32>> byFamily;
    for (const auto& path : paths) {
        PakInfo info;
        if (!readPakInfo(path, info, error)) return false;
        const uint32 index = static_cast<uint32>(db.paks.size());
        db.paks.push_back(std::move(info));
        byFamily[db.paks.back().familyName].push_back(index);
    }
    db.pakMeta.assign(db.paks.size(), PakMeta{});
    db.familyNames.reserve(byFamily.size());
    db.familyMembers.reserve(byFamily.size());
    uint32 familyIndex = 0;
    for (auto& pair : byFamily) {
        db.familyNames.push_back(pair.first);
        auto& members = pair.second;
        std::sort(members.begin(), members.end(), [&](uint32 a, uint32 b) {
            if (db.paks[a].patchIndex != db.paks[b].patchIndex) return db.paks[a].patchIndex < db.paks[b].patchIndex;
            return lowerAscii(db.paks[a].relativeName) < lowerAscii(db.paks[b].relativeName);
        });
        for (auto pi : members) {
            db.paks[pi].family = familyIndex;
            db.paks[pi].familyName = pair.first;
        }
        db.familyMembers.push_back(members);
        ++familyIndex;
    }
    return true;
}

// Pak layout record of the index (version 11): valid flag, then header, table offset, first page, patch stream size, page count,
// page sizes, page offsets (0xffffffff: the page is not in this pak) and the starpak path list.
bool writePakMeta(std::ofstream& out, const PakMeta& m) {
    const uint8 valid = m.valid && m.pageSizes.size() == m.pageOffsets.size() ? 1 : 0;
    if (!writePod(out, valid)) return false;
    if (!valid) return true;
    const uint64 assetTableOffset = m.assetTableOffset;
    const uint32 pages = static_cast<uint32>(m.pageSizes.size());
    if (!writePod(out, m.header) || !writePod(out, assetTableOffset) || !writePod(out, m.firstPage) ||
        !writePod(out, m.patchStreamSize) || !writePod(out, pages)) return false;
    if (pages) out.write(reinterpret_cast<const char*>(m.pageSizes.data()), static_cast<std::streamsize>(pages) * 4);
    std::vector<uint32> offsets(pages);
    for (uint32 i = 0; i < pages; ++i)
        offsets[i] = m.pageOffsets[i] == std::numeric_limits<size_t>::max() ? 0xffffffffu : static_cast<uint32>(m.pageOffsets[i]);
    if (pages) out.write(reinterpret_cast<const char*>(offsets.data()), static_cast<std::streamsize>(pages) * 4);
    const uint32 starpaks = static_cast<uint32>(m.starpaks.size());
    if (!writePod(out, starpaks)) return false;
    for (const auto& s : m.starpaks) if (!writeString(out, s)) return false;
    return static_cast<bool>(out);
}
bool readPakMeta(std::ifstream& in, PakMeta& m, uint64 decodedSize) {
    m = PakMeta{};
    uint8 valid = 0;
    if (!readPod(in, valid) || valid > 1) return false;
    if (!valid) return true;
    uint64 assetTableOffset = 0;
    uint32 pages = 0;
    if (!readPod(in, m.header) || !readPod(in, assetTableOffset) || !readPod(in, m.firstPage) ||
        !readPod(in, m.patchStreamSize) || !readPod(in, pages)) return false;
    if (m.header.magic != 0x6b615052u || m.header.memPageCount != pages || pages > 65535u || m.firstPage > pages ||
        assetTableOffset > decodedSize) return false;
    m.assetTableOffset = static_cast<size_t>(assetTableOffset);
    m.pageSizes.resize(pages);
    std::vector<uint32> offsets(pages);
    if (pages && (!in.read(reinterpret_cast<char*>(m.pageSizes.data()), static_cast<std::streamsize>(pages) * 4) ||
                  !in.read(reinterpret_cast<char*>(offsets.data()), static_cast<std::streamsize>(pages) * 4))) return false;
    m.pageOffsets.resize(pages);
    for (uint32 i = 0; i < pages; ++i) {
        if (offsets[i] == 0xffffffffu) { m.pageOffsets[i] = std::numeric_limits<size_t>::max(); continue; }
        if (m.pageSizes[i] < 0 || static_cast<uint64>(offsets[i]) + static_cast<uint32>(m.pageSizes[i]) > decodedSize) return false;
        m.pageOffsets[i] = offsets[i];
    }
    uint32 starpaks = 0;
    if (!readPod(in, starpaks) || starpaks > 4096u) return false;
    m.starpaks.resize(starpaks);
    for (auto& s : m.starpaks) if (!readString(in, s, 4096)) return false;
    m.valid = true;
    return true;
}

bool cacheMatches(const fs::path& cachePath, Database& db, std::string& error) {
    std::ifstream in(cachePath, std::ios::binary);
    if (!in) return false;
    // The cached database is validated against the install path and every pak timestamp.
    std::array<char, 8> magic{};
    uint32 version = 0, pakCount = 0;
    uint64 assetCount = 0;
    std::string installIdentity;
    if (!in.read(magic.data(), magic.size()) || magic != std::array<char,8>{'R','2','T','E','X','I','D','X'} ||
        !readPod(in, version) || version != kIndexVersion || !readString(in, installIdentity, 32768) ||
        !readPod(in, pakCount) || !readPod(in, assetCount) ||
        pakCount != db.paks.size() || assetCount > 1000000ull) return false;
    for (uint32 i = 0; i < pakCount; ++i) {
        std::string name;
        uint64 size = 0;
        int64 stamp = 0;
        uint32 family = 0;
        uint16 patch = 0;
        if (!readString(in, name, 4096) || !readPod(in, size) || !readPod(in, stamp) || !readPod(in, family) || !readPod(in, patch)) return false;
        const auto& expected = db.paks[i];
        if (name != expected.relativeName || size != expected.fileSize || stamp != expected.contentKey ||
            family != expected.family || patch != expected.patchIndex) return false;
        if (!readPakMeta(in, db.pakMeta[i], expected.decodedSize)) return false;
    }
    std::unordered_map<AssetKey, PakAssetRef, AssetKeyHash> records;
    records.reserve(static_cast<size_t>(assetCount));
    for (uint64 i = 0; i < assetCount; ++i) {
        PakAssetRef r{};
        if (!readPod(in, r.guid) || !readPod(in, r.assetType) || !readPod(in, r.ownerPak) || !readPod(in, r.assetIndex) ||
            !readPod(in, r.headerPtr.pageIndex) || !readPod(in, r.headerPtr.offset) || !readPod(in, r.cpuPtr.pageIndex) || !readPod(in, r.cpuPtr.offset) ||
            !readPod(in, r.packedStarpakOffset) || !readPod(in, r.version) || !readPod(in, r.headerSize) || !readString(in, r.name, 4096)) return false;
        if (r.ownerPak >= db.paks.size() || (r.assetType != kTxtr && r.assetType != kMatl && r.assetType != kShds) || r.name.empty()) return false;
        r.family = db.paks[r.ownerPak].family;
        records.emplace(AssetKey{r.guid, r.assetType}, std::move(r));
    }
    if (!in) return false;
    db.assets = std::move(records);
    error.clear();
    return true;
}

bool saveIndex(const fs::path& path, const Database& db, std::string& error) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) { error = "cannot create cache directory: " + ec.message(); return false; }
    const fs::path tmp = path.wstring() + L".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) { error = "cannot create index: " + tmp.u8string(); return false; }
    out.write(kIndexMagic, sizeof(kIndexMagic));
    const uint32 version = kIndexVersion;
    const uint32 pakCount = static_cast<uint32>(db.paks.size());
    const uint64 assetCount = db.assets.size();
    if (!writePod(out, version) || !writeString(out, db.installIdentity) || !writePod(out, pakCount) || !writePod(out, assetCount)) {
        error = "cannot write cache header"; return false;
    }
    for (size_t pi = 0; pi < db.paks.size(); ++pi) {
        const auto& p = db.paks[pi];
        if (!writeString(out, p.relativeName) || !writePod(out, p.fileSize) || !writePod(out, p.contentKey) ||
            !writePod(out, p.family) || !writePod(out, p.patchIndex) || !writePakMeta(out, db.pakMeta[pi])) {
            error = "cannot write cache pak list"; return false;
        }
    }
    std::vector<const PakAssetRef*> sorted;
    sorted.reserve(db.assets.size());
    for (const auto& pair : db.assets) sorted.push_back(&pair.second);
    std::sort(sorted.begin(), sorted.end(), [](const PakAssetRef* a, const PakAssetRef* b) {
        if (a->assetType != b->assetType) return a->assetType < b->assetType;
        return a->guid < b->guid;
    });
    for (const PakAssetRef* r : sorted) {
        if (!writePod(out, r->guid) || !writePod(out, r->assetType) || !writePod(out, r->ownerPak) || !writePod(out, r->assetIndex) ||
            !writePod(out, r->headerPtr.pageIndex) || !writePod(out, r->headerPtr.offset) || !writePod(out, r->cpuPtr.pageIndex) || !writePod(out, r->cpuPtr.offset) ||
            !writePod(out, r->packedStarpakOffset) || !writePod(out, r->version) || !writePod(out, r->headerSize) || !writeString(out, r->name)) {
            error = "cannot write cache asset table"; return false;
        }
    }
    out.close();
    if (!out) { error = "cannot finish index write"; return false; }
    fs::remove(path, ec);
    ec.clear();
    fs::rename(tmp, path, ec);
    if (ec) { error = "cannot replace index: " + ec.message(); fs::remove(tmp, ec); return false; }
    return true;
}

bool buildIndex(Database& db, std::string& error) {
    const auto begin = std::chrono::steady_clock::now();
    // The scan touches every family once and nothing is looked at twice, so it does not need the full family cache.
    const size_t savedCacheLimit = gFamilyCacheLimit.load(std::memory_order_relaxed);
    gFamilyCacheLimit.store(std::min<size_t>(savedCacheLimit, 1024ull * 1024ull * 1024ull), std::memory_order_relaxed);
    db.assets.clear();
    db.indexProblems.clear();
    db.pakMeta.assign(db.paks.size(), PakMeta{});
    const uint32 familyCount = static_cast<uint32>(db.familyMembers.size());
    using AssetMap = decltype(db.assets);
    // Scans one family into `out`. Within a family the patch rule below decides replacements; across
    // families the lowest family id wins (a key found in an earlier family is never replaced), which is
    // exactly what the merge step reproduces when families are scanned concurrently.
    std::mutex problemMutex;
    const auto recordProblem = [&](uint32 familyId, const std::string& why) {
        std::lock_guard<std::mutex> lock(problemMutex);
        db.indexProblems.push_back(db.familyNames[familyId] + ": " + (why.empty() ? std::string("cannot read") : why));
    };
    auto scanFamily = [&](uint32 familyId, AssetMap& out) {
        std::string familyError;
        auto family = db.getFamily(familyId, familyError, true);
        if (!family) { recordProblem(familyId, familyError); return; }
        for (const auto& pakPtr : family->paks) {
            const PakData& pak = *pakPtr;
            for (uint32 ai = 0; ai < pak.header.assetCount; ++ai) {
                RPakAssetEntryV7_s asset{};
                if (!readAssetEnt(pak, ai, asset) || (asset.assetType != kTxtr && asset.assetType != kMatl && asset.assetType != kShds)) continue;
                const uint32 requiredVersion = asset.assetType == kTxtr || asset.assetType == kShds ? 8u : 12u;
                if (asset.version != requiredVersion) continue;
                std::vector<uint8> header;
                std::string name;
                if (!readHeaderAndName(*family, pak, asset, header, name)) continue;
                PakAssetRef record;
                record.guid = asset.guid;
                record.assetType = asset.assetType;
                record.ownerPak = pak.infoIndex;
                record.assetIndex = ai;
                record.headerPtr = asset.headerPtr;
                record.cpuPtr = asset.cpuPtr;
                record.packedStarpakOffset = asset.packedStarpakOffset;
                record.version = asset.version;
                record.headerSize = asset.headerSize;
                record.family = db.paks[record.ownerPak].family;
                record.name = name;
                const AssetKey key{record.guid, record.assetType};
                auto found = out.find(key);
                if (found == out.end()) {
                    out.emplace(key, std::move(record));
                } else {
                    const auto& oldPak = db.paks[found->second.ownerPak];
                    const auto& newPak = db.paks[record.ownerPak];
                    const auto pageIsLocal = [](const PakData& pak, RPakPagePtr_s ptr) {
                        return ptr.pageIndex < pak.pageOffsets.size() &&
                            pak.pageOffsets[ptr.pageIndex] != std::numeric_limits<size_t>::max();
                    };
                    // Patch asset tables repeat inherited entries; only local pages identify replacements.
                    if (newPak.family == oldPak.family && newPak.patchIndex >= oldPak.patchIndex &&
                        (pageIsLocal(pak, record.headerPtr) || pageIsLocal(pak, record.cpuPtr))) {
                        found->second = std::move(record);
                    }
                }
            }
        }
    };
    // The scan is dominated by RTech-decoding every family and families are independent, so it runs on a
    // few threads. The index file is written in (assetType, guid) order, so the result does not depend on the
    // thread count. R2TEX_INDEX_THREADS overrides the default (1 = the old sequential scan).
    unsigned scanThreads = std::clamp(std::thread::hardware_concurrency() / 4u, 2u, 6u);
    if (const char* threadsEnv = std::getenv("R2TEX_INDEX_THREADS")) {
        const int requested = std::atoi(threadsEnv);
        if (requested > 0) scanThreads = static_cast<unsigned>(std::min(requested, 32));
    }
    scanThreads = std::min<unsigned>(scanThreads, std::max<uint32>(familyCount, 1u));
    if (scanThreads <= 1) {
        for (uint32 familyId = 0; familyId < familyCount; ++familyId) {
            scanFamily(familyId, db.assets);
            std::cerr << "index: scanned family " << (familyId + 1) << "/" << familyCount
                      << " (" << db.familyNames[familyId] << ")\r";
        }
    } else {
        std::vector<AssetMap> locals(familyCount);
        std::atomic<uint32> nextFamily{0};
        std::vector<std::thread> pool;
        pool.reserve(scanThreads);
        for (unsigned t = 0; t < scanThreads; ++t)
            pool.emplace_back([&]() {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                tLowPriorityLoad = true;
                for (;;) {
                    const uint32 id = nextFamily.fetch_add(1, std::memory_order_relaxed);
                    if (id >= familyCount) return;
                    try { scanFamily(id, locals[id]); } catch (const std::exception& e) { locals[id].clear(); recordProblem(id, e.what()); }
                    catch (...) { locals[id].clear(); recordProblem(id, "unexpected error"); }
                }
            });
        for (auto& worker : pool) worker.join();
        for (auto& local : locals)
            for (auto& entry : local) db.assets.emplace(entry.first, std::move(entry.second));
    }
    std::cerr << "\n";
    gFamilyCacheLimit.store(savedCacheLimit, std::memory_order_relaxed);
    db.dropCachedFamilies();   // the scan decoded every family once; none of that is wanted resident for the first map
    if (db.assets.empty()) { error = "no txtr/matl assets indexed"; return false; }
    const auto secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::cerr << "r2tex: indexed " << db.assets.size() << " txtr/matl/shds assets from " << db.paks.size()
              << " rpaks in " << std::fixed << std::setprecision(2) << secs << " s\n";
    return true;
}

bool loadIndex(Database& db, std::string& error, bool& cacheHit) {
    cacheHit = false;
    if (cacheMatches(db.cacheFile, db, error)) {
        cacheHit = true;
        return true;
    }
    error.clear();
    if (!buildIndex(db, error)) return false;
    if (!db.indexProblems.empty()) {
        std::cerr << "r2tex: warning: index incomplete (" << db.indexProblems.size() << " family(ies) unreadable), not saved\n";
        return true;
    }
    std::string saveError;
    if (!saveIndex(db.cacheFile, db, saveError)) std::cerr << "r2tex: warning: " << saveError << "\n";
    return true;
}

std::shared_ptr<Database> getDatabase() {
    std::lock_guard<std::mutex> lock(g_openMutex);
    return g_database;
}

const PakAssetRef* findRecord(const Database& db, uint64 guid, uint32 assetType) {
    auto it = db.assets.find(AssetKey{guid, assetType});
    return it == db.assets.end() ? nullptr : &it->second;
}

const PakAssetRef* findTextureByName(Database& db, const std::string& cleaned) {
    std::call_once(db.textureNamesOnce, [&db]() {
        for (const auto& pair : db.assets) {
            const PakAssetRef& record = pair.second;
            if (record.assetType != kTxtr || record.name.empty()) continue;
            db.textureNames.emplace(NormalizeAssetName(record.name, true), record.guid);
        }
    });
    const auto it = db.textureNames.find(cleaned);
    return it == db.textureNames.end() ? nullptr : findRecord(db, it->second, kTxtr);
}

// The record a plain texture name resolves to: the guid hash first, the asset's own name second.
const PakAssetRef* findTextureRecord(Database& db, const std::string& cleaned) {
    if (const PakAssetRef* record = findRecord(db, TextureAssetGuid(cleaned), kTxtr)) return record;
    return findTextureByName(db, cleaned);
}

// `unavailable` (optional) is set when the starpak is not there to be read: the file cannot be opened or ends before the range.
bool readAtExact(const fs::path& path, uint64 offset, uint8* out, size_t count, std::string& error,
                 bool* unavailable = nullptr) {
    if (unavailable) *unavailable = false;
    if (count == 0) return true;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot open starpak " + path.u8string();
        if (unavailable) *unavailable = true;
        return false;
    }
    size_t done = 0;
    bool ok = true;
    while (done < count) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(count - done, 1u << 20));
        OVERLAPPED ov{};
        const uint64 at = offset + done;
        ov.Offset = static_cast<DWORD>(at & 0xffffffffu);
        ov.OffsetHigh = static_cast<DWORD>(at >> 32);
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) { ok = false; error = "cannot create starpak read event"; break; }
        DWORD received = 0;
        BOOL result = ReadFile(file, out + done, chunk, &received, &ov);
        if (!result && GetLastError() == ERROR_IO_PENDING) result = GetOverlappedResult(file, &ov, &received, TRUE);
        CloseHandle(ov.hEvent);
        if (!result || received != chunk) {
            ok = false; error = "short starpak range read: " + path.u8string();
            if (unavailable) *unavailable = true;
            break;
        }
        done += received;
    }
    CloseHandle(file);
    return ok;
}

} // namespace detail
using namespace detail;

uint64 PakAssetGuid(std::string_view input) {
    uint64 hash = 0;
    uint64 mixed = 0;
    uint64 multiplied = 0;
    size_t offset = 0;
    for (;;) {
        uint32 word = 0;
        uint32 slashMask = 0;
        int terminal = 0;
        for (uint32 i = 0; i < 4; ++i) {
            const size_t at = offset + i;
            if (at >= input.size() || input[at] == '\0') {
                terminal = static_cast<int>(i);
                break;
            }
            unsigned char c = static_cast<unsigned char>(input[at]);
            if (c == '\\' || c == '/') {
                slashMask |= (0x80u << (8 * i));
                if (c == '\\') c = static_cast<unsigned char>(c - 45);
            }
            c &= 0xdfu;
            word |= static_cast<uint32>(c) << (8 * i);
            terminal = -1;
        }
        uint32 terminalMask = 0xffffffffu;
        if (terminal >= 0) {
            terminalMask = terminal == 3 ? 0x00ffffffu : terminal == 2 ? 0x0000ffffu : terminal == 1 ? 0x000000ffu : 0u;
            // The original mask includes the zero byte; it does not alter the hashed word.
        }
        (void)slashMask;
        const uint64 mixedWord = (0xFB8C4D96501ull * static_cast<uint64>(word & terminalMask)) >> 24;
        multiplied = 0x0633D5F1ull * hash;
        mixed = mixedWord;
        if (terminal >= 0) {
            const size_t length = offset + static_cast<size_t>(terminal);
            return mixed + multiplied - 0x00AE502812AA7333ull * static_cast<uint32>(length);
        }
        const uint64 sum = multiplied + mixed;
        hash = (sum >> 61) ^ sum;
        offset += 4;
    }
}

std::string NormalizeAssetName(std::string_view raw, bool removeExtension) {
    std::string name(raw);
    for (char& c : name) if (c == '\\') c = '/';
    while (name.rfind("materials/", 0) == 0) name.erase(0, 10);
    while (!name.empty() && name.front() == '/') name.erase(name.begin());
    if (removeExtension) {
        const auto slash = name.find_last_of('/');
        const auto dot = name.find_last_of('.');
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) name.resize(dot);
    }
    name = lowerAscii(std::move(name));
    return name;
}

bool IsValidAssetName(const std::string& name) {
    if (!validUtf8(name) || name.empty() || name.size() >= 250) return false;
    if (name.front() == '/' || name.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start <= name.size()) {
        const auto end = name.find('/', start);
        const auto part = name.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

uint64 TextureAssetGuid(std::string_view rawName) {
    const std::string name = NormalizeAssetName(rawName, true);
    return PakAssetGuid("texture/" + name + ".rpak");
}
uint64 MaterialAssetGuid(std::string_view rawName, const char* variant) {
    const std::string name = NormalizeAssetName(rawName, true);
    return PakAssetGuid("material/" + name + "_" + variant + ".rpak");
}

void SetFamilyCacheLimitMiB(uint32 megabytes) noexcept {
    const auto maximumMiB = static_cast<uint32>(kMaximumFamilyCacheLimit / (1024ull * 1024ull));
    const auto boundedMiB = std::min(megabytes, maximumMiB);
    gFamilyCacheLimit.store(static_cast<size_t>(boundedMiB) * 1024ull * 1024ull,
                            std::memory_order_relaxed);
}
bool Open(const std::filesystem::path& installDir, const std::filesystem::path& cacheDir,
          std::string* error, bool* cacheHit, const std::vector<std::filesystem::path>& extraPakDirectories) {
    if (cacheHit) *cacheHit = false;
    std::lock_guard<std::mutex> openLock(g_openMutex);
    try {
        auto db = std::make_shared<Database>();
        db->installDir = fs::absolute(installDir).lexically_normal();
        db->installIdentity = lowerAscii(db->installDir.u8string());
        db->extraPakDirs = extraPakDirectories;
        db->cacheFile = cacheDir / L"r2tex.index";
        std::string why;
        if (!enumeratePaks(*db, why)) { if (error) *error = why; return false; }
        bool hit = false;
        if (!loadIndex(*db, why, hit)) { if (error) *error = why; return false; }
        g_database = std::move(db);
        if (cacheHit) *cacheHit = hit;
        if (error) error->clear();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

void GetFamilyLoadStats(uint64& loads, uint64& microseconds) {
    loads = gFamilyLoadCount.load(std::memory_order_relaxed);
    microseconds = gFamilyLoadMicroseconds.load(std::memory_order_relaxed);
}

std::vector<std::string> IndexProblems() {
    const auto db = getDatabase();
    return db ? db->indexProblems : std::vector<std::string>{};
}

bool IsFamilyResident(uint32 family) {
    try {
        const auto db = getDatabase();
        return db && db->isFamilyResident(family);
    } catch (...) {
        return false;
    }
}

bool IsFamilyLoading(uint32 family) {
    try {
        const auto db = getDatabase();
        return db && db->isFamilyLoading(family);
    } catch (...) {
        return false;
    }
}

void PinFamily(uint32 family) {
    try {
        if (const auto db = getDatabase()) db->pinFamily(family);
    } catch (...) {
    }
}

void UnpinFamily(uint32 family) {
    try {
        if (const auto db = getDatabase()) db->unpinFamily(family);
    } catch (...) {
    }
}

size_t FamilyDecodedBytes(uint32 family) {
    try {
        const auto db = getDatabase();
        return db ? db->decodedBytes(family) : 0;
    } catch (...) {
        return 0;
    }
}

size_t ResidentFamilyBytes(bool pinnedOnly) {
    try {
        const auto db = getDatabase();
        return db ? db->residentBytes(pinnedOnly) : 0;
    } catch (...) {
        return 0;
    }
}

void ReleaseUnpinnedFamilies() noexcept {
    try {
        if (const auto db = getDatabase())
            db->releaseUnpinnedFamilies();
    } catch (...) {
    }
}

PakRepository GetPakRepository() {
    PakRepository repository;
    repository.m_Database = getDatabase();
    return repository;
}

const PakAssetRef* PakRepository::FindAsset(uint64 guid, uint32 assetType) const {
    return m_Database ? findRecord(*m_Database, guid, assetType) : nullptr;
}
const PakAssetRef* PakRepository::FindTextureByName(const std::string& cleanedName) const {
    return m_Database ? findTextureByName(*m_Database, cleanedName) : nullptr;
}
const PakAssetRef* PakRepository::FindTexture(const std::string& cleanedName) const {
    return m_Database ? findTextureRecord(*m_Database, cleanedName) : nullptr;
}
bool PakRepository::IsExtraPak(const PakAssetRef& asset) const {
    return m_Database && isExtraPak(*m_Database, asset.ownerPak);
}
std::vector<const PakAssetRef*> PakRepository::ListAssets(uint32 assetType) const {
    std::vector<const PakAssetRef*> result;
    if (m_Database)
        for (const auto& pair : m_Database->assets)
            if (pair.second.assetType == assetType) result.push_back(&pair.second);
    return result;
}
PakAssetReader PakRepository::ReadAsset(const PakAssetRef& asset, std::string& error) const {
    PakAssetReader reader;
    if (!m_Database || asset.ownerPak >= m_Database->paks.size()) { error = "asset pak index is invalid"; return reader; }
    auto family = m_Database->getFamily(asset.family, error);
    if (!family) return reader;
    const PakData* owner = findPakOwner(*family, asset.ownerPak);
    if (!owner) { error = "asset pak is unavailable"; return reader; }
    reader.m_Database = m_Database;
    reader.m_Family = std::move(family);
    reader.m_Owner = owner;
    reader.m_Asset = &asset;
    return reader;
}
bool PakAssetReader::ReadHeader(std::vector<byte>& out, std::string& error) const {
    if (!m_Owner) { error = "asset pak is unavailable"; return false; }
    const size_t size = m_Asset->assetType == PAK_ASSET_TXTR ? sizeof(TextureAssetHeaderV8_s) :
        m_Asset->assetType == PAK_ASSET_MATL ? sizeof(MaterialAssetHeaderV12_s) : sizeof(ShaderSetAssetHeaderV8_s);
    return ReadPageRange(m_Asset->headerPtr, size, out, error);
}
bool PakAssetReader::ReadPageRange(RPakPagePtr_s ptr, size_t count, std::vector<byte>& out, std::string& error) const {
    if (!m_Owner) { error = "asset pak is unavailable"; return false; }
    return readPageRange(*m_Family, *m_Owner, ptr, count, out, error);
}
bool PakAssetReader::ReadString(RPakPagePtr_s ptr, std::string& out) const {
    return m_Owner && readCString(*m_Family, *m_Owner, ptr, out);
}
bool PakAssetReader::ReadStarpakRange(size_t count, std::vector<byte>& out, std::string& filename,
                                     bool& unavailable, std::string& error) const {
    unavailable = false;
    if (!m_Owner) { error = "texture pak is unavailable"; return false; }
    if (m_Asset->packedStarpakOffset < 0) { error = "streamed mips have no starpak offset"; return false; }
    const uint32 starIndex = static_cast<uint32>(static_cast<uint64>(m_Asset->packedStarpakOffset) & 0xfffu);
    const uint64 starOffset = static_cast<uint64>(m_Asset->packedStarpakOffset) & ~uint64(0xfffu);
    if (starIndex >= m_Owner->starpaks.size()) { error = "starpak index is out of range"; return false; }
    const fs::path starPath = m_Database->pakDir / fs::u8path(m_Owner->starpaks[starIndex]).filename();
    filename = starPath.filename().u8string();
    if (starOffset > std::numeric_limits<uint64>::max() - count) { error = "streamed mip range overflow"; return false; }
    out.resize(count);
    return readAtExact(starPath, starOffset, out.data(), out.size(), error, &unavailable);
}

} // namespace rtech
