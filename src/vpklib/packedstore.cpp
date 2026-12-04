//===========================================================================//
//
// Purpose: Index of Respawn VPK archives: directory tree parser, archive
//          selection and precedence, path lookup and directory listings.
//
//===========================================================================//
#include "core/stdafx.h"
#include "vpklib/packedstore.h"
#include "vpklib/packedstore_cache.h"

#include <algorithm>
#include <fstream>
#include <system_error>

// Size of the fixed header in front of the directory tree.
constexpr size_t VPK_DIR_HEADER_SIZE = 16;

// Directory files are parsed in batches so the entries of archives that lose
// to an earlier archive are dropped before the next batch is read.
constexpr size_t VPK_PARSE_BATCH_SIZE = 32;
constexpr size_t VPK_PARSE_MAX_WORKERS = 16;

constexpr size_t VPK_INDEX_RESERVE_ENTRIES = 65536;

// The name a directory, file name or extension has when it is empty.
constexpr char VPK_EMPTY_NAME[] = " ";

constexpr char VPK_DIR_FILE_SUFFIX[] = "pak000_dir.vpk";
constexpr char VPK_DIR_SUFFIX[] = "_dir.vpk";
constexpr char VPK_SERVER_MARKER[] = "server_";
constexpr char VPK_COMMON_MARKER[] = "_common.";
constexpr char VPK_ENGLISH_PREFIX[] = "english";

// An addon archive with this in its name keeps its data in the directory
// file itself; chunk offsets are offsets into that file.
constexpr char VPK_SINGLE_CHUNK_MARKER[] = "singlechunk";

constexpr char VPK_DELTA_PACK_CLIENT[] = "client_mp_delta_common.bsp.pak000_000.vpk";
constexpr char VPK_DELTA_PACK_SERVER[] = "server_mp_delta_common.bsp.pak000_000.vpk";

// Client directory trees whose load flags use the legacy class encoding
// (VPK_LOAD_FLAG_LEGACY_CLASS), with or without a language prefix.
constexpr char VPK_LEGACY_CLASS_TREE_MIA[] = "client_mp_mia.bsp.pak000_dir.vpk";
constexpr char VPK_LEGACY_CLASS_TREE_NEST2[] = "client_mp_nest2.bsp.pak000_dir.vpk";

// File name suffix of the studio model vertex index files that count as model
// components for the legacy class rule.
constexpr char VPK_STUDIO_VTX_SUFFIX[] = ".dx11";

//-----------------------------------------------------------------------------
// Purpose: lowercases an ASCII string in place
//-----------------------------------------------------------------------------
static void VPK_LowerInPlace(string& svValue)
{
	for (char& c : svValue)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
}

//-----------------------------------------------------------------------------
// Purpose: converts a path to the system code page without throwing
//-----------------------------------------------------------------------------
string VPK_PathToString(const std::filesystem::path& path)
{
	const std::wstring& svWide = path.native();
	if (svWide.empty())
		return string();

	const int nWideLen = static_cast<int>(svWide.size());
	const int nLen = WideCharToMultiByte(CP_ACP, 0, svWide.data(), nWideLen, nullptr, 0, nullptr, nullptr);
	if (nLen <= 0)
		return string();

	string svResult(static_cast<size_t>(nLen), '\0');
	WideCharToMultiByte(CP_ACP, 0, svWide.data(), nWideLen, svResult.data(), nLen, nullptr, nullptr);
	return svResult;
}

static string VPK_LowerFileName(const std::filesystem::path& path)
{
	string svName = VPK_PathToString(path.filename());
	VPK_LowerInPlace(svName);
	return svName;
}

static bool VPK_EndsWith(const string& svValue, const std::string_view svSuffix)
{
	return svValue.size() >= svSuffix.size()
		&& svValue.compare(svValue.size() - svSuffix.size(), svSuffix.size(), svSuffix) == 0;
}

static bool VPK_EqualsInsensitive(const std::string_view svLeft, const std::string_view svRight)
{
	return svLeft.size() == svRight.size() && _strnicmp(svLeft.data(), svRight.data(), svLeft.size()) == 0;
}

static bool VPK_EndsWithInsensitive(const std::string_view svValue, const std::string_view svSuffix)
{
	return svValue.size() >= svSuffix.size()
		&& VPK_EqualsInsensitive(svValue.substr(svValue.size() - svSuffix.size()), svSuffix);
}

//-----------------------------------------------------------------------------
// Purpose: true for the parts of a studio model ('.mdl', '.phy', '.vvd',
//          '.dx11.vtx'), the entries the legacy class rule makes visible
//-----------------------------------------------------------------------------
static bool VPK_IsStudioModelComponent(const std::string_view svExtension, const std::string_view svFileName)
{
	return VPK_EqualsInsensitive(svExtension, "mdl")
		|| VPK_EqualsInsensitive(svExtension, "phy")
		|| VPK_EqualsInsensitive(svExtension, "vvd")
		|| (VPK_EqualsInsensitive(svExtension, "vtx") && VPK_EndsWithInsensitive(svFileName, VPK_STUDIO_VTX_SUFFIX));
}

//-----------------------------------------------------------------------------
// Purpose: whether R1 sees an entry, from the load flags of its first chunk
//
// R1 (filesystem_stdio.dll 2015): the record builder 0x6EDF0 keeps bit 0x100
// of the first chunk's load flags, and the lookup 0x6A2D0 returns no file for
// an entry without it; here such an entry is not indexed, so a later archive
// serves the path. In a legacy class
// tree that bit is inverted where VPK_LOAD_FLAG_LEGACY_CLASS is set, and bare
// inactive model records are visible (the original R1Delta's normalization
// of those trees before R1 parses them).
//-----------------------------------------------------------------------------
static bool VPK_IsEntryVisible(const uint32 nFirstLoadFlags, const bool bLegacyClassTree, const bool bModelComponent)
{
	if (bLegacyClassTree)
	{
		if ((nFirstLoadFlags & VPK_LOAD_FLAG_LEGACY_CLASS) != 0)
			return (nFirstLoadFlags & VPK_LOAD_FLAG_VISIBLE) == 0;

		if (bModelComponent && nFirstLoadFlags == VPK_LOAD_FLAGS_INACTIVE_MODEL)
			return true;
	}

	return (nFirstLoadFlags & VPK_LOAD_FLAG_VISIBLE) != 0;
}

//-----------------------------------------------------------------------------
// Purpose: normalizes a resource path into the form the index is keyed by
// Input  : *pszPath -
//          *pszBuf  -
//          nBufSize - including the terminator
// Output : length written, 0 when empty or too long
//-----------------------------------------------------------------------------
size_t VPK_NormalizePath(const char* pszPath, char* pszBuf, size_t nBufSize)
{
	if (!pszPath || !nBufSize)
		return 0;

	size_t nLen = 0;

	while (*pszPath)
	{
		while (*pszPath == '/' || *pszPath == '\\')
			++pszPath;

		const char* const pszSegment = pszPath;
		while (*pszPath && *pszPath != '/' && *pszPath != '\\')
			++pszPath;

		const size_t nSegmentLen = static_cast<size_t>(pszPath - pszSegment);

		if (!nSegmentLen || (nSegmentLen == 1 && pszSegment[0] == '.'))
			continue;

		if (nSegmentLen == 2 && pszSegment[0] == '.' && pszSegment[1] == '.')
		{
			// Start of the last segment written so far.
			size_t nLast = nLen;
			while (nLast > 0 && pszBuf[nLast - 1] != '/')
				--nLast;

			const bool bLastIsParent = (nLen - nLast) == 2 && pszBuf[nLast] == '.' && pszBuf[nLast + 1] == '.';

			if (nLen > 0 && !bLastIsParent)
			{
				// Drop the last segment and its separator.
				nLen = nLast > 0 ? nLast - 1 : 0;
				continue;
			}
		}

		const size_t nNeeded = nSegmentLen + (nLen > 0 ? 1 : 0);
		if (nLen + nNeeded >= nBufSize)
			return 0;

		if (nLen > 0)
			pszBuf[nLen++] = '/';

		for (size_t i = 0; i < nSegmentLen; ++i)
			pszBuf[nLen++] = static_cast<char>(tolower(static_cast<unsigned char>(pszSegment[i])));
	}

	pszBuf[nLen] = '\0';
	return nLen;
}

//-----------------------------------------------------------------------------
// Purpose: case-insensitive wildcard match ('*' and '?')
//-----------------------------------------------------------------------------
bool VPK_WildcardMatch(std::string_view svPattern, std::string_view svName)
{
	size_t nPattern = 0;
	size_t nName = 0;
	size_t nStarPattern = std::string_view::npos;
	size_t nStarName = 0;

	while (nName < svName.size())
	{
		if (nPattern < svPattern.size() && svPattern[nPattern] == '*')
		{
			nStarPattern = nPattern++;
			nStarName = nName;
		}
		else if (nPattern < svPattern.size() && (svPattern[nPattern] == '?'
			|| tolower(static_cast<unsigned char>(svPattern[nPattern])) == tolower(static_cast<unsigned char>(svName[nName]))))
		{
			++nPattern;
			++nName;
		}
		else if (nStarPattern != std::string_view::npos)
		{
			// Let the last '*' take one more character.
			nPattern = nStarPattern + 1;
			nName = ++nStarName;
		}
		else
		{
			return false;
		}
	}

	while (nPattern < svPattern.size() && svPattern[nPattern] == '*')
		++nPattern;

	return nPattern == svPattern.size();
}

template <typename T>
static bool VPK_ReadTreeValue(const uint8*& pCursor, const uint8* const pEnd, T& value)
{
	if (static_cast<size_t>(pEnd - pCursor) < sizeof(value))
		return false;

	memcpy(&value, pCursor, sizeof(value));
	pCursor += sizeof(value);
	return true;
}

static bool VPK_ReadTreeString(const uint8*& pCursor, const uint8* const pEnd, std::string_view& svValue)
{
	const void* const pTerminator = memchr(pCursor, '\0', static_cast<size_t>(pEnd - pCursor));
	if (!pTerminator)
		return false;

	const uint8* const pStringEnd = static_cast<const uint8*>(pTerminator);
	svValue = std::string_view(reinterpret_cast<const char*>(pCursor), static_cast<size_t>(pStringEnd - pCursor));
	pCursor = pStringEnd + 1;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: parses the directory tree of a directory file
//
// Tree layout: nested lists of nul-terminated strings (extension, directory,
// file name), each list ended by an empty string. Per file: uint32 crc,
// uint16 preloadSize, uint16 packFileIndex, then chunk descriptors (uint32
// loadFlags, uint16 textureFlags, uint64 offset, uint64 compressedSize,
// uint64 uncompressedSize) each followed by uint16 0xFFFF (last) or a
// separator (0 in Titanfall 1 trees, the entry's archive index in Titanfall 2
// trees), then 'preloadSize' bytes. Anything after the tree must be zero.
//-----------------------------------------------------------------------------
bool VPK_ParseDirectoryFile(const std::filesystem::path& dirFile, uint32 nArchiveIndex,
	vector<VPKParsedEntry_t>& vecEntries, const VPKEntryMap_t* pSkip)
{
	ifstream stream(dirFile, std::ios::binary);
	if (!stream)
		return false;

	uint8 header[VPK_DIR_HEADER_SIZE];
	stream.read(reinterpret_cast<char*>(header), sizeof(header));
	if (!stream.good())
		return false;

	uint32 nMarker;
	uint32 nTreeSize;
	memcpy(&nMarker, header, sizeof(nMarker));
	memcpy(&nTreeSize, header + 8, sizeof(nTreeSize));

	if (nMarker != VPK_HEADER_MARKER || nTreeSize > static_cast<uint32>(INT32_MAX))
		return false;

	if (!nTreeSize)
		return true;

	vector<uint8> vecTree(nTreeSize);
	stream.read(reinterpret_cast<char*>(vecTree.data()), static_cast<std::streamsize>(vecTree.size()));
	if (!stream.good())
		return false;

	const size_t nFirstEntry = vecEntries.size();
	const uint8* pCursor = vecTree.data();
	const uint8* const pTreeEnd = pCursor + vecTree.size();

	std::string_view svExtension;
	std::string_view svDirectory;
	std::string_view svFileName;
	string svRawPath;
	char szPath[VPK_MAX_ENTRY_PATH];

	// Per kept entry: whether it is a studio model component. The visibility
	// of the kept entries is decided once the whole tree is read, because the
	// legacy class rule applies only to a tree that uses that encoding.
	vector<uint8> vecModelComponent;
	const string svDirFileName = VPK_LowerFileName(dirFile);
	const bool bLegacyClassName = VPK_EndsWith(svDirFileName, VPK_LEGACY_CLASS_TREE_MIA)
		|| VPK_EndsWith(svDirFileName, VPK_LEGACY_CLASS_TREE_NEST2);
	bool bHasLegacyClassChunk = false;

	const auto fail = [&vecEntries, nFirstEntry]()
	{
		vecEntries.resize(nFirstEntry);
		return false;
	};

	for (;;)
	{
		if (!VPK_ReadTreeString(pCursor, pTreeEnd, svExtension))
			return fail();

		if (svExtension.empty())
		{
			while (pCursor < pTreeEnd && *pCursor == 0)
				++pCursor;

			if (pCursor != pTreeEnd)
				return fail();

			const bool bLegacyClassTree = bLegacyClassName && bHasLegacyClassChunk;
			size_t nKept = nFirstEntry;

			for (size_t i = nFirstEntry; i < vecEntries.size(); ++i)
			{
				if (!VPK_IsEntryVisible(vecEntries[i].m_Entry.m_Chunks.front().m_nLoadFlags, bLegacyClassTree,
					vecModelComponent[i - nFirstEntry] != 0))
				{
					continue;
				}

				if (nKept != i)
					vecEntries[nKept] = std::move(vecEntries[i]);

				++nKept;
			}

			vecEntries.resize(nKept);
			return true;
		}

		for (;;)
		{
			if (!VPK_ReadTreeString(pCursor, pTreeEnd, svDirectory))
				return fail();

			if (svDirectory.empty())
				break;

			for (;;)
			{
				if (!VPK_ReadTreeString(pCursor, pTreeEnd, svFileName))
					return fail();

				if (svFileName.empty())
					break;

				svRawPath.clear();
				if (svDirectory != VPK_EMPTY_NAME)
				{
					svRawPath.append(svDirectory);
					svRawPath.push_back('/');
				}

				svRawPath.append(svFileName);
				if (svExtension != VPK_EMPTY_NAME)
				{
					svRawPath.push_back('.');
					svRawPath.append(svExtension);
				}

				const size_t nPathLen = VPK_NormalizePath(svRawPath.c_str(), szPath, sizeof(szPath));
				const std::string_view svPath(szPath, nPathLen);
				const bool bKeep = nPathLen > 0 && (!pSkip || pSkip->find(svPath) == pSkip->end());

				VPKParsedEntry_t parsed;
				uint16 nPreloadSize = 0;

				if (!VPK_ReadTreeValue(pCursor, pTreeEnd, parsed.m_nFileCRC)
					|| !VPK_ReadTreeValue(pCursor, pTreeEnd, nPreloadSize)
					|| !VPK_ReadTreeValue(pCursor, pTreeEnd, parsed.m_Entry.m_nPackFileIndex))
				{
					return fail();
				}

				for (;;)
				{
					VPKChunkDescriptor_t chunk;
					uint16 nChunkMarker = 0;

					if (!VPK_ReadTreeValue(pCursor, pTreeEnd, chunk.m_nLoadFlags)
						|| !VPK_ReadTreeValue(pCursor, pTreeEnd, chunk.m_nTextureFlags)
						|| !VPK_ReadTreeValue(pCursor, pTreeEnd, chunk.m_nPackFileOffset)
						|| !VPK_ReadTreeValue(pCursor, pTreeEnd, chunk.m_nCompressedSize)
						|| !VPK_ReadTreeValue(pCursor, pTreeEnd, chunk.m_nUncompressedSize)
						|| !VPK_ReadTreeValue(pCursor, pTreeEnd, nChunkMarker))
					{
						return fail();
					}

					if ((chunk.m_nLoadFlags & VPK_LOAD_FLAG_LEGACY_CLASS) != 0)
						bHasLegacyClassChunk = true;

					if (bKeep)
						parsed.m_Entry.m_Chunks.push_back(chunk);

					if (nChunkMarker == PACKFILEINDEX_END)
						break;

					// Between two chunks of an entry: Titanfall 1 trees write 0,
					// Titanfall 2 trees write the archive index of the next chunk,
					// which in every shipped tree is the entry's own archive (all
					// 1,657,738 R1 and 71,715 R2 entries checked). Chunks in
					// another archive than their entry's are not supported.
					if (nChunkMarker != PACKFILEINDEX_SEP && nChunkMarker != parsed.m_Entry.m_nPackFileIndex)
					{
						Warning(eDLL_T::FS, "VPK directory tree of '%s': entry '%s' continues in archive %u but starts in archive %u; chunks in another archive are not supported\n",
							VPK_PathToString(dirFile).c_str(), svRawPath.c_str(), static_cast<unsigned int>(nChunkMarker),
							static_cast<unsigned int>(parsed.m_Entry.m_nPackFileIndex));
						return fail();
					}
				}

				if (static_cast<size_t>(pTreeEnd - pCursor) < nPreloadSize)
					return fail();

				if (bKeep)
				{
					parsed.m_Path.assign(svPath);
					parsed.m_Entry.m_nArchiveIndex = nArchiveIndex;
					parsed.m_Entry.m_Preload.assign(pCursor, pCursor + nPreloadSize);
					vecEntries.push_back(std::move(parsed));
					vecModelComponent.push_back(VPK_IsStudioModelComponent(svExtension, svFileName) ? 1 : 0);
				}

				pCursor += nPreloadSize;
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: closes the pack files
//-----------------------------------------------------------------------------
CPackedStore::~CPackedStore()
{
	for (const auto& [nKey, hPack] : m_PackHandles)
		CloseHandle(static_cast<HANDLE>(hPack));
}

//-----------------------------------------------------------------------------
// Purpose: adds parsed entries; a path that is already indexed keeps its
//          earlier entry
//-----------------------------------------------------------------------------
void CPackedStore::AddParsedEntries(vector<VPKParsedEntry_t>& vecEntries)
{
	for (VPKParsedEntry_t& parsed : vecEntries)
		m_Entries.try_emplace(std::move(parsed.m_Path), std::move(parsed.m_Entry));
}

//-----------------------------------------------------------------------------
// Purpose: parses the archives [nBegin, nEnd) in parallel and merges them in
//          archive order, so the precedence does not depend on timing
//-----------------------------------------------------------------------------
void CPackedStore::ParseArchiveBatch(const size_t nBegin, const size_t nEnd)
{
	const size_t nArchiveCount = nEnd - nBegin;
	if (!nArchiveCount)
		return;

	vector<vector<VPKParsedEntry_t>> vecParsed(nArchiveCount);
	vector<uint8> vecSucceeded(nArchiveCount);
	std::atomic<size_t> nNext{ 0 };

	const VPKEntryMap_t* const pSkip = m_Entries.empty() ? nullptr : &m_Entries;

	const auto worker = [&]()
	{
		for (;;)
		{
			const size_t i = nNext.fetch_add(1, std::memory_order_relaxed);
			if (i >= nArchiveCount)
				return;

			const uint32 nArchiveIndex = static_cast<uint32>(nBegin + i);
			vecSucceeded[i] = VPK_ParseDirectoryFile(m_Archives[nArchiveIndex].m_Path, nArchiveIndex, vecParsed[i], pSkip);
		}
	};

	const size_t nAvailable = Max<size_t>(1, std::thread::hardware_concurrency());
	const size_t nWorkers = Min(nArchiveCount, Min(nAvailable, VPK_PARSE_MAX_WORKERS));

	vector<std::thread> vecThreads;
	vecThreads.reserve(nWorkers - 1);

	for (size_t i = 1; i < nWorkers; ++i)
		vecThreads.emplace_back(worker);

	worker();

	for (std::thread& thread : vecThreads)
		thread.join();

	for (size_t i = 0; i < nArchiveCount; ++i)
	{
		if (!vecSucceeded[i])
		{
			Warning(eDLL_T::FS, "VPK directory tree of '%s' is malformed; the archive is ignored\n",
				m_Archives[nBegin + i].m_Path.string().c_str());
			continue;
		}

		AddParsedEntries(vecParsed[i]);
	}
}

//-----------------------------------------------------------------------------
// Purpose: selected language, English fallback, then unprefixed archives;
//          excludes directory trees of unrelated languages
//-----------------------------------------------------------------------------
static int VPK_LanguagePriority(const string& svName, const std::string_view svLanguage)
{
	size_t nMarker = svName.find("client_");
	if (nMarker == string::npos)
		nMarker = svName.find(VPK_SERVER_MARKER);

	if (nMarker == string::npos || nMarker == 0)
		return 2;

	for (size_t i = 0; i < nMarker; ++i)
	{
		if (!isalpha(static_cast<unsigned char>(svName[i])))
			return 2;
	}

	const std::string_view svPrefix(svName.data(), nMarker);
	if (svPrefix == svLanguage)
		return 0;
	if (svPrefix == VPK_ENGLISH_PREFIX)
		return 1;
	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: indexes the directory files of one target in a 'vpk' directory
//-----------------------------------------------------------------------------
std::shared_ptr<CPackedStore> CPackedStore::CreateFromDirectory(const std::filesystem::path& vpkDir,
	EPackedStoreTargets target, std::string_view svLanguageName, VPKIndexStats_t* pStats)
{
	const ULONGLONG nStartTick = GetTickCount64();
	string svLanguage(svLanguageName);
	VPK_LowerInPlace(svLanguage);

	std::error_code error;
	std::filesystem::directory_iterator item(vpkDir, error);
	if (error)
		return nullptr;

	struct ArchiveCandidate_t
	{
		string m_Name;
		std::filesystem::path m_Path;
		int m_nLanguagePriority;
	};
	vector<ArchiveCandidate_t> vecDirFiles;

	for (const std::filesystem::directory_iterator end; !error && item != end; item.increment(error))
	{
		std::error_code typeError;
		if (!item->is_regular_file(typeError) || typeError)
			continue;

		string svName = VPK_LowerFileName(item->path());
		if (!VPK_EndsWith(svName, VPK_DIR_FILE_SUFFIX))
			continue;

		const int nPriority = VPK_LanguagePriority(svName, svLanguage);
		if (nPriority >= 0)
			vecDirFiles.push_back({ std::move(svName), item->path(), nPriority });
	}

	if (error)
		return nullptr;

	const auto isServer = [](const string& svName) { return svName.find(VPK_SERVER_MARKER) != string::npos; };

	const bool bClient = target == EPackedStoreTargets::STORE_TARGET_CLIENT;
	const bool bHasServerFiles = std::any_of(vecDirFiles.begin(), vecDirFiles.end(),
		[&isServer](const auto& file) { return isServer(file.m_Name); });
	const bool bHasClientFiles = std::any_of(vecDirFiles.begin(), vecDirFiles.end(),
		[&isServer](const auto& file) { return !isServer(file.m_Name); });

	bool bUseClient = bClient;
	if (!bClient)
	{
		std::error_code packError;
		const std::filesystem::path serverDeltaPack = vpkDir / VPK_DELTA_PACK_SERVER;
		const std::filesystem::path clientDeltaPack = vpkDir / VPK_DELTA_PACK_CLIENT;

		const bool bHasServerDeltaPack = std::filesystem::is_regular_file(serverDeltaPack, packError) && !packError
			&& std::filesystem::file_size(serverDeltaPack, packError) > 0 && !packError;

		packError.clear();
		const bool bHasClientDeltaPack = std::filesystem::is_regular_file(clientDeltaPack, packError) && !packError
			&& std::filesystem::file_size(clientDeltaPack, packError) > 0 && !packError;

		packError.clear();
		const bool bServerDeltaAliasesClient = bHasServerDeltaPack && bHasClientDeltaPack
			&& std::filesystem::equivalent(serverDeltaPack, clientDeltaPack, packError) && !packError;

		if (bHasClientFiles && (!bHasServerFiles || !bHasServerDeltaPack || bServerDeltaAliasesClient))
		{
			bUseClient = true;
			if (bHasServerFiles)
			{
				Warning(eDLL_T::FS, "VPK: %s is %s; falling back to client VPK archives\n",
					VPK_DELTA_PACK_SERVER,
					bServerDeltaAliasesClient ? "an alias of client_mp_delta_common" : "missing or empty");
			}
		}
	}

	if (bUseClient || bHasServerFiles)
	{
		vecDirFiles.erase(std::remove_if(vecDirFiles.begin(), vecDirFiles.end(),
			[&isServer, bUseClient](const auto& file) { return isServer(file.m_Name) == bUseClient; }), vecDirFiles.end());
	}

	std::sort(vecDirFiles.begin(), vecDirFiles.end(), [&isServer](const auto& left, const auto& right)
	{
		const string& l = left.m_Name;
		const string& r = right.m_Name;

		if (left.m_nLanguagePriority != right.m_nLanguagePriority)
			return left.m_nLanguagePriority < right.m_nLanguagePriority;

		// A server install may keep client archives beside the server ones.
		// The server set goes first as a whole, so a client common entry
		// cannot shadow a server map or server common entry.
		const bool bLeftServer = isServer(l);
		const bool bRightServer = isServer(r);
		if (bLeftServer != bRightServer)
			return bLeftServer;

		const bool bLeftCommon = l.find(VPK_COMMON_MARKER) != string::npos;
		const bool bRightCommon = r.find(VPK_COMMON_MARKER) != string::npos;
		if (bLeftCommon != bRightCommon)
			return bLeftCommon;

		return l < r;
	});

	std::shared_ptr<CPackedStore> pStore = std::make_shared<CPackedStore>();
	pStore->m_DeltaPackDir = vpkDir;
	pStore->m_Archives.reserve(vecDirFiles.size());

	uint64 nIndexedBytes = 0;
	for (const auto& file : vecDirFiles)
	{
		VPKArchiveStamp_t stamp;
		if (!VPKCache_GetArchiveStamp(file.m_Path, stamp))
			continue;

		nIndexedBytes += stamp.m_nSize;
		pStore->m_Archives.push_back(std::move(stamp));
	}

	// Changing language must not reuse the previous language's winning entries.
	const string svRootKey = VPKCache_GetRootKey(vpkDir) + (bUseClient ? "|client|" : "|server|") + svLanguage;
	const std::filesystem::path cachePath = VPKCache_GetPath(svRootKey);

	const bool bFromCache = VPKCache_Load(cachePath, svRootKey, pStore->m_Archives, pStore->m_Entries);
	bool bCacheStored = false;

	if (!bFromCache)
	{
		pStore->m_Entries.reserve(VPK_INDEX_RESERVE_ENTRIES);

		for (size_t nBegin = 0; nBegin < pStore->m_Archives.size(); nBegin += VPK_PARSE_BATCH_SIZE)
			pStore->ParseArchiveBatch(nBegin, Min(pStore->m_Archives.size(), nBegin + VPK_PARSE_BATCH_SIZE));

		bCacheStored = VPKCache_Store(cachePath, svRootKey, pStore->m_Archives, pStore->m_Entries);
	}

	// The cache and the scan both list entries by pack file; a missing pack
	// stops the game here instead of failing reads later.
	pStore->VerifyPackFiles();

	if (pStats)
	{
		pStats->m_nArchiveCount = pStore->m_Archives.size();
		pStats->m_nEntryCount = pStore->m_Entries.size();
		pStats->m_nIndexedBytes = nIndexedBytes;
		pStats->m_nElapsedMs = GetTickCount64() - nStartTick;
		pStats->m_bFromCache = bFromCache;
		pStats->m_bCacheStored = bCacheStored;
		pStats->m_CachePath = cachePath;
	}

	return pStore;
}

//-----------------------------------------------------------------------------
// Purpose: indexes one directory file
//-----------------------------------------------------------------------------
std::shared_ptr<CPackedStore> CPackedStore::CreateFromArchive(const std::filesystem::path& dirFile,
	const std::filesystem::path& deltaPackDir)
{
	VPKArchiveStamp_t stamp;
	if (!VPKCache_GetArchiveStamp(dirFile, stamp))
		return nullptr;

	vector<VPKParsedEntry_t> vecParsed;
	if (!VPK_ParseDirectoryFile(dirFile, 0, vecParsed))
		return nullptr;

	std::shared_ptr<CPackedStore> pStore = std::make_shared<CPackedStore>();
	pStore->m_DeltaPackDir = deltaPackDir.empty() ? dirFile.parent_path() : deltaPackDir;
	pStore->m_Archives.push_back(std::move(stamp));
	pStore->m_Entries.reserve(vecParsed.size());
	pStore->AddParsedEntries(vecParsed);

	return pStore;
}

//-----------------------------------------------------------------------------
// Purpose: finds the entry of a resource path
//-----------------------------------------------------------------------------
const VPKEntryBlock_t* CPackedStore::FindEntry(const char* pszPath) const
{
	char szPath[VPK_MAX_ENTRY_PATH];
	const size_t nPathLen = VPK_NormalizePath(pszPath, szPath, sizeof(szPath));

	if (!nPathLen)
		return nullptr;

	const auto it = m_Entries.find(std::string_view(szPath, nPathLen));
	return it != m_Entries.end() ? &it->second : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: gets the total size of an entry
//-----------------------------------------------------------------------------
bool CPackedStore::GetEntrySize(const VPKEntryBlock_t& entry, uint64& nSize)
{
	nSize = entry.m_Preload.size();

	for (const VPKChunkDescriptor_t& chunk : entry.m_Chunks)
	{
		if (chunk.m_nUncompressedSize > static_cast<uint64>(INT64_MAX) - nSize)
			return false;

		nSize += chunk.m_nUncompressedSize;
	}

	return true;
}

bool CPackedStore::GetFileSize(const char* pszPath, uint64& nSize) const
{
	const VPKEntryBlock_t* const pEntry = FindEntry(pszPath);
	return pEntry && GetEntrySize(*pEntry, nSize);
}

//-----------------------------------------------------------------------------
// Purpose: builds the per-directory listings from the entry paths
//-----------------------------------------------------------------------------
void CPackedStore::BuildListings() const
{
	m_Listings.reserve(m_Entries.size() / 8 + 1);
	m_Listings.try_emplace(string());

	for (const auto& [svPath, entry] : m_Entries)
	{
		const size_t nSlash = svPath.rfind('/');
		std::string_view svDir = nSlash == string::npos ? std::string_view() : std::string_view(svPath).substr(0, nSlash);
		const std::string_view svFile = nSlash == string::npos ? std::string_view(svPath) : std::string_view(svPath).substr(nSlash + 1);

		auto it = m_Listings.find(svDir);
		bool bNewDir = false;

		if (it == m_Listings.end())
		{
			it = m_Listings.try_emplace(string(svDir)).first;
			bNewDir = true;
		}

		it->second.m_Files.emplace_back(svFile);

		// A directory seen for the first time is registered with its parent,
		// and so on up to the first directory that is already known.
		while (bNewDir && !svDir.empty())
		{
			const size_t nParentSlash = svDir.rfind('/');
			const std::string_view svParent = nParentSlash == std::string_view::npos ? std::string_view() : svDir.substr(0, nParentSlash);
			const std::string_view svLeaf = nParentSlash == std::string_view::npos ? svDir : svDir.substr(nParentSlash + 1);

			auto parent = m_Listings.find(svParent);
			bNewDir = parent == m_Listings.end();

			if (bNewDir)
				parent = m_Listings.try_emplace(string(svParent)).first;

			parent->second.m_Dirs.emplace_back(svLeaf);
			svDir = svParent;
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: lists the files and subdirectories of a directory
//-----------------------------------------------------------------------------
void CPackedStore::FindFiles(const char* pszDirectory, const char* pszPattern,
	vector<string>& vecFiles, vector<string>* pvecDirs) const
{
	if (!pszPattern || !pszPattern[0])
		return;

	std::call_once(m_ListingsOnce, [this]() { BuildListings(); });

	char szDir[VPK_MAX_ENTRY_PATH];
	size_t nDirLen = 0;

	if (pszDirectory && pszDirectory[0])
	{
		nDirLen = VPK_NormalizePath(pszDirectory, szDir, sizeof(szDir));

		// A directory that normalizes to nothing but was not empty ('.', '/')
		// is the root; one that does not fit has no listing.
		if (!nDirLen && strlen(pszDirectory) >= sizeof(szDir))
			return;
	}

	const auto it = m_Listings.find(std::string_view(szDir, nDirLen));
	if (it == m_Listings.end())
		return;

	const std::string_view svPattern(pszPattern);

	for (const string& svFile : it->second.m_Files)
	{
		if (VPK_WildcardMatch(svPattern, svFile))
			vecFiles.push_back(svFile);
	}

	if (pvecDirs)
	{
		for (const string& svDir : it->second.m_Dirs)
		{
			if (VPK_WildcardMatch(svPattern, svDir))
				pvecDirs->push_back(svDir);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: removes a language prefix ('english', 'french', ...) from the stem
//          of a directory file; pack files are shared between languages
//-----------------------------------------------------------------------------
static wstring VPK_StripLanguagePrefix(const wstring& svStem)
{
	size_t nMarker = wstring::npos;

	for (const wchar_t* const pwszMarker : { L"client_", L"server_" })
	{
		const size_t nFound = svStem.find(pwszMarker);
		if (nFound < nMarker)
			nMarker = nFound;
	}

	if (nMarker == wstring::npos || nMarker == 0)
		return svStem;

	for (size_t i = 0; i < nMarker; ++i)
	{
		if (!iswalpha(svStem[i]))
			return svStem;
	}

	return svStem.substr(nMarker);
}

//-----------------------------------------------------------------------------
// Purpose: gets the pack file an entry's chunks live in
//-----------------------------------------------------------------------------
bool CPackedStore::GetPackFilePath(const VPKEntryBlock_t& entry, std::filesystem::path& packFile) const
{
	if (entry.m_nArchiveIndex >= m_Archives.size())
		return false;

	const std::filesystem::path& dirFile = m_Archives[entry.m_nArchiveIndex].m_Path;
	const string svLowerName = VPK_LowerFileName(dirFile);

	if (entry.m_nPackFileIndex == VPK_DELTA_PACK_INDEX)
	{
		const bool bServer = svLowerName.find(VPK_SERVER_MARKER) != string::npos;
		packFile = m_DeltaPackDir / (bServer ? VPK_DELTA_PACK_SERVER : VPK_DELTA_PACK_CLIENT);
		return true;
	}

	if (!VPK_EndsWith(svLowerName, VPK_DIR_SUFFIX))
		return false;

	if (svLowerName.find(VPK_SINGLE_CHUNK_MARKER) != string::npos)
	{
		packFile = dirFile;
		return true;
	}

	wstring svStem = dirFile.filename().wstring();
	svStem.resize(svStem.size() - (sizeof(VPK_DIR_SUFFIX) - 1));

	wchar_t wszSuffix[16];
	swprintf(wszSuffix, _countof(wszSuffix), L"_%03u.vpk", static_cast<unsigned int>(entry.m_nPackFileIndex));

	// Stock pack files carry no language prefix; a pack file named after the
	// whole directory file is accepted when that one does not exist.
	const wstring svStripped = VPK_StripLanguagePrefix(svStem);
	if (svStripped != svStem)
	{
		std::filesystem::path stripped = dirFile.parent_path() / (svStripped + wszSuffix);
		std::error_code error;

		if (std::filesystem::is_regular_file(stripped, error))
		{
			packFile = std::move(stripped);
			return true;
		}
	}

	packFile = dirFile.parent_path() / (svStem + wszSuffix);
	return true;
}
