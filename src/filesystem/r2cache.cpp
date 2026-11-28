//===========================================================================//
//
// Purpose: Disk cache of converted Titanfall 2 assets: converted BSPs,
//          materials, textures and models survive the session, so the second
//          load of a map converts nothing.
//
// Configuration (environment, as the original's R2PORT_* switches):
//   R2PORT_CACHE=0               memory only, nothing is written
//   R2PORT_CACHE_DIR=<dir>       cache root (default '<r1delta>\r2port\cache')
//   R2PORT_CACHE_MAX_MB=<n>      size cap, least recently used files go first
//                                (default 4096)
//   R2PORT_CACHE_MIN_FREE_MB=<n> no write leaves the disk with less free space
//                                (default 4096)
//   R2PORT_PATCH_DIR=<dir>       physics / AI graph packages (default
//                                '<r1delta>\r2port\patches')
//
// Every file is a checksummed zstd container ('R2CZ'), so a truncated or
// damaged file is rejected and converted again instead of served.
//
// Origin: R1Delta engine/filesystem/r2_cache_store.h.
//
//===========================================================================//
#include "core/stdafx.h"
#include "launcher/launcher.h"
#include "filesystem/r2cache.h"
#include "vpklib/packedstore.h"
#include "zstd/zstd.h"

#include <algorithm>
#include <fstream>

constexpr char R2CACHE_MAGIC[4] = { 'R', '2', 'C', 'Z' };
constexpr uint32 R2CACHE_VERSION = 1;
constexpr uint64 R2CACHE_MAX_RAW_SIZE = 1ull << 31;
// zstd level 3 up to 4 MiB, level 1 beyond: a first load stores hundreds of
// MiB of textures while the rest of the map is still being converted.
constexpr size_t R2CACHE_FAST_LEVEL_SIZE = 4u << 20;
constexpr int R2CACHE_LEVEL_SMALL = 3;
constexpr int R2CACHE_LEVEL_LARGE = 1;
constexpr uint64 R2CACHE_DEFAULT_MAX_MB = 4096;
constexpr uint64 R2CACHE_DEFAULT_MIN_FREE_MB = 4096;
// A hit refreshes the file time for the LRU eviction at most once a day.
constexpr uint64 R2CACHE_TOUCH_AGE_100NS = 24ull * 3600ull * 10000000ull;
// Writes stop for the session after this many failures in a row.
constexpr unsigned int R2CACHE_MAX_WRITE_FAILURES = 8;

#pragma pack(push, 1)
struct R2CacheHeader_t
{
	char m_Magic[4];
	uint32 m_nVersion;
	uint64 m_nRawSize;
};
#pragma pack(pop)
static_assert(sizeof(R2CacheHeader_t) == 16);

static std::once_flag s_RootOnce;
static std::filesystem::path s_Root;
static std::filesystem::path s_PatchDir;
static uint64 s_nCapBytes = R2CACHE_DEFAULT_MAX_MB << 20;
static uint64 s_nMinFreeBytes = R2CACHE_DEFAULT_MIN_FREE_MB << 20;

static std::atomic<uint64> s_nUsedBytes{ 0 };   // on disk below the root (maintenance count plus writes)
static std::atomic<uint64> s_nWrittenBytes{ 0 }; // written by this process
static std::atomic<unsigned int> s_nWriteFailures{ 0 };
static std::atomic<bool> s_bWritesStopped{ false };
static std::atomic<bool> s_bCapLogged{ false };

static uint64 R2Cache_EnvMegabytes(const char* pszName, const uint64 nDefault)
{
	char szValue[32] = {};
	const DWORD nLength = GetEnvironmentVariableA(pszName, szValue, sizeof(szValue));
	if (!nLength || nLength >= sizeof(szValue))
		return nDefault;

	char* pszEnd = nullptr;
	const unsigned long long nValue = strtoull(szValue, &pszEnd, 10);
	return pszEnd && *pszEnd == '\0' ? nValue : nDefault;
}

static std::filesystem::path R2Cache_EnvPath(const char* pszName)
{
	wchar_t szValue[MAX_PATH] = {};
	const DWORD nLength = GetEnvironmentVariableW(std::wstring(pszName, pszName + strlen(pszName)).c_str(), szValue, MAX_PATH);
	return nLength && nLength < MAX_PATH ? std::filesystem::path(szValue) : std::filesystem::path();
}

static uint64 R2Cache_FileTime(const FILETIME& time)
{
	return (static_cast<uint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

//-----------------------------------------------------------------------------
// Purpose: deletes temporary files left by an earlier process and the least
//          recently written files over the cap; counts what stays
//-----------------------------------------------------------------------------
static void R2Cache_Maintain(const std::filesystem::path root)
{
	struct CacheFile_t
	{
		std::filesystem::path m_Path;
		uint64 m_nSize;
		uint64 m_nTime;
	};

	std::vector<CacheFile_t> vecFiles;
	uint64 nTotal = 0;
	uint64 nRemoved = 0;
	std::error_code error;

	for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error))
	{
		std::error_code fileError;
		if (!it->is_regular_file(fileError))
			continue;

		const std::wstring svName = it->path().filename().wstring();
		if (svName.find(L".tmp") != std::wstring::npos)
		{
			std::filesystem::remove(it->path(), fileError);
			continue;
		}

		WIN32_FILE_ATTRIBUTE_DATA data;
		if (!GetFileAttributesExW(it->path().c_str(), GetFileExInfoStandard, &data))
			continue;

		const uint64 nSize = (static_cast<uint64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
		vecFiles.push_back({ it->path(), nSize, R2Cache_FileTime(data.ftLastWriteTime) });
		nTotal += nSize;
	}

	if (nTotal > s_nCapBytes)
	{
		std::sort(vecFiles.begin(), vecFiles.end(), [](const CacheFile_t& a, const CacheFile_t& b) { return a.m_nTime < b.m_nTime; });
		for (const CacheFile_t& file : vecFiles)
		{
			if (nTotal <= s_nCapBytes)
				break;
			std::error_code removeError;
			if (std::filesystem::remove(file.m_Path, removeError))
			{
				nTotal -= file.m_nSize;
				nRemoved += file.m_nSize;
			}
		}
	}

	s_nUsedBytes.fetch_add(nTotal, std::memory_order_relaxed);
	Msg(eDLL_T::FS, "R2 cache '%s' holds %llu MiB (cap %llu MiB, evicted %llu MiB)\n", VPK_PathToString(root).c_str(),
		static_cast<unsigned long long>(nTotal >> 20), static_cast<unsigned long long>(s_nCapBytes >> 20),
		static_cast<unsigned long long>(nRemoved >> 20));
}

static void R2Cache_Init()
{
	std::call_once(s_RootOnce, []()
	{
		const std::filesystem::path modDir(Launcher_GetModDir());

		s_PatchDir = R2Cache_EnvPath("R2PORT_PATCH_DIR");
		if (s_PatchDir.empty())
			s_PatchDir = modDir / "r2port" / "patches";

		char szCache[8] = {};
		if (GetEnvironmentVariableA("R2PORT_CACHE", szCache, sizeof(szCache)) && szCache[0] == '0')
		{
			Msg(eDLL_T::FS, "R2 disk cache off (R2PORT_CACHE=0)\n");
			return;
		}

		s_Root = R2Cache_EnvPath("R2PORT_CACHE_DIR");
		if (s_Root.empty())
			s_Root = modDir / "r2port" / "cache";

		s_nCapBytes = R2Cache_EnvMegabytes("R2PORT_CACHE_MAX_MB", R2CACHE_DEFAULT_MAX_MB) << 20;
		s_nMinFreeBytes = R2Cache_EnvMegabytes("R2PORT_CACHE_MIN_FREE_MB", R2CACHE_DEFAULT_MIN_FREE_MB) << 20;

		std::error_code error;
		std::filesystem::create_directories(s_Root, error);
		if (error)
		{
			Warning(eDLL_T::FS, "R2 cache: cannot create the cache directory '%s' (%s); converted files stay in memory\n",
				VPK_PathToString(s_Root).c_str(), error.message().c_str());
			s_Root.clear();
			return;
		}

		std::thread(R2Cache_Maintain, s_Root).detach();
	});
}

const std::filesystem::path& R2Cache_GetRoot()
{
	R2Cache_Init();
	return s_Root;
}

const std::filesystem::path& R2Cache_GetPatchDir()
{
	R2Cache_Init();
	return s_PatchDir;
}

bool R2Cache_Load(const std::filesystem::path& file, std::vector<uint8>& vecOut)
{
	vecOut.clear();
	if (file.empty())
		return false;

	std::vector<uint8> vecFile;
	{
		std::ifstream input(file, std::ios::binary | std::ios::ate);
		if (!input)
			return false;

		const std::streamoff nSize = input.tellg();
		if (nSize < static_cast<std::streamoff>(sizeof(R2CacheHeader_t)))
			return false;

		vecFile.resize(static_cast<size_t>(nSize));
		input.seekg(0);
		if (!input.read(reinterpret_cast<char*>(vecFile.data()), nSize))
			return false;
	}

	R2CacheHeader_t header;
	memcpy(&header, vecFile.data(), sizeof(header));

	bool bValid = memcmp(header.m_Magic, R2CACHE_MAGIC, sizeof(R2CACHE_MAGIC)) == 0 && header.m_nVersion == R2CACHE_VERSION
		&& header.m_nRawSize <= R2CACHE_MAX_RAW_SIZE;
	if (bValid)
	{
		vecOut.resize(static_cast<size_t>(header.m_nRawSize));
		const size_t nProduced = ZSTD_decompress(vecOut.data(), vecOut.size(), vecFile.data() + sizeof(header), vecFile.size() - sizeof(header));
		bValid = !ZSTD_isError(nProduced) && nProduced == vecOut.size();
	}

	std::error_code error;
	if (!bValid)
	{
		vecOut.clear();
		Warning(eDLL_T::FS, "R2 cache: damaged cache file '%s' deleted\n", VPK_PathToString(file).c_str());
		std::filesystem::remove(file, error);
		return false;
	}

	// Recent for the LRU eviction.
	WIN32_FILE_ATTRIBUTE_DATA data;
	FILETIME now;
	GetSystemTimeAsFileTime(&now);
	if (GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)
		&& R2Cache_FileTime(now) - R2Cache_FileTime(data.ftLastWriteTime) >= R2CACHE_TOUCH_AGE_100NS)
	{
		const HANDLE hFile = CreateFileW(file.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (hFile != INVALID_HANDLE_VALUE)
		{
			SetFileTime(hFile, nullptr, nullptr, &now);
			CloseHandle(hFile);
		}
	}
	return true;
}

static void R2Cache_NoteWrite(const bool bOk)
{
	if (bOk)
	{
		s_nWriteFailures.store(0, std::memory_order_relaxed);
		return;
	}

	if (s_nWriteFailures.fetch_add(1, std::memory_order_relaxed) + 1 >= R2CACHE_MAX_WRITE_FAILURES && !s_bWritesStopped.exchange(true))
		Warning(eDLL_T::FS, "R2 cache: writes keep failing; converted files stay in memory for this session\n");
}

bool R2Cache_Store(const std::filesystem::path& file, const uint8* pData, const size_t nSize)
{
	if (file.empty() || R2Cache_GetRoot().empty() || s_bWritesStopped.load(std::memory_order_relaxed))
		return false;

	std::vector<uint8> vecPacked(sizeof(R2CacheHeader_t) + ZSTD_compressBound(nSize));
	ZSTD_CCtx* const pContext = ZSTD_createCCtx();
	if (!pContext)
		return false;

	ZSTD_CCtx_setParameter(pContext, ZSTD_c_compressionLevel, nSize > R2CACHE_FAST_LEVEL_SIZE ? R2CACHE_LEVEL_LARGE : R2CACHE_LEVEL_SMALL);
	ZSTD_CCtx_setParameter(pContext, ZSTD_c_checksumFlag, 1);
	const size_t nPacked = ZSTD_compress2(pContext, vecPacked.data() + sizeof(R2CacheHeader_t), vecPacked.size() - sizeof(R2CacheHeader_t), pData, nSize);
	ZSTD_freeCCtx(pContext);
	if (ZSTD_isError(nPacked))
		return false;

	R2CacheHeader_t header;
	memcpy(header.m_Magic, R2CACHE_MAGIC, sizeof(header.m_Magic));
	header.m_nVersion = R2CACHE_VERSION;
	header.m_nRawSize = nSize;
	memcpy(vecPacked.data(), &header, sizeof(header));
	vecPacked.resize(sizeof(header) + nPacked);

	// Budget: the cap, and the free space the disk keeps.
	const uint64 nBytes = vecPacked.size();
	if (s_nUsedBytes.fetch_add(nBytes, std::memory_order_relaxed) + nBytes > s_nCapBytes)
	{
		s_nUsedBytes.fetch_sub(nBytes, std::memory_order_relaxed);
		if (!s_bCapLogged.exchange(true))
			Warning(eDLL_T::FS, "R2 cache: cap of %llu MiB reached; further conversions stay in memory\n", static_cast<unsigned long long>(s_nCapBytes >> 20));
		return false;
	}

	ULARGE_INTEGER nFree;
	if (!GetDiskFreeSpaceExW(s_Root.c_str(), &nFree, nullptr, nullptr) || nFree.QuadPart < s_nMinFreeBytes + nBytes)
	{
		s_nUsedBytes.fetch_sub(nBytes, std::memory_order_relaxed);
		if (!s_bCapLogged.exchange(true))
			Warning(eDLL_T::FS, "R2 cache: the cache disk is down to its reserve of %llu MiB free; further conversions stay in memory\n",
				static_cast<unsigned long long>(s_nMinFreeBytes >> 20));
		return false;
	}

	std::error_code error;
	std::filesystem::create_directories(file.parent_path(), error);

	std::filesystem::path temporary = file;
	temporary += L".tmp" + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId());

	bool bWritten = false;
	{
		std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
		if (output)
		{
			output.write(reinterpret_cast<const char*>(vecPacked.data()), static_cast<std::streamsize>(vecPacked.size()));
			output.close();
			bWritten = static_cast<bool>(output);
		}
	}
	if (bWritten)
		bWritten = MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;

	if (!bWritten)
	{
		std::filesystem::remove(temporary, error);
		s_nUsedBytes.fetch_sub(nBytes, std::memory_order_relaxed);
	}
	else
	{
		s_nWrittenBytes.fetch_add(nBytes, std::memory_order_relaxed);
	}

	R2Cache_NoteWrite(bWritten);
	return bWritten;
}

const std::string& R2Cache_GetBuildKey()
{
	static const std::string s_svKey = []()
	{
		HMODULE hModule = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCWSTR>(&R2Cache_GetBuildKey), &hModule) || !hModule)
		{
			return std::string("nobuild");
		}

		const IMAGE_DOS_HEADER* const pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(hModule);
		const IMAGE_NT_HEADERS* const pNt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8*>(hModule) + pDos->e_lfanew);
		char szKey[32];
		snprintf(szKey, sizeof(szKey), "b%08x%08x", static_cast<unsigned int>(pNt->FileHeader.TimeDateStamp),
			static_cast<unsigned int>(pNt->OptionalHeader.SizeOfImage));
		return std::string(szKey);
	}();
	return s_svKey;
}

std::string R2Cache_FileSignature(const std::filesystem::path& file)
{
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data))
		return {};

	const uint64 nSize = (static_cast<uint64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
	return VPK_PathToString(file.filename()) + '|' + std::to_string(nSize) + '|' + std::to_string(R2Cache_FileTime(data.ftLastWriteTime));
}

R2Sha256_t R2Cache_Sha256(const void* pData, const size_t nSize)
{
	R2Sha256_t digest = {};
	BCRYPT_ALG_HANDLE hAlgorithm = nullptr;
	BCRYPT_HASH_HANDLE hHash = nullptr;

	bool bOk = BCryptOpenAlgorithmProvider(&hAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
		&& BCryptCreateHash(hAlgorithm, &hHash, nullptr, 0, nullptr, 0, 0) == 0;

	// CNG takes 32-bit lengths.
	constexpr size_t nChunk = 1u << 30;
	const uint8* const pBytes = static_cast<const uint8*>(pData);
	for (size_t nOffset = 0; bOk && nOffset < nSize; nOffset += nChunk)
	{
		const ULONG nCount = static_cast<ULONG>((std::min)(nSize - nOffset, nChunk));
		bOk = BCryptHashData(hHash, const_cast<PUCHAR>(pBytes + nOffset), nCount, 0) == 0;
	}

	bOk = bOk && BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0;
	if (hHash)
		BCryptDestroyHash(hHash);
	if (hAlgorithm)
		BCryptCloseAlgorithmProvider(hAlgorithm, 0);

	if (!bOk)
		Error(eDLL_T::FS, SDK_FATAL_EXIT_CODE, "R2 cache: SHA-256 through CNG failed\n");
	return digest;
}

std::string R2Cache_HexDigest(const R2Sha256_t& digest)
{
	static constexpr char s_szHex[] = "0123456789abcdef";
	std::string svHex;
	svHex.reserve(digest.size() * 2);
	for (const uint8 nByte : digest)
	{
		svHex.push_back(s_szHex[nByte >> 4]);
		svHex.push_back(s_szHex[nByte & 0xF]);
	}
	return svHex;
}

void R2Cache_RemoveStale(const std::filesystem::path& dir, const std::string& svKeepPrefix)
{
	std::thread([dir, svKeepPrefix]()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		std::error_code error;
		uint64 nRemoved = 0;
		for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end; it.increment(error))
		{
			if (it->path().filename().string().compare(0, svKeepPrefix.size(), svKeepPrefix) == 0)
				continue;

			std::error_code removeError;
			for (std::filesystem::recursive_directory_iterator file(it->path(), removeError), fileEnd; !removeError && file != fileEnd; file.increment(removeError))
			{
				std::error_code sizeError;
				if (file->is_regular_file(sizeError))
					nRemoved += file->file_size(sizeError);
			}
			std::filesystem::remove_all(it->path(), removeError);
		}

		if (nRemoved)
		{
			const uint64 nUsed = s_nUsedBytes.load(std::memory_order_relaxed);
			s_nUsedBytes.fetch_sub((std::min)(nUsed, nRemoved), std::memory_order_relaxed);
			Msg(eDLL_T::FS, "R2 cache: removed %llu MiB of stale converted files from '%s'\n",
				static_cast<unsigned long long>(nRemoved >> 20), VPK_PathToString(dir).c_str());
		}
	}).detach();
}

void R2Cache_GetUsage(uint64& nTotalBytes, uint64& nWrittenBytes)
{
	nTotalBytes = s_nUsedBytes.load(std::memory_order_relaxed);
	nWrittenBytes = s_nWrittenBytes.load(std::memory_order_relaxed);
}

void R2Cache_Clear()
{
	const std::filesystem::path& root = R2Cache_GetRoot();
	if (root.empty())
	{
		Msg(eDLL_T::FS, "R2 disk cache is off\n");
		return;
	}

	std::error_code error;
	uint64 nRemoved = 0;
	for (std::filesystem::directory_iterator it(root, error), end; !error && it != end; it.increment(error))
	{
		std::error_code removeError;
		nRemoved += std::filesystem::remove_all(it->path(), removeError);
	}
	s_nUsedBytes.store(0, std::memory_order_relaxed);
	Msg(eDLL_T::FS, "R2 cache: removed %llu entries from '%s'\n", static_cast<unsigned long long>(nRemoved), VPK_PathToString(root).c_str());
}
