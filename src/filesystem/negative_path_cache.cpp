//===========================================================================//
//
// Purpose: Negative path cache for the filesystem's loose file opens
//          (filesystem/negative_path_cache.h).
//
// Origin: R1Delta engine/filesystem/filesystem.cpp FastFileSystemHook and
// HookedHandleOpenRegularFile (R1 filesystem_stdio.dll+0x14780).
//
//===========================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "tier0/icommandline.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/negative_path_cache.h"

static void(*v_CBaseFileSystem__HandleOpenRegularFile)(CBaseFileSystem*, CFileOpenInfo*, bool);

// Size of the path buffer that ends CFileOpenInfo: the caller's stack object
// spans 0x240 bytes and the path starts at +63.
constexpr size_t FILEOPENINFO_ABSOLUTE_PATH_SIZE = 0x240 - 63;

struct CFileOpenInfo
{
	CBaseFileSystem* m_pFileSystem;
	void* m_pUnknown08;                  // taken under the filesystem's +24 reference count
	IFileHandle* m_pFileHandle;          // result: null when the file did not open
	char** m_ppszResolvedFilename;
	const char* m_pszFileName;           // the name as asked for, relative to the search path
	void* m_pSearchPath;
	const char* m_pszOptions;            // fopen mode
	unsigned int m_nFlags;
	bool m_bUnknown60;
	bool m_bUnknown61;
	bool m_bUnknown62;
	char m_szAbsolutePath[FILEOPENINFO_ABSOLUTE_PATH_SIZE]; // search path + name
};
static_assert(offsetof(CFileOpenInfo, m_pFileHandle) == 16, "CFileOpenInfo layout");
static_assert(offsetof(CFileOpenInfo, m_pszFileName) == 32, "CFileOpenInfo layout");
static_assert(offsetof(CFileOpenInfo, m_pszOptions) == 48, "CFileOpenInfo layout");
static_assert(offsetof(CFileOpenInfo, m_szAbsolutePath) == 63, "CFileOpenInfo layout");

// Hash trie of the original: 4 children per node, the next two bits of a
// case-folded 64-bit multiplicative hash select the child at each depth.
constexpr size_t NEGPATH_TRIE_BITS = 2;
constexpr uint64 NEGPATH_HASH_SEED = 0x100;
constexpr uint64 NEGPATH_HASH_MULTIPLIER = 1111111111111111111ull;
constexpr unsigned char NEGPATH_CASE_FOLD_MASK = 0xDF;
constexpr size_t NEGPATH_BLOCK_SIZE = 64 * 1024;

// Kill switch from process start: every probe goes to the disk (the counters
// still run). The convar switches it at run time, for A/B map loads in one
// process; turning it on starts from an empty cache.
constexpr char NEGPATH_DISABLE_PARM[] = "-r1delta_disable_negative_path_cache";

static void NegativePath_EnabledChanged(IConVar* /*pVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	FileSystem_InvalidateNegativePathCache();
}

static ConVar fs_negative_path_cache("fs_negative_path_cache", "1", FCVAR_RELEASE,
	"Fail loose file probes below directories known not to exist without asking the disk", &NegativePath_EnabledChanged);

static bool NegativePath_IsEnabled()
{
	static const bool s_bDisabledFromStart = CommandLine()->FindParm(NEGPATH_DISABLE_PARM);
	return !s_bDisabledFromStart && fs_negative_path_cache.GetBool();
}

struct NegativePathNode_t
{
	NegativePathNode_t* m_pChild[1 << NEGPATH_TRIE_BITS];
	const char* m_pszKey;
	size_t m_nKeyLen;
	bool m_bExists;
};

struct NegativePathStats_t
{
	std::atomic<uint64> m_nRequests{ 0 };      // read-only opens of a relative name (all search paths)
	std::atomic<uint64> m_nProbes{ 0 };        // one per search path asked
	std::atomic<uint64> m_nSkipped{ 0 };       // failed below a missing directory
	std::atomic<uint64> m_nOpened{ 0 };        // passed on and opened
	std::atomic<uint64> m_nMissed{ 0 };        // passed on and not found
	std::atomic<uint64> m_nUncached{ 0 };      // UNC, empty or '..' above the root: passed on unchecked
	std::atomic<uint64> m_nProbeTicks{ 0 };    // QueryPerformanceCounter ticks spent on the probes
	std::atomic<uint64> m_nInvalidations{ 0 };
};
static NegativePathStats_t s_NegativePathStats;

// The original's hash: case folded, '/' hashed as '\'.
static uint64 NegativePath_Hash(const char* const pszKey, const size_t nLen)
{
	uint64 h = NEGPATH_HASH_SEED;
	for (size_t i = 0; i < nLen; i++)
	{
		unsigned char c = static_cast<unsigned char>(pszKey[i]) & NEGPATH_CASE_FOLD_MASK;
		if (c == ('/' & NEGPATH_CASE_FOLD_MASK))
			c = '\\';
		h ^= c;
		h *= NEGPATH_HASH_MULTIPLIER;
	}
	return h;
}

class CNegativePathCache
{
public:
	//-------------------------------------------------------------------------
	// Purpose: tells whether a directory prefix of the path is missing
	// Input  : nDirLen - length of the path through its last separator
	//-------------------------------------------------------------------------
	bool ShouldFail(const char* const pszPath, const size_t nDirLen)
	{
		{
			AcquireSRWLockShared(&m_Lock);
			bool bKnown = true;
			const bool bMissing = CheckPrefixes(pszPath, nDirLen, false, bKnown);
			ReleaseSRWLockShared(&m_Lock);

			if (bKnown)
				return bMissing;
		}

		// No node is kept across the upgrade: another thread may insert it
		// and an invalidation may free every node meanwhile.
		AcquireSRWLockExclusive(&m_Lock);
		bool bKnown = true;
		const bool bMissing = CheckPrefixes(pszPath, nDirLen, true, bKnown);
		ReleaseSRWLockExclusive(&m_Lock);
		return bMissing;
	}

	//-------------------------------------------------------------------------
	// Purpose: tells whether a cached directory prefix of the path is missing
	//-------------------------------------------------------------------------
	bool HasMissingPrefix(const char* const pszPath, const size_t nDirLen)
	{
		AcquireSRWLockShared(&m_Lock);
		bool bKnown = true;
		const bool bMissing = CheckPrefixes(pszPath, nDirLen, false, bKnown);
		ReleaseSRWLockShared(&m_Lock);
		return bMissing;
	}

	void Clear()
	{
		AcquireSRWLockExclusive(&m_Lock);
		m_pRoot = nullptr;
		m_vecBlocks.clear();
		m_nBlockUsed = NEGPATH_BLOCK_SIZE;
		m_nNodes = 0;
		ReleaseSRWLockExclusive(&m_Lock);
	}

	size_t GetNodeCount()
	{
		AcquireSRWLockShared(&m_Lock);
		const size_t nNodes = m_nNodes;
		ReleaseSRWLockShared(&m_Lock);
		return nNodes;
	}

private:
	// Walks every prefix that ends at a separator, shortest first. Without
	// bPopulate an unknown prefix clears bKnown; with it the prefix is asked
	// of the disk and cached.
	bool CheckPrefixes(const char* const pszPath, const size_t nDirLen, const bool bPopulate, bool& bKnown)
	{
		for (size_t i = 0; i < nDirLen; )
		{
			while (pszPath[i] != '\\' && pszPath[i] != '/')
				i++;
			i++; // the separator

			NegativePathNode_t** ppSlot = nullptr;
			NegativePathNode_t* pNode = Find(pszPath, i, ppSlot);

			if (!pNode)
			{
				if (!bPopulate)
				{
					bKnown = false;
					return false;
				}

				pNode = Insert(ppSlot, pszPath, i);
			}

			if (!pNode->m_bExists)
				return true;
		}

		return false;
	}

	NegativePathNode_t* Find(const char* const pszKey, const size_t nLen, NegativePathNode_t**& ppSlot)
	{
		ppSlot = &m_pRoot;
		for (uint64 h = NegativePath_Hash(pszKey, nLen); *ppSlot; h <<= NEGPATH_TRIE_BITS)
		{
			NegativePathNode_t* const pNode = *ppSlot;
			if (pNode->m_nKeyLen == nLen && memcmp(pNode->m_pszKey, pszKey, nLen) == 0)
				return pNode;

			ppSlot = &pNode->m_pChild[h >> (64 - NEGPATH_TRIE_BITS)];
		}
		return nullptr;
	}

	NegativePathNode_t* Insert(NegativePathNode_t** const ppSlot, const char* const pszKey, const size_t nLen)
	{
		NegativePathNode_t* const pNode = static_cast<NegativePathNode_t*>(Allocate(sizeof(NegativePathNode_t), alignof(NegativePathNode_t)));
		char* const pszCopy = static_cast<char*>(Allocate(nLen + 1, 1));
		memcpy(pszCopy, pszKey, nLen);
		pszCopy[nLen] = '\0';

		const DWORD nAttributes = GetFileAttributesA(pszCopy);

		*pNode = {};
		pNode->m_pszKey = pszCopy;
		pNode->m_nKeyLen = nLen;
		pNode->m_bExists = nAttributes != INVALID_FILE_ATTRIBUTES && (nAttributes & FILE_ATTRIBUTE_DIRECTORY);

		*ppSlot = pNode;
		m_nNodes++;
		return pNode;
	}

	void* Allocate(const size_t nSize, const size_t nAlign)
	{
		size_t nOffset = (m_nBlockUsed + nAlign - 1) & ~(nAlign - 1);
		if (nOffset + nSize > NEGPATH_BLOCK_SIZE)
		{
			m_vecBlocks.push_back(std::make_unique<char[]>(NEGPATH_BLOCK_SIZE));
			nOffset = 0;
		}

		m_nBlockUsed = nOffset + nSize;
		return m_vecBlocks.back().get() + nOffset;
	}

	SRWLOCK m_Lock = SRWLOCK_INIT;
	NegativePathNode_t* m_pRoot = nullptr;
	vector<std::unique_ptr<char[]>> m_vecBlocks;
	size_t m_nBlockUsed = NEGPATH_BLOCK_SIZE;
	size_t m_nNodes = 0;
};
static_assert(FILEOPENINFO_ABSOLUTE_PATH_SIZE + 1 < NEGPATH_BLOCK_SIZE, "a key must fit one block");

static CNegativePathCache s_NegativePathCache;

void FileSystem_InvalidateNegativePathCache()
{
	s_NegativePathCache.Clear();
	s_NegativePathStats.m_nInvalidations.fetch_add(1, std::memory_order_relaxed);
}

//-----------------------------------------------------------------------------
// Purpose: copies the directory part of a path with '.' and '..' components
//          resolved and '\' separators, the way Windows resolves a path
//          before it opens it (lexically: a missing directory followed by
//          '..' does not make the file missing)
// Input  : *pszOut - FILEOPENINFO_ABSOLUTE_PATH_SIZE bytes
// Output : length of the directory part, through its last separator; 0 for a
//          path the cache does not handle: no directory, UNC, or '..' above
//          its first component
//-----------------------------------------------------------------------------
static size_t NegativePath_NormalizeDirectory(const char* const pszPath, char* const pszOut)
{
	const auto IsSeparator = [](const char c) { return c == '\\' || c == '/'; };

	if (IsSeparator(pszPath[0]) && IsSeparator(pszPath[1]))
		return 0;

	size_t nOutLen = 0;
	size_t nComponentStart = 0;

	for (size_t i = 0; i < FILEOPENINFO_ABSOLUTE_PATH_SIZE && pszPath[i]; i++)
	{
		if (!IsSeparator(pszPath[i]))
			continue;

		const char* const pszComponent = pszPath + nComponentStart;
		const size_t nComponentLen = i - nComponentStart;
		nComponentStart = i + 1;

		if (nComponentLen == 0 && nOutLen != 0)
			continue; // repeated separator

		if (nComponentLen == 1 && pszComponent[0] == '.')
			continue;

		if (nComponentLen == 2 && pszComponent[0] == '.' && pszComponent[1] == '.')
		{
			// Back to the separator before the last component; never past
			// the first one (the drive).
			if (nOutLen == 0)
				return 0;

			size_t nPrevious = nOutLen - 1;
			while (nPrevious > 0 && pszOut[nPrevious - 1] != '\\')
				nPrevious--;

			if (nPrevious == 0)
				return 0;

			nOutLen = nPrevious;
			continue;
		}

		memcpy(pszOut + nOutLen, pszComponent, nComponentLen);
		nOutLen += nComponentLen;
		pszOut[nOutLen++] = '\\';
	}

	return nOutLen;
}

//-----------------------------------------------------------------------------
// Purpose: counts each name once for all the search paths it is probed on
//          (the caller probes them in a row on one thread)
//-----------------------------------------------------------------------------
static void NegativePath_CountRequest(const char* const pszFileName)
{
	thread_local char s_szLastRequest[MAX_PATH];

	if (!pszFileName || strncmp(s_szLastRequest, pszFileName, sizeof(s_szLastRequest) - 1) == 0)
		return;

	strncpy_s(s_szLastRequest, pszFileName, _TRUNCATE);
	s_NegativePathStats.m_nRequests.fetch_add(1, std::memory_order_relaxed);
}

void CBaseFileSystem::HandleOpenRegularFile(CFileOpenInfo* pInfo, bool bIsAbsolutePath)
{
	char szDirectory[FILEOPENINFO_ABSOLUTE_PATH_SIZE];

	if (!FileSystem_IsReadOnlyOpen(pInfo->m_pszOptions))
	{
		// The filesystem creates the directories of a file it writes; a
		// cached absence of one of them is stale now.
		v_CBaseFileSystem__HandleOpenRegularFile(this, pInfo, bIsAbsolutePath);

		const size_t nDirLen = NegativePath_NormalizeDirectory(pInfo->m_szAbsolutePath, szDirectory);
		if (pInfo->m_pFileHandle && nDirLen && s_NegativePathCache.HasMissingPrefix(szDirectory, nDirLen))
			FileSystem_InvalidateNegativePathCache();
		return;
	}

	// The SDK's own opens (loose overrides, compiled shaders) are absolute
	// paths it has just found on disk.
	if (bIsAbsolutePath)
	{
		v_CBaseFileSystem__HandleOpenRegularFile(this, pInfo, bIsAbsolutePath);
		return;
	}

	NegativePath_CountRequest(pInfo->m_pszFileName);
	s_NegativePathStats.m_nProbes.fetch_add(1, std::memory_order_relaxed);

	// Time spent on the probe, cache lookup included.
	struct ProbeTimer_t
	{
		LARGE_INTEGER m_Start;
		ProbeTimer_t() { QueryPerformanceCounter(&m_Start); }
		~ProbeTimer_t()
		{
			LARGE_INTEGER end;
			QueryPerformanceCounter(&end);
			s_NegativePathStats.m_nProbeTicks.fetch_add(static_cast<uint64>(end.QuadPart - m_Start.QuadPart), std::memory_order_relaxed);
		}
	} probeTimer;

	const size_t nDirLen = NegativePath_NormalizeDirectory(pInfo->m_szAbsolutePath, szDirectory);
	if (!nDirLen)
	{
		s_NegativePathStats.m_nUncached.fetch_add(1, std::memory_order_relaxed);
	}
	else if (NegativePath_IsEnabled() && s_NegativePathCache.ShouldFail(szDirectory, nDirLen))
	{
		s_NegativePathStats.m_nSkipped.fetch_add(1, std::memory_order_relaxed);
		return;
	}

	v_CBaseFileSystem__HandleOpenRegularFile(this, pInfo, bIsAbsolutePath);
	(pInfo->m_pFileHandle ? s_NegativePathStats.m_nOpened : s_NegativePathStats.m_nMissed).fetch_add(1, std::memory_order_relaxed);
}

static void FileSystem_NegativePathCacheStats_f(const CCommand& args)
{
	NegativePathStats_t& stats = s_NegativePathStats;

	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);

	Msg(eDLL_T::FS, "Negative path cache (%s): requests=%llu probes=%llu skipped=%llu opened=%llu missed=%llu uncached=%llu probe-ms=%.1f nodes=%zu invalidations=%llu\n",
		NegativePath_IsEnabled() ? "on" : "off",
		static_cast<unsigned long long>(stats.m_nRequests.load()), static_cast<unsigned long long>(stats.m_nProbes.load()),
		static_cast<unsigned long long>(stats.m_nSkipped.load()), static_cast<unsigned long long>(stats.m_nOpened.load()),
		static_cast<unsigned long long>(stats.m_nMissed.load()), static_cast<unsigned long long>(stats.m_nUncached.load()),
		static_cast<double>(stats.m_nProbeTicks.load()) * 1000.0 / static_cast<double>(frequency.QuadPart),
		s_NegativePathCache.GetNodeCount(), static_cast<unsigned long long>(stats.m_nInvalidations.load()));

	if (args.ArgC() >= 2 && !strcmp(args.Arg(1), "reset"))
	{
		for (std::atomic<uint64>* pCounter : { &stats.m_nRequests, &stats.m_nProbes, &stats.m_nSkipped, &stats.m_nOpened, &stats.m_nMissed, &stats.m_nUncached, &stats.m_nProbeTicks })
			pCounter->store(0, std::memory_order_relaxed);
	}
}

static ConCommand fs_negative_path_cache_stats("fs_negative_path_cache_stats", FileSystem_NegativePathCacheStats_f,
	"Prints the loose file probe counters of the negative path cache; 'reset' zeroes them after printing", FCVAR_RELEASE);

DECLARE_HOOK(FileSystem_HandleOpenRegularFile,
	"filesystem_stdio.dll + 0x201D0 : 48 89 5C 24 08 48 89 6C 24 18 56 57 41 56 48 83 EC 40 80 7A 3C 00",
	&v_CBaseFileSystem__HandleOpenRegularFile, &CBaseFileSystem::HandleOpenRegularFile);
