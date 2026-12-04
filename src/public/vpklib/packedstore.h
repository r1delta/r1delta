//===========================================================================//
//
// Purpose: Reader for Respawn VPK archives ('*pak000_dir.vpk' directory files
//          and the pack files they index). Independent of the game.
//
//===========================================================================//
#ifndef PACKEDSTORE_H
#define PACKEDSTORE_H

#include "tier0/platform.h"
#include "filesystem/filebytes.h"
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

constexpr uint32 VPK_HEADER_MARKER = 0x55AA1234;
constexpr uint16 VPK_MAJOR_VERSION = 2;
constexpr uint16 VPK_MINOR_VERSION = 3;

// Dictionary size (log2) of every LZHAM chunk.
constexpr unsigned int VPK_DICT_SIZE = 20;

// Value that follows each chunk descriptor of an entry in the directory tree.
constexpr uint16 PACKFILEINDEX_SEP = 0x0;
constexpr uint16 PACKFILEINDEX_END = 0xffff;

// Pack file index that names the R1Delta content pack next to the directory
// files ('client_mp_delta_common.bsp.pak000_000.vpk', or 'server_...' for a
// directory file whose name contains 'server_').
constexpr uint16 VPK_DELTA_PACK_INDEX = 0x1337;

// First 8 bytes ('PAM__1DR') of a chunk that holds one ZSTD frame instead of
// an LZHAM stream.
constexpr uint64 VPK_ZSTD_CHUNK_MARKER = 0x5244315F5F4D4150ULL;

// Chunk load flags. R1's reader (filesystem_stdio.dll 2015, record builder
// 0x6EDF0, lookup 0x6A2D0) only acts on VPK_LOAD_FLAG_VISIBLE of an entry's
// first chunk: an entry without it is not found. The SDK does not index such
// an entry, so a later archive serves the path. docs/re/foliage_sky.md.
constexpr uint32 VPK_LOAD_FLAG_VISIBLE = 0x100;
// Set in the client trees of mp_mia and mp_nest2, whose encoding inverts
// VPK_LOAD_FLAG_VISIBLE; the original R1Delta normalizes those trees before
// R1 reads them (vpk_directory_repair.cpp), and the reader applies the same rule.
constexpr uint32 VPK_LOAD_FLAG_LEGACY_CLASS = 0x400;
// Load flags of the inactive studio model records in those two trees, which
// the same normalization makes visible.
constexpr uint32 VPK_LOAD_FLAGS_INACTIVE_MODEL = 0x001;

// Longest normalized entry path the reader looks up.
constexpr size_t VPK_MAX_ENTRY_PATH = 512;

//-----------------------------------------------------------------------------
// One contiguous run of an entry inside a pack file.
//-----------------------------------------------------------------------------
struct VPKChunkDescriptor_t
{
	uint32 m_nLoadFlags = 0;
	uint16 m_nTextureFlags = 0;
	uint64 m_nPackFileOffset = 0;
	uint64 m_nCompressedSize = 0;
	uint64 m_nUncompressedSize = 0;
};

//-----------------------------------------------------------------------------
// One file of the store.
//-----------------------------------------------------------------------------
struct VPKEntryBlock_t
{
	uint32 m_nArchiveIndex = 0;  // Index into the store's archive list.
	uint16 m_nPackFileIndex = 0; // Applies to every chunk of the entry.
	std::vector<uint8> m_Preload; // Leading bytes stored in the directory file.
	std::vector<VPKChunkDescriptor_t> m_Chunks;
};

//-----------------------------------------------------------------------------
// An entry as read from a directory file.
//-----------------------------------------------------------------------------
struct VPKParsedEntry_t
{
	std::string m_Path; // Normalized, see 'VPK_NormalizePath'.
	uint32 m_nFileCRC = 0;
	VPKEntryBlock_t m_Entry;
};

//-----------------------------------------------------------------------------
// Identity of a directory file; a changed stamp invalidates the index cache.
//-----------------------------------------------------------------------------
struct VPKArchiveStamp_t
{
	std::filesystem::path m_Path;
	uint64 m_nSize = 0;
	int64 m_nWriteTime = 0;
};

//-----------------------------------------------------------------------------
// Which directory files of a 'vpk' directory make up the store.
//-----------------------------------------------------------------------------
enum class EPackedStoreTargets
{
	// Names that contain 'server_'; every directory file when none does.
	STORE_TARGET_SERVER,
	// Names that do not contain 'server_'.
	STORE_TARGET_CLIENT,
};

//-----------------------------------------------------------------------------
// Result of building the index of a 'vpk' directory.
//-----------------------------------------------------------------------------
struct VPKIndexStats_t
{
	size_t m_nArchiveCount = 0;
	size_t m_nEntryCount = 0;
	uint64 m_nIndexedBytes = 0; // Sum of the directory file sizes.
	uint64 m_nElapsedMs = 0;
	bool m_bFromCache = false;
	bool m_bCacheStored = false;
	std::filesystem::path m_CachePath;
};

struct VPKStringHash_t
{
	using is_transparent = void;
	size_t operator()(const std::string_view svKey) const noexcept { return std::hash<std::string_view>{}(svKey); }
	size_t operator()(const std::string& svKey) const noexcept { return std::hash<std::string_view>{}(svKey); }
};

typedef std::unordered_map<std::string, VPKEntryBlock_t, VPKStringHash_t, std::equal_to<>> VPKEntryMap_t;

// Lowercases, converts '\' to '/', drops leading and repeated separators and
// resolves '.' and '..' segments. Returns the length written, or 0 when the
// path is empty or does not fit ('nBufSize' includes the terminator).
size_t VPK_NormalizePath(const char* pszPath, char* pszBuf, size_t nBufSize);

// Reads every visible entry of a directory file (see VPK_LOAD_FLAG_VISIBLE).
// False when the file is not a valid directory tree; 'vecEntries' then holds
// no entries of this file. With 'pSkip', entries already present in that map
// are validated and dropped.
bool VPK_ParseDirectoryFile(const std::filesystem::path& dirFile, uint32 nArchiveIndex,
	std::vector<VPKParsedEntry_t>& vecEntries, const VPKEntryMap_t* pSkip = nullptr);

// Case-insensitive match with '*' (any run) and '?' (any one character).
bool VPK_WildcardMatch(std::string_view svPattern, std::string_view svName);

// A path in the system code page, the encoding the game's narrow file APIs
// use. Characters it cannot represent become '?'; never throws, unlike
// 'std::filesystem::path::string'.
std::string VPK_PathToString(const std::filesystem::path& path);

//-----------------------------------------------------------------------------
// An indexed set of VPK archives.
//-----------------------------------------------------------------------------
class CPackedStore : public std::enable_shared_from_this<CPackedStore>
{
public:
	CPackedStore() = default;
	~CPackedStore();

	CPackedStore(const CPackedStore&) = delete;
	CPackedStore& operator=(const CPackedStore&) = delete;

	// Indexes one target's unprefixed, selected-language and English directory
	// files in 'vpkDir'. Earlier archives win duplicate paths: selected language,
	// English fallback, unprefixed; then server, common and filename order.
	// Language names are case-insensitive. The on-disk index cache is separate
	// for each target and language. Null when 'vpkDir' cannot be listed.
	static std::shared_ptr<CPackedStore> CreateFromDirectory(const std::filesystem::path& vpkDir,
		EPackedStoreTargets target, std::string_view svLanguage, VPKIndexStats_t* pStats = nullptr);

	// Indexes a single directory file. 'deltaPackDir' is where the delta pack
	// is looked up for entries that reference it; empty means the directory of
	// 'dirFile'. Null when the file is not a valid directory tree.
	static std::shared_ptr<CPackedStore> CreateFromArchive(const std::filesystem::path& dirFile,
		const std::filesystem::path& deltaPackDir = std::filesystem::path());

	const VPKEntryBlock_t* FindEntry(const char* pszPath) const;
	bool GetFileSize(const char* pszPath, uint64& nSize) const;
	inline bool HasFile(const char* pszPath) const { return FindEntry(pszPath) != nullptr; }

	// Appends the names (without directory) of the files in 'pszDirectory'
	// that match 'pszPattern', and when 'pvecDirs' is given the names of its
	// matching subdirectories. Names are lowercase.
	void FindFiles(const char* pszDirectory, const char* pszPattern,
		std::vector<std::string>& vecFiles, std::vector<std::string>* pvecDirs = nullptr) const;

	inline size_t GetEntryCount() const { return m_Entries.size(); }
	inline const std::vector<VPKArchiveStamp_t>& GetArchives() const { return m_Archives; }
	inline const VPKEntryMap_t& GetEntries() const { return m_Entries; }

	// Total size of an entry; false when it exceeds what a file handle reports.
	static bool GetEntrySize(const VPKEntryBlock_t& entry, uint64& nSize);

	// Reads 'nSize' raw bytes of the entry's pack file at 'nOffset'.
	bool ReadPackBytes(const VPKEntryBlock_t& entry, uint64 nOffset, uint8* pOutput, size_t nSize) const;

	// Decodes one whole chunk into 'pOutput', which holds the chunk's
	// uncompressed size. 'vecScratch' receives the compressed bytes. A chunk
	// a level-load prefetch worker already decoded is copied from its result
	// (vpklib/packedstore_prefetch.h).
	bool ReadChunk(const VPKEntryBlock_t& entry, const VPKChunkDescriptor_t& chunk,
		uint8* pOutput, std::vector<uint8>& vecScratch) const;

	// ReadChunk without the prefetch: reads and decodes. Safe to call from
	// several threads at once.
	bool DecodeChunk(const VPKEntryBlock_t& entry, const VPKChunkDescriptor_t& chunk,
		uint8* pOutput, std::vector<uint8>& vecScratch) const;

	// Path of the pack file an entry's chunks live in.
	bool GetPackFilePath(const VPKEntryBlock_t& entry, std::filesystem::path& packFile) const;

	// Opens every pack file the indexed entries' chunks live in. A pack file
	// that is listed but cannot be opened is fatal (names the file).
	void VerifyPackFiles() const;

private:
	struct DirListing_t
	{
		std::vector<std::string> m_Files;
		std::vector<std::string> m_Dirs;
	};

	void* GetPackHandle(const VPKEntryBlock_t& entry) const;
	void AddParsedEntries(std::vector<VPKParsedEntry_t>& vecEntries);
	void ParseArchiveBatch(const size_t nBegin, const size_t nEnd);
	void BuildListings() const;

	std::vector<VPKArchiveStamp_t> m_Archives;
	std::filesystem::path m_DeltaPackDir;
	VPKEntryMap_t m_Entries;

	// Pack files stay open for the lifetime of the store; reads are positional.
	mutable std::shared_mutex m_PackHandlesMutex;
	mutable std::unordered_map<uint64, void*> m_PackHandles;

	mutable std::once_flag m_ListingsOnce;
	mutable std::unordered_map<std::string, DirListing_t, VPKStringHash_t, std::equal_to<>> m_Listings;
};

//-----------------------------------------------------------------------------
// An open entry. Chunks are decoded when a read reaches them, and only a
// window around the read position is kept, so a reader that only needs a
// header never pays for the rest of the file. Not safe for concurrent use.
//-----------------------------------------------------------------------------
class CPackedStoreFile
{
public:
	// Null when the store has no such entry.
	static std::unique_ptr<CPackedStoreFile> Open(const std::shared_ptr<const CPackedStore>& pStore, const char* pszPath);

	// Reads one complete entry into immutable shared bytes. Null for a
	// missing store/entry or a short read; empty files retain a valid buffer.
	static FileBytes_t ReadAll(const std::shared_ptr<const CPackedStore>& pStore, std::string_view svPath);

	// Returns the bytes copied. A decode or I/O error ends the read short and
	// marks the file as failed.
	int64 Read(void* pOutput, int64 nBytes);

	// 'nOrigin' is SEEK_SET, SEEK_CUR or SEEK_END; any other value leaves the
	// position unchanged. Positions below zero clamp to zero.
	void Seek(int64 nOffset, int nOrigin);

	// Reads up to and including the next newline. Null at the end of the file.
	char* ReadLine(char* pszOutput, int nMaxChars);

	inline uint64 Tell() const { return m_nPosition; }
	inline uint64 Size() const { return m_nSize; }
	inline bool IsOk() const { return !m_bFailed; }
	inline bool EndOfFile() const { return m_nPosition >= m_nSize; }

private:
	CPackedStoreFile() = default;

	bool CopyBytes(uint8* pOutput, size_t nCount);
	bool FindChunk(const uint64 nPosition, size_t& nChunk, uint64& nChunkStart) const;

	std::shared_ptr<const CPackedStore> m_pStore;
	const VPKEntryBlock_t* m_pEntry = nullptr;
	uint64 m_nSize = 0;
	uint64 m_nPosition = 0;

	// Decoded bytes [m_nWindowStart, m_nWindowStart + m_Window.size()).
	std::vector<uint8> m_Window;
	uint64 m_nWindowStart = 0;
	std::vector<uint8> m_Scratch;

	// Chunk that held the last read, where the next lookup starts.
	mutable size_t m_nLastChunk = 0;
	mutable uint64 m_nLastChunkStart = 0;

	bool m_bFailed = false;
};

#endif // PACKEDSTORE_H
