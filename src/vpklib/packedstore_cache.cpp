//===========================================================================//
//
// Purpose: On-disk cache of a packed store's index.
//
// File layout (little-endian, packed):
//   uint64 magic 'RVPKDXE1', uint32 version, uint32 archiveCount,
//   uint32 entryCount, uint64 indexedBytes, string rootKey
//   per archive: string fileName, uint64 size, int64 writeTime
//   per entry:   string path, uint32 archiveIndex, uint16 packFileIndex,
//                uint32 preloadSize, preload bytes, uint32 chunkCount,
//                per chunk: uint32 loadFlags, uint16 textureFlags,
//                           uint64 offset, uint64 compressedSize,
//                           uint64 uncompressedSize
//   uint64 FNV-1a 64 of everything before it
// A string is a uint32 length followed by its bytes.
//
//===========================================================================//
#include "core/stdafx.h"
#include "vpklib/packedstore_cache.h"

#include <fstream>
#include <system_error>

constexpr uint64 VPK_CACHE_MAGIC = 0x314558444B505652ULL;
// 2: entries without VPK_LOAD_FLAG_VISIBLE are not indexed. 3: trees whose
// chunk separator is the entry's archive index (Titanfall 2) are indexed.
constexpr uint32 VPK_CACHE_VERSION = 3;
constexpr size_t VPK_CACHE_MAX_BYTES = 256ULL * 1024 * 1024;
constexpr uint32 VPK_CACHE_MAX_ARCHIVES = 4096;
constexpr uint32 VPK_CACHE_MAX_ENTRIES = 1000000;
constexpr uint32 VPK_CACHE_MAX_STRING_BYTES = 1024 * 1024;
constexpr uint32 VPK_CACHE_MAX_PRELOAD_BYTES = 64 * 1024 * 1024;
constexpr uint32 VPK_CACHE_MAX_CHUNKS_PER_ENTRY = 65536;
constexpr size_t VPK_CACHE_RESERVE_BYTES_PER_ENTRY = 128;
constexpr DWORD VPK_CACHE_ENV_CHARS = 32768;
constexpr size_t VPK_CACHE_MAX_LEVEL_NAME = 96;

constexpr uint64 FNV1A64_OFFSET_BASIS = 14695981039346656037ULL;
constexpr uint64 FNV1A64_PRIME = 1099511628211ULL;

//-----------------------------------------------------------------------------
// Purpose: FNV-1a 64 of a byte range
//-----------------------------------------------------------------------------
static uint64 VPKCache_HashBytes(const void* const pData, const size_t nSize)
{
	const uint8* const pBytes = static_cast<const uint8*>(pData);
	uint64 nHash = FNV1A64_OFFSET_BASIS;

	for (size_t i = 0; i < nSize; ++i)
	{
		nHash ^= pBytes[i];
		nHash *= FNV1A64_PRIME;
	}

	return nHash;
}

template <typename T>
static void VPKCache_AppendValue(vector<uint8>& vecOutput, const T& value)
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&value);
	vecOutput.insert(vecOutput.end(), pBytes, pBytes + sizeof(value));
}

static void VPKCache_AppendString(vector<uint8>& vecOutput, const string& svValue)
{
	VPKCache_AppendValue(vecOutput, static_cast<uint32>(svValue.size()));
	vecOutput.insert(vecOutput.end(), svValue.begin(), svValue.end());
}

template <typename T>
static bool VPKCache_ReadValue(const uint8*& pCursor, const uint8* const pEnd, T& value)
{
	if (pCursor > pEnd || static_cast<size_t>(pEnd - pCursor) < sizeof(value))
		return false;

	memcpy(&value, pCursor, sizeof(value));
	pCursor += sizeof(value);
	return true;
}

static bool VPKCache_ReadString(const uint8*& pCursor, const uint8* const pEnd, string& svValue)
{
	uint32 nSize = 0;

	if (!VPKCache_ReadValue(pCursor, pEnd, nSize) || nSize > VPK_CACHE_MAX_STRING_BYTES
		|| pCursor > pEnd || static_cast<size_t>(pEnd - pCursor) < nSize)
	{
		return false;
	}

	svValue.assign(reinterpret_cast<const char*>(pCursor), nSize);
	pCursor += nSize;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: gets the directory the cache files live in
//-----------------------------------------------------------------------------
static std::filesystem::path VPKCache_GetBaseDirectory()
{
	wstring svBuffer(VPK_CACHE_ENV_CHARS, L'\0');

	const DWORD nOverrideLen = GetEnvironmentVariableW(VPK_CACHE_DIR_ENV, svBuffer.data(), VPK_CACHE_ENV_CHARS);
	if (nOverrideLen > 0 && nOverrideLen < VPK_CACHE_ENV_CHARS)
		return std::filesystem::path(svBuffer.c_str());

	const DWORD nLocalLen = GetEnvironmentVariableW(L"LOCALAPPDATA", svBuffer.data(), VPK_CACHE_ENV_CHARS);
	if (nLocalLen > 0 && nLocalLen < VPK_CACHE_ENV_CHARS)
		return std::filesystem::path(svBuffer.c_str()) / "R1Delta" / "cache";

	std::error_code error;
	const std::filesystem::path temporary = std::filesystem::temp_directory_path(error);
	return error ? std::filesystem::path(".") : temporary / "R1Delta" / "cache";
}

static bool VPKCache_ReadFile(const std::filesystem::path& path, vector<uint8>& vecBytes)
{
	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(path, error);

	// The smallest valid file is larger than its magic and trailing hash.
	if (error || nSize < sizeof(uint64) * 2 || nSize > VPK_CACHE_MAX_BYTES)
		return false;

	ifstream stream(path, std::ios::binary);
	if (!stream)
		return false;

	vecBytes.resize(static_cast<size_t>(nSize));
	stream.read(reinterpret_cast<char*>(vecBytes.data()), static_cast<std::streamsize>(vecBytes.size()));
	return stream.good();
}

//-----------------------------------------------------------------------------
// Purpose: writes to a temporary file and renames it over the target, so a
//          reader never sees a partial cache
//-----------------------------------------------------------------------------
static bool VPKCache_WriteFileAtomically(const std::filesystem::path& path, const vector<uint8>& vecBytes)
{
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	if (error)
		return false;

	std::filesystem::path temporary = path;
	temporary += ".tmp." + std::to_string(GetCurrentProcessId());
	{
		ofstream stream(temporary, std::ios::binary | std::ios::trunc);
		if (!stream)
			return false;

		stream.write(reinterpret_cast<const char*>(vecBytes.data()), static_cast<std::streamsize>(vecBytes.size()));
		stream.flush();

		if (!stream.good())
		{
			stream.close();
			std::filesystem::remove(temporary, error);
			return false;
		}
	}

	if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		return true;

	std::filesystem::remove(temporary, error);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: gets the size and write time of a directory file
//-----------------------------------------------------------------------------
bool VPKCache_GetArchiveStamp(const std::filesystem::path& dirFile, VPKArchiveStamp_t& stamp)
{
	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(dirFile, error);
	if (error)
		return false;

	const std::filesystem::file_time_type writeTime = std::filesystem::last_write_time(dirFile, error);
	if (error)
		return false;

	stamp.m_Path = dirFile;
	stamp.m_nSize = nSize;
	stamp.m_nWriteTime = static_cast<int64>(writeTime.time_since_epoch().count());
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: gets the cache identity of a 'vpk' directory
//-----------------------------------------------------------------------------
string VPKCache_GetRootKey(const std::filesystem::path& vpkDir)
{
	std::error_code error;
	std::filesystem::path resolved = std::filesystem::weakly_canonical(vpkDir, error);

	if (error)
	{
		error.clear();
		resolved = std::filesystem::absolute(vpkDir, error);

		if (error)
			resolved = vpkDir;
	}

	string svKey = resolved.lexically_normal().generic_string();
	for (char& c : svKey)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svKey;
}

//-----------------------------------------------------------------------------
// Purpose: gets the cache file of a root key
//-----------------------------------------------------------------------------
std::filesystem::path VPKCache_GetPath(const string& svRootKey)
{
	char szName[64];
	snprintf(szName, sizeof(szName), "r1o_vpk_index_v%u_%016llx.bin", VPK_CACHE_VERSION,
		static_cast<unsigned long long>(VPKCache_HashBytes(svRootKey.data(), svRootKey.size())));

	return VPKCache_GetBaseDirectory() / szName;
}

//-----------------------------------------------------------------------------
// Purpose: gets the file the level-load chunk list of a level is kept in
//          (vpklib/packedstore_prefetch.h). Characters other than letters,
//          digits, '_' and '-' in the level name become '_'.
//-----------------------------------------------------------------------------
std::filesystem::path VPKCache_GetLoadListPath(const string& svRootKey, const char* pszLevel)
{
	string svLevel;
	for (const char* p = pszLevel; *p && svLevel.size() < VPK_CACHE_MAX_LEVEL_NAME; ++p)
	{
		const unsigned char c = static_cast<unsigned char>(*p);
		svLevel.push_back(isalnum(c) || c == '_' || c == '-' ? static_cast<char>(tolower(c)) : '_');
	}

	char szName[64];
	snprintf(szName, sizeof(szName), "r1o_vpk_loadlist_%016llx_",
		static_cast<unsigned long long>(VPKCache_HashBytes(svRootKey.data(), svRootKey.size())));

	return VPKCache_GetBaseDirectory() / (szName + svLevel + ".bin");
}

//-----------------------------------------------------------------------------
// Purpose: loads a cached index
//-----------------------------------------------------------------------------
bool VPKCache_Load(const std::filesystem::path& cachePath, const string& svRootKey,
	const vector<VPKArchiveStamp_t>& vecArchives, VPKEntryMap_t& entries)
{
	vector<uint8> vecBytes;
	if (!VPKCache_ReadFile(cachePath, vecBytes))
		return false;

	uint64 nStoredHash = 0;
	memcpy(&nStoredHash, vecBytes.data() + vecBytes.size() - sizeof(nStoredHash), sizeof(nStoredHash));

	const size_t nPayloadSize = vecBytes.size() - sizeof(nStoredHash);
	if (VPKCache_HashBytes(vecBytes.data(), nPayloadSize) != nStoredHash)
		return false;

	const uint8* pCursor = vecBytes.data();
	const uint8* const pEnd = vecBytes.data() + nPayloadSize;

	uint64 nMagic = 0;
	uint32 nVersion = 0;
	uint32 nArchiveCount = 0;
	uint32 nEntryCount = 0;
	uint64 nIndexedBytes = 0;
	string svStoredRoot;

	if (!VPKCache_ReadValue(pCursor, pEnd, nMagic)
		|| !VPKCache_ReadValue(pCursor, pEnd, nVersion)
		|| !VPKCache_ReadValue(pCursor, pEnd, nArchiveCount)
		|| !VPKCache_ReadValue(pCursor, pEnd, nEntryCount)
		|| !VPKCache_ReadValue(pCursor, pEnd, nIndexedBytes)
		|| !VPKCache_ReadString(pCursor, pEnd, svStoredRoot)
		|| nMagic != VPK_CACHE_MAGIC
		|| nVersion != VPK_CACHE_VERSION
		|| nArchiveCount != vecArchives.size()
		|| nArchiveCount > VPK_CACHE_MAX_ARCHIVES
		|| nEntryCount > VPK_CACHE_MAX_ENTRIES
		|| svStoredRoot != svRootKey)
	{
		return false;
	}

	uint64 nExpectedIndexedBytes = 0;
	for (uint32 i = 0; i < nArchiveCount; ++i)
	{
		string svName;
		uint64 nSize = 0;
		int64 nWriteTime = 0;

		if (!VPKCache_ReadString(pCursor, pEnd, svName)
			|| !VPKCache_ReadValue(pCursor, pEnd, nSize)
			|| !VPKCache_ReadValue(pCursor, pEnd, nWriteTime)
			|| svName != vecArchives[i].m_Path.filename().string()
			|| nSize != vecArchives[i].m_nSize
			|| nWriteTime != vecArchives[i].m_nWriteTime)
		{
			return false;
		}

		nExpectedIndexedBytes += nSize;
	}

	if (nExpectedIndexedBytes != nIndexedBytes)
		return false;

	VPKEntryMap_t loaded;
	loaded.reserve(nEntryCount);

	for (uint32 i = 0; i < nEntryCount; ++i)
	{
		string svPath;
		VPKEntryBlock_t entry;
		uint32 nPreloadSize = 0;
		uint32 nChunkCount = 0;

		if (!VPKCache_ReadString(pCursor, pEnd, svPath)
			|| !VPKCache_ReadValue(pCursor, pEnd, entry.m_nArchiveIndex)
			|| !VPKCache_ReadValue(pCursor, pEnd, entry.m_nPackFileIndex)
			|| !VPKCache_ReadValue(pCursor, pEnd, nPreloadSize)
			|| nPreloadSize > VPK_CACHE_MAX_PRELOAD_BYTES
			|| pCursor > pEnd || static_cast<size_t>(pEnd - pCursor) < nPreloadSize)
		{
			return false;
		}

		if (svPath.empty() || entry.m_nArchiveIndex >= nArchiveCount || loaded.find(svPath) != loaded.end())
			return false;

		entry.m_Preload.assign(pCursor, pCursor + nPreloadSize);
		pCursor += nPreloadSize;

		if (!VPKCache_ReadValue(pCursor, pEnd, nChunkCount) || nChunkCount > VPK_CACHE_MAX_CHUNKS_PER_ENTRY)
			return false;

		entry.m_Chunks.reserve(nChunkCount);
		for (uint32 j = 0; j < nChunkCount; ++j)
		{
			VPKChunkDescriptor_t chunk;

			if (!VPKCache_ReadValue(pCursor, pEnd, chunk.m_nLoadFlags)
				|| !VPKCache_ReadValue(pCursor, pEnd, chunk.m_nTextureFlags)
				|| !VPKCache_ReadValue(pCursor, pEnd, chunk.m_nPackFileOffset)
				|| !VPKCache_ReadValue(pCursor, pEnd, chunk.m_nCompressedSize)
				|| !VPKCache_ReadValue(pCursor, pEnd, chunk.m_nUncompressedSize)
				|| chunk.m_nPackFileOffset > UINT64_MAX - chunk.m_nCompressedSize)
			{
				return false;
			}

			entry.m_Chunks.push_back(chunk);
		}

		loaded.emplace(std::move(svPath), std::move(entry));
	}

	if (pCursor != pEnd)
		return false;

	entries = std::move(loaded);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: stores an index
//-----------------------------------------------------------------------------
bool VPKCache_Store(const std::filesystem::path& cachePath, const string& svRootKey,
	const vector<VPKArchiveStamp_t>& vecArchives, const VPKEntryMap_t& entries)
{
	if (svRootKey.size() > VPK_CACHE_MAX_STRING_BYTES
		|| vecArchives.size() > VPK_CACHE_MAX_ARCHIVES
		|| entries.size() > VPK_CACHE_MAX_ENTRIES)
	{
		return false;
	}

	uint64 nIndexedBytes = 0;
	for (const VPKArchiveStamp_t& archive : vecArchives)
		nIndexedBytes += archive.m_nSize;

	vector<uint8> vecBytes;
	vecBytes.reserve(Min<size_t>(VPK_CACHE_MAX_BYTES, entries.size() * VPK_CACHE_RESERVE_BYTES_PER_ENTRY));

	VPKCache_AppendValue(vecBytes, VPK_CACHE_MAGIC);
	VPKCache_AppendValue(vecBytes, VPK_CACHE_VERSION);
	VPKCache_AppendValue(vecBytes, static_cast<uint32>(vecArchives.size()));
	VPKCache_AppendValue(vecBytes, static_cast<uint32>(entries.size()));
	VPKCache_AppendValue(vecBytes, nIndexedBytes);
	VPKCache_AppendString(vecBytes, svRootKey);

	for (const VPKArchiveStamp_t& archive : vecArchives)
	{
		const string svName = archive.m_Path.filename().string();
		if (svName.size() > VPK_CACHE_MAX_STRING_BYTES)
			return false;

		VPKCache_AppendString(vecBytes, svName);
		VPKCache_AppendValue(vecBytes, archive.m_nSize);
		VPKCache_AppendValue(vecBytes, archive.m_nWriteTime);
	}

	for (const auto& [svPath, entry] : entries)
	{
		if (svPath.empty() || svPath.size() > VPK_CACHE_MAX_STRING_BYTES
			|| entry.m_nArchiveIndex >= vecArchives.size()
			|| entry.m_Preload.size() > VPK_CACHE_MAX_PRELOAD_BYTES
			|| entry.m_Chunks.size() > VPK_CACHE_MAX_CHUNKS_PER_ENTRY)
		{
			return false;
		}

		VPKCache_AppendString(vecBytes, svPath);
		VPKCache_AppendValue(vecBytes, entry.m_nArchiveIndex);
		VPKCache_AppendValue(vecBytes, entry.m_nPackFileIndex);
		VPKCache_AppendValue(vecBytes, static_cast<uint32>(entry.m_Preload.size()));
		vecBytes.insert(vecBytes.end(), entry.m_Preload.begin(), entry.m_Preload.end());
		VPKCache_AppendValue(vecBytes, static_cast<uint32>(entry.m_Chunks.size()));

		for (const VPKChunkDescriptor_t& chunk : entry.m_Chunks)
		{
			VPKCache_AppendValue(vecBytes, chunk.m_nLoadFlags);
			VPKCache_AppendValue(vecBytes, chunk.m_nTextureFlags);
			VPKCache_AppendValue(vecBytes, chunk.m_nPackFileOffset);
			VPKCache_AppendValue(vecBytes, chunk.m_nCompressedSize);
			VPKCache_AppendValue(vecBytes, chunk.m_nUncompressedSize);
		}

		if (vecBytes.size() > VPK_CACHE_MAX_BYTES - sizeof(uint64))
			return false;
	}

	VPKCache_AppendValue(vecBytes, VPKCache_HashBytes(vecBytes.data(), vecBytes.size()));
	return VPKCache_WriteFileAtomically(cachePath, vecBytes);
}
