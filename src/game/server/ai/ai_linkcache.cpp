//=============================================================================//
//
// Purpose: Link test cache of the node graph build (-r1delta_ain_link_cache
//          <file>). The build's time is the hull connection tests of the link
//          stage (CAI_NetworkBuilder::ComputeConnection, 0x36A380: 3 billion
//          physics traces for Kings Canyon); a test is a function of the two
//          nodes (position, type, info bits, hull offsets) and the map's
//          collision. The cache file holds the results of the previous build
//          of the same map; a repeated build with mostly the same nodes only
//          tests the pairs it has not seen. The file is only valid for the
//          collision it was written for. The caller must keep one per BSP
//          and discard it when that BSP changes.
//          docs/re/ai_graph.md "Link test cache".
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <vector>
#include "tier0/icommandline.h"
#include "game/server/ai/ai_networkbuilder.h"

constexpr char AILINKCACHE_MAGIC[8] = { 'R', '1', 'A', 'I', 'N', 'L', 'C', '1' };

// What a connection test reads: both nodes and the hull.
#pragma pack(push, 1)
struct AILinkTestKey_t
{
	float m_vSrc[3];
	float m_vDest[3];
	float m_flSrcVOffset;
	float m_flDestVOffset;
	uint32 m_nSrcInfo;
	uint32 m_nDestInfo;
	uint8 m_nSrcType;
	uint8 m_nDestType;
	uint8 m_nHull;
	uint8 m_nPad;

	bool operator==(const AILinkTestKey_t& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};
#pragma pack(pop)
static_assert(sizeof(AILinkTestKey_t) == 44);

struct AILinkTestKeyHash_t
{
	size_t operator()(const AILinkTestKey_t& key) const
	{
		const uint8* const p = reinterpret_cast<const uint8*>(&key);
		uint64 h = 1469598103934665603ull;

		for (size_t i = 0; i < sizeof(key); ++i)
			h = (h ^ p[i]) * 1099511628211ull;

		return static_cast<size_t>(h);
	}
};

struct AILinkTestValue_t
{
	uint8 m_nMoves;
	bool m_bUsed;
};

static std::unordered_map<AILinkTestKey_t, AILinkTestValue_t, AILinkTestKeyHash_t> s_LinkTests;
static std::string s_szLinkCachePath;
static bool s_bLinkCacheLoaded = false;
static int64 s_nLinkCacheLoaded = 0;
static int64 s_nLinkCacheHits = 0;
static int64 s_nLinkCacheMisses = 0;
static int(*CAI_NetworkBuilder__ComputeConnection)(void* pBuilder, CAI_Node* pSrc, CAI_Node* pDest, int nHull);

//-----------------------------------------------------------------------------
// Purpose: reads the cache file (missing or unreadable: an empty cache)
//-----------------------------------------------------------------------------
static void AIN_LinkCacheLoad()
{
	s_bLinkCacheLoaded = true;
	FILE* pFile = nullptr;

	if (fopen_s(&pFile, s_szLinkCachePath.c_str(), "rb") != 0 || !pFile)
	{
		Msg(eDLL_T::SERVER, "aigraph linkcache: '%s' not found, starting empty\n", s_szLinkCachePath.c_str());
		return;
	}

	char magic[8];
	uint64 nCount = 0;

	if (fread(magic, 1, sizeof(magic), pFile) != sizeof(magic) || memcmp(magic, AILINKCACHE_MAGIC, sizeof(magic)) != 0
		|| fread(&nCount, sizeof(nCount), 1, pFile) != 1)
	{
		Warning(eDLL_T::SERVER, "aigraph linkcache: '%s' is not a link cache, ignored\n", s_szLinkCachePath.c_str());
		fclose(pFile);
		return;
	}

	s_LinkTests.reserve(static_cast<size_t>(nCount) + (static_cast<size_t>(nCount) >> 2));
	std::vector<uint8> chunk(65536 * (sizeof(AILinkTestKey_t) + 1));
	uint64 nRead = 0;

	while (nRead < nCount)
	{
		const size_t nWant = static_cast<size_t>(std::min<uint64>(65536, nCount - nRead));
		const size_t nGot = fread(chunk.data(), sizeof(AILinkTestKey_t) + 1, nWant, pFile);

		for (size_t i = 0; i < nGot; ++i)
		{
			AILinkTestKey_t key;
			memcpy(&key, &chunk[i * (sizeof(AILinkTestKey_t) + 1)], sizeof(key));
			s_LinkTests[key] = { chunk[i * (sizeof(AILinkTestKey_t) + 1) + sizeof(key)], false };
		}

		nRead += nGot;

		if (nGot < nWant)
			break;
	}

	fclose(pFile);
	s_nLinkCacheLoaded = static_cast<int64>(s_LinkTests.size());
	Msg(eDLL_T::SERVER, "aigraph linkcache: loaded %lld tests from '%s'\n",
		static_cast<long long>(s_nLinkCacheLoaded), s_szLinkCachePath.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: the key of a connection test
//-----------------------------------------------------------------------------
static AILinkTestKey_t AIN_LinkTestKey(const CAI_Node* const pSrc, const CAI_Node* const pDest, const int nHull)
{
	// Reachability flood bits are set after the links; they do not change a test.
	constexpr uint32 INFO_IGNORED = bits_NODE_INFO_FLOOD_SEED | bits_NODE_INFO_FLOOD_REACHED;

	AILinkTestKey_t key;
	memset(&key, 0, sizeof(key));
	memcpy(key.m_vSrc, &pSrc->m_vOrigin, sizeof(key.m_vSrc));
	memcpy(key.m_vDest, &pDest->m_vOrigin, sizeof(key.m_vDest));
	key.m_flSrcVOffset = pSrc->m_flVOffset[nHull];
	key.m_flDestVOffset = pDest->m_flVOffset[nHull];
	key.m_nSrcInfo = pSrc->m_eNodeInfo & ~INFO_IGNORED;
	key.m_nDestInfo = pDest->m_eNodeInfo & ~INFO_IGNORED;
	key.m_nSrcType = static_cast<uint8>(pSrc->m_eNodeType);
	key.m_nDestType = static_cast<uint8>(pDest->m_eNodeType);
	key.m_nHull = static_cast<uint8>(nHull);
	return key;
}

//-----------------------------------------------------------------------------
// Purpose: ComputeConnection through the cache
//-----------------------------------------------------------------------------
int CAI_NetworkBuilder::ComputeConnection(void* pBuilder, CAI_Node* pSrc, CAI_Node* pDest, int nHull)
{
	if (!AIN_LinkCacheWanted())
		return CAI_NetworkBuilder__ComputeConnection(pBuilder, pSrc, pDest, nHull);

	if (!s_bLinkCacheLoaded)
		AIN_LinkCacheLoad();

	if (nHull < 0 || nHull >= MAX_HULLS || !pSrc || !pDest)
		return CAI_NetworkBuilder__ComputeConnection(pBuilder, pSrc, pDest, nHull);

	const AILinkTestKey_t key = AIN_LinkTestKey(pSrc, pDest, nHull);
	const auto it = s_LinkTests.find(key);

	if (it != s_LinkTests.end())
	{
		it->second.m_bUsed = true;
		++s_nLinkCacheHits;
		return it->second.m_nMoves;
	}

	const int nMoves = CAI_NetworkBuilder__ComputeConnection(pBuilder, pSrc, pDest, nHull);
	++s_nLinkCacheMisses;

	// The moves are bit flags below 0x80 (ground 0x01, fly 0x04, traverse 0x20/0x40); anything else is not cached.
	if (nMoves >= 0 && nMoves <= 0xFF)
		s_LinkTests[key] = { static_cast<uint8>(nMoves), true };

	return nMoves;
}

DECLARE_HOOK(VAI_ComputeConnection,
	"server_local.dll + 0x36A380 : 48 89 5C 24 08 48 89 74 24 18 48 89 7C 24 20 48 89 54 24 10 55 41 54 41",
	&CAI_NetworkBuilder__ComputeConnection, &CAI_NetworkBuilder::ComputeConnection,
	[] { return AIN_LinkCacheWanted(); });

//-----------------------------------------------------------------------------
// Purpose: writes the tests this build used (hits and new ones) back to the file
//-----------------------------------------------------------------------------
void AIN_LinkCacheSave()
{
	if (s_szLinkCachePath.empty() || !s_bLinkCacheLoaded)
		return;

	const std::string szTemp = s_szLinkCachePath + ".tmp";
	FILE* pFile = nullptr;

	if (fopen_s(&pFile, szTemp.c_str(), "wb") != 0 || !pFile)
	{
		Warning(eDLL_T::SERVER, "aigraph linkcache: cannot write '%s'\n", szTemp.c_str());
		return;
	}

	uint64 nUsed = 0;

	for (const auto& test : s_LinkTests)
		nUsed += test.second.m_bUsed ? 1 : 0;

	fwrite(AILINKCACHE_MAGIC, 1, sizeof(AILINKCACHE_MAGIC), pFile);
	fwrite(&nUsed, sizeof(nUsed), 1, pFile);

	for (const auto& test : s_LinkTests)
	{
		if (!test.second.m_bUsed)
			continue;

		fwrite(&test.first, sizeof(test.first), 1, pFile);
		fwrite(&test.second.m_nMoves, 1, 1, pFile);
	}

	const bool bOk = fflush(pFile) == 0 && ferror(pFile) == 0;
	fclose(pFile);

	std::error_code ec;

	if (bOk)
		std::filesystem::rename(szTemp, s_szLinkCachePath, ec);

	if (!bOk || ec)
	{
		Warning(eDLL_T::SERVER, "aigraph linkcache: could not replace '%s'\n", s_szLinkCachePath.c_str());
		return;
	}

	Msg(eDLL_T::SERVER, "aigraph linkcache: %lld hits, %lld misses (of %lld cached before); saved %llu tests to '%s'\n",
		static_cast<long long>(s_nLinkCacheHits), static_cast<long long>(s_nLinkCacheMisses),
		static_cast<long long>(s_nLinkCacheLoaded), static_cast<unsigned long long>(nUsed), s_szLinkCachePath.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: true when the launch line names a cache file
//-----------------------------------------------------------------------------
bool AIN_LinkCacheWanted()
{
	if (!s_szLinkCachePath.empty())
		return true;

	const ICommandLine* const pCommandLine = CommandLine();
	const char* const pszPath = pCommandLine ? pCommandLine->ParmValue("-r1delta_ain_link_cache", static_cast<const char*>(nullptr)) : nullptr;

	if (!pszPath || !*pszPath)
		return false;

	s_szLinkCachePath = pszPath;
	return true;
}
