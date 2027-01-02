//===========================================================================//
//
// Purpose: Makes the game's filesystem serve R1Delta content. The game only
//          knows loose files and the Nexon '.pkg' fileset; these hooks add
//          the loose file overrides of the mod directory and of addons, and
//          the Respawn VPK archives.
//
// A file that is opened for reading is looked up in this order:
//   1. required SDK platform overlays, then enabled loose addons in list order
//   2. enabled addon archives in mount order, then ordinary loose mod content
//   3. the game's own search paths
//   4. the base VPK archives in '<root>\vpk'
//   5. the preview pictures of addons (filesystem/addonimage.h) and the files
//      the SDK makes at run time (filesystem/runtimefiles.h), in memory
//   6. retained, content-addressed shaders built from an enabled addon pack
//      (materialsystem/shaderpacks.h)
//   7. converted Titanfall 2 assets, read by their owning subsystems
//
//===========================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "launcher/launcher.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/addonimage.h"
#include "filesystem/addonmanager.h"
#include "filesystem/runtimefiles.h"
#include "filesystem/filecache.h"
#include "filesystem/vpkfilehandle.h"
#include "filesystem/vpkmount.h"
#include "filesystem/memoryfilehandle.h"
#include "filesystem/kv_merge.h"
#include "filesystem/r2cache.h"
#include "filesystem/titanfall2_install.h"
#include "filesystem/r5provider.h"
#include "engine/modelloader.h"
#include "datacache/mdlcache.h"
#include "materialsystem/cmaterialsystem.h"
#include "particles/particles.h"
#include "game/client/mapoverview.h"
#include "game/client/cockpit_screen_fix.h"
#include "game/client/soundscape_system.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "materialsystem/shaderpacks.h"
#include "codecs/voice_opus.h"
#include "security/guard.h"
#include <deque>
#include <mutex>
#include <unordered_set>
#include <unordered_map>

IFileSystem *g_pFullFileSystem = nullptr;

inline int(*v_CFileSystem_Stdio__Init)(CFileSystem_Stdio* thisp);


constexpr wchar_t FILESYSTEM_MOD_DIR[] = L"r1delta";
constexpr wchar_t FILESYSTEM_VPK_DIR[] = L"vpk";

constexpr char FILESYSTEM_VSCRIPTS_DIR[] = "scripts\\vscripts\\";
constexpr char FILESYSTEM_SCRIPT_EXTENSION[] = ".nut";

// The game asks for its playlist under this name; R1Delta content has it
// under the Titanfall name.
constexpr char FILESYSTEM_TFO_PLAYLISTS[] = "tfoplaylists.txt";
constexpr char FILESYSTEM_PLAYLISTS[] = "playlists.txt";

// The ban list files the SDK writes ('BanList_WriteUserFile' and
// 'BanList_WriteIPFile' in engine/sv_filter.cpp: '<mod>\cfg\<file>'),
// as the loose file index keys them (lowercase, '\' separators).
constexpr char FILESYSTEM_BAN_LIST_USERS[] = "cfg\\banned_user.cfg";
constexpr char FILESYSTEM_BAN_LIST_IPS[] = "cfg\\banned_ip.cfg";

// The hardware level table the material system reads at startup
// ('dxsupport.cfg', path ID GAME; materialsystem_dx11.dll+0x5BA60): video
// memory, CPU and GPU buckets that pick gpu_mem_level, gpu_level, cpu_level
// and mem_level for an auto-generated video config. TFO kept it in its
// packed fileset, which is not mounted; the Titanfall installation has it as
// 'bin\dxsupport.cfg', where the 2015 engine reads it. Without the table every
// level keeps its convar default and gpu_mem_level 0 gives mat_picmip 4.
constexpr char FILESYSTEM_DXSUPPORT[] = "dxsupport.cfg";
constexpr wchar_t FILESYSTEM_DXSUPPORT_INSTALL_PATH[] = L"bin\\dxsupport.cfg";

// Value the filesystem returns for the size of a file it does not have.
constexpr int64 FILESYSTEM_INVALID_SIZE = -1;

// '<root>\r1delta\' in the system code page, as given and in lowercase.
static string s_svModRoot;
static string s_svModRootLower;

// '<content>\bin\dxsupport.cfg' in the system code page.
static string s_svDxSupportPath;

//-----------------------------------------------------------------------------
// Purpose: tells whether an open mode only reads
//-----------------------------------------------------------------------------
bool FileSystem_IsReadOnlyOpen(const char* pszOptions)
{
	if (!pszOptions)
		return false;

	bool bReads = false;

	for (const char* p = pszOptions; *p; ++p)
	{
		const char c = static_cast<char>(tolower(static_cast<unsigned char>(*p)));

		if (c == 'w' || c == 'a' || c == '+')
			return false;

		if (c == 'r')
			bReads = true;
	}

	return bReads;
}

//-----------------------------------------------------------------------------
// Purpose: gets the name of a file relative to the game's content roots
// Input  : *pszFileName - as passed to the filesystem
//          *pszBuf      - receives the name with '\' separators
// Output : the relative name inside 'pszBuf'; null for an absolute path that
//          is not below the mod directory and for a name that does not fit
//-----------------------------------------------------------------------------
static const char* FileSystem_GetRelativeName(const char* pszFileName, char* pszBuf, const size_t nBufSize)
{
	// A drive path may arrive with extra leading separators.
	while ((pszFileName[0] == '/' || pszFileName[0] == '\\') && (pszFileName[1] == '/' || pszFileName[1] == '\\')
		&& pszFileName[2] && pszFileName[3] == ':')
	{
		++pszFileName;
	}

	// The Source '//<pathid>/<file>' form names the search path a file is read
	// from ('//MOD/cfg/banned_user.cfg'); the loose file index is keyed by the
	// plain relative path. Only forward slashes introduce it: a UNC path starts
	// with backslashes and is not relative to anything.
	if (pszFileName[0] == '/' && pszFileName[1] == '/' && pszFileName[2] != '/' && pszFileName[2] != '\\')
	{
		const char* pszAfterPathID = pszFileName + 2;

		while (*pszAfterPathID && *pszAfterPathID != '/' && *pszAfterPathID != '\\')
			++pszAfterPathID;

		if (*pszAfterPathID)
			pszFileName = pszAfterPathID + 1;
	}

	size_t nLen = 0;
	for (; pszFileName[nLen]; ++nLen)
	{
		if (nLen + 1 >= nBufSize)
			return nullptr;

		pszBuf[nLen] = pszFileName[nLen] == '/' ? '\\' : pszFileName[nLen];
	}

	pszBuf[nLen] = '\0';

	if (!nLen || pszBuf[0] == '\\')
		return nullptr;

	if (pszBuf[1] != ':')
		return pszBuf;

	const size_t nRootLen = s_svModRootLower.size();
	if (!nRootLen || nLen <= nRootLen || _strnicmp(pszBuf, s_svModRootLower.c_str(), nRootLen) != 0)
		return nullptr;

	return pszBuf + nRootLen;
}

//-----------------------------------------------------------------------------
// Purpose: finds a newly written playlist not yet present in the loose index
//-----------------------------------------------------------------------------
static bool FileSystem_ResolvePlaylists(char* pszResolved, const size_t nResolvedSize)
{
	// The mod's file stays available when the loose file index has no entry
	// for it yet (it was created after the last scan).
	if (snprintf(pszResolved, nResolvedSize, "%s%s", s_svModRoot.c_str(), FILESYSTEM_PLAYLISTS) >= static_cast<int>(nResolvedSize))
		return false;

	const DWORD nAttributes = GetFileAttributesA(pszResolved);
	return nAttributes != INVALID_FILE_ATTRIBUTES && !(nAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

//-----------------------------------------------------------------------------
// Purpose: resolves the ban list files to the mod directory
//
// The SDK writes them to '<mod>\cfg' and 'exec banned_user' must read the same
// files back; otherwise the copy in the game's own 'cfg' directory, which the
// native search order lists first, shadows them and bans would not survive a
// restart. The disk is asked instead of the loose file index because the file
// may have been written after the last index.
//-----------------------------------------------------------------------------
static bool FileSystem_ResolveBanList(const std::string_view svName, char* pszResolved, const size_t nResolvedSize)
{
	if (svName != FILESYSTEM_BAN_LIST_USERS && svName != FILESYSTEM_BAN_LIST_IPS)
		return false;

	const int nLen = snprintf(pszResolved, nResolvedSize, "%s%.*s", s_svModRoot.c_str(), static_cast<int>(svName.size()), svName.data());

	if (nLen < 0 || static_cast<size_t>(nLen) >= nResolvedSize)
		return false;

	const DWORD nAttributes = GetFileAttributesA(pszResolved);
	return nAttributes != INVALID_FILE_ATTRIBUTES && !(nAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

//-----------------------------------------------------------------------------
// Purpose: resolves the hardware level table to the installation's copy
//-----------------------------------------------------------------------------
static bool FileSystem_ResolveDxSupport(const std::string_view svName, char* pszResolved, const size_t nResolvedSize)
{
	if (svName != FILESYSTEM_DXSUPPORT || s_svDxSupportPath.empty())
		return false;

	const DWORD nAttributes = GetFileAttributesA(s_svDxSupportPath.c_str());

	if (nAttributes == INVALID_FILE_ATTRIBUTES || (nAttributes & FILE_ATTRIBUTE_DIRECTORY))
		return false;

	return strncpy_s(pszResolved, nResolvedSize, s_svDxSupportPath.c_str(), _TRUNCATE) == 0;
}

enum class FileSystemFileSource_t
{
	MISSING,
	LOOSE,
	ADDON_ARCHIVE,
};

struct FileSystemResolvedFile_t
{
	char m_Path[MAX_PATH];
	uint64 m_nPackedSize = 0;
	std::unique_ptr<CPackedStoreFile> m_pPackedFile;
};

//-----------------------------------------------------------------------------
// Purpose: resolves one canonical name, keeping SDK overlays authoritative
//          while both loose and archived addons override ordinary mod content
//-----------------------------------------------------------------------------
static FileSystemFileSource_t FileSystem_ResolveReadCandidate(const std::string_view svName,
	FileSystemResolvedFile_t& file, const bool bOpenArchive)
{
	CModFileCache& cache = ModFileCache();
	if (cache.Resolve(svName, file.m_Path, sizeof(file.m_Path), ModFileScope_t::OVERRIDES))
		return FileSystemFileSource_t::LOOSE;

	// Candidate names are terminated stack buffers. Only opens create a packed
	// handle; existence, size and full-path queries just consult the index.
	if (bOpenArchive)
		file.m_pPackedFile = VPKMount_OpenAddonFile(svName.data());
	const bool bPacked = bOpenArchive ? file.m_pPackedFile != nullptr
		: VPKMount_GetAddonFileSize(svName.data(), file.m_nPackedSize);
	if (bPacked)
	{
		memcpy(file.m_Path, svName.data(), svName.size());
		file.m_Path[svName.size()] = '\0';
		return FileSystemFileSource_t::ADDON_ARCHIVE;
	}

	if (cache.Resolve(svName, file.m_Path, sizeof(file.m_Path), ModFileScope_t::BASE)
		|| FileSystem_ResolveDxSupport(svName, file.m_Path, sizeof(file.m_Path))
		|| (svName == FILESYSTEM_PLAYLISTS && FileSystem_ResolvePlaylists(file.m_Path, sizeof(file.m_Path))))
		return FileSystemFileSource_t::LOOSE;

	return FileSystemFileSource_t::MISSING;
}

//-----------------------------------------------------------------------------
// Purpose: resolves indexed loose files and addon archives using one policy
//
// Script aliases use the same source order as canonical names; archived
// replacements must not fall through to an ordinary loose CORE script.
//-----------------------------------------------------------------------------
static FileSystemFileSource_t FileSystem_ResolveRead(const char* pszRelative,
	FileSystemResolvedFile_t& file, const bool bOpenArchive = false)
{
	char szName[MODFILE_MAX_PATH];
	const size_t nNameLen = CModFileCache::NormalizePath(pszRelative, szName, sizeof(szName));
	if (!nNameLen)
		return FileSystemFileSource_t::MISSING;

	const std::string_view svName(szName, nNameLen);

	// Bans are SDK-owned writable state, not addon replacement content.
	if (svName == FILESYSTEM_BAN_LIST_USERS || svName == FILESYSTEM_BAN_LIST_IPS)
		return FileSystem_ResolveBanList(svName, file.m_Path, sizeof(file.m_Path))
			? FileSystemFileSource_t::LOOSE : FileSystemFileSource_t::MISSING;

	FileSystemFileSource_t source = FileSystem_ResolveReadCandidate(svName, file, bOpenArchive);
	if (source != FileSystemFileSource_t::MISSING)
		return source;

	const size_t nSeparator = svName.rfind('\\');
	const size_t nDot = svName.rfind('.');
	const bool bHasExtension = nDot != std::string_view::npos && (nSeparator == std::string_view::npos || nDot > nSeparator);
	char szCandidate[MODFILE_MAX_PATH];

	if (!bHasExtension)
	{
		const int nLen = snprintf(szCandidate, sizeof(szCandidate), "%s%s", szName, FILESYSTEM_SCRIPT_EXTENSION);
		if (nLen > 0 && static_cast<size_t>(nLen) < sizeof(szCandidate))
		{
			source = FileSystem_ResolveReadCandidate(std::string_view(szCandidate, static_cast<size_t>(nLen)), file, bOpenArchive);
			if (source != FileSystemFileSource_t::MISSING)
				return source;
		}
	}

	if (!svName.starts_with(FILESYSTEM_VSCRIPTS_DIR))
	{
		int nLen = snprintf(szCandidate, sizeof(szCandidate), "%s%s", FILESYSTEM_VSCRIPTS_DIR, szName);
		if (nLen > 0 && static_cast<size_t>(nLen) < sizeof(szCandidate))
		{
			source = FileSystem_ResolveReadCandidate(std::string_view(szCandidate, static_cast<size_t>(nLen)), file, bOpenArchive);
			if (source != FileSystemFileSource_t::MISSING)
				return source;
		}

		if (!bHasExtension)
		{
			nLen = snprintf(szCandidate, sizeof(szCandidate), "%s%s%s", FILESYSTEM_VSCRIPTS_DIR, szName, FILESYSTEM_SCRIPT_EXTENSION);
			if (nLen > 0 && static_cast<size_t>(nLen) < sizeof(szCandidate))
				return FileSystem_ResolveReadCandidate(std::string_view(szCandidate, static_cast<size_t>(nLen)), file, bOpenArchive);
		}
	}
	if (svName == FILESYSTEM_TFO_PLAYLISTS)
		return FileSystem_ResolveReadCandidate(FILESYSTEM_PLAYLISTS, file, bOpenArchive);
	return FileSystemFileSource_t::MISSING;
}

static IFileHandle* FileSystem_CreateVPKHandle(std::unique_ptr<CPackedStoreFile> pFile, const char* const pszOptions)
{
	if (!pFile)
		return nullptr;

	// The same typing the filesystem gives its own packed file handles.
	const int nType = strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CVPKFileHandle(std::move(pFile), nType);
}

//-----------------------------------------------------------------------------
// Purpose: per-key KV overrides ('overrides/<target>' in enabled addons)
//
// The file served is the target resolved normally (loose/archived addon or
// base content) with every enabled addon's patch for the target merged per
// key. The result is cached for the addon revision and handed out as a
// virtual in-memory file handle, so the game reads the merged content without
// changing any file on disk.
//-----------------------------------------------------------------------------
constexpr size_t FILESYSTEM_KV_OVERRIDE_MAX_BASE_SIZE = 16 * 1024 * 1024;

static bool FileSystem_GetKvOverrideTarget(const char* const pszRelative, std::string& svTarget)
{
	char szName[MODFILE_MAX_PATH];
	const size_t nNameLen = CModFileCache::NormalizePath(pszRelative, szName, sizeof(szName));
	return nNameLen && KvMerge::CanonicalTarget(std::string_view(szName, nNameLen), svTarget);
}

static bool FileSystem_ReadHandleText(IFileHandle* const pFile, const size_t nMaxSize, std::string& svText)
{
	if (!pFile)
		return false;

	const int64 nSize = pFile->Size();
	bool bOk = nSize >= 0 && static_cast<uint64>(nSize) <= nMaxSize;

	if (bOk)
	{
		svText.resize(static_cast<size_t>(nSize));
		bOk = nSize == 0 || pFile->Read(svText.data(), nSize, nSize) == nSize;
	}

	g_pFullFileSystem->Close(pFile);
	return bOk;
}

static bool FileSystem_ReadPackedText(const CPackedStoreFile* const pFile, const size_t nMaxSize, std::string& svText)
{
	if (!pFile)
		return false;

	const uint64 nSize = pFile->Size();
	if (!nSize || nSize > nMaxSize)
		return false;

	svText.resize(static_cast<size_t>(nSize));
	return const_cast<CPackedStoreFile*>(pFile)->Read(svText.data(), static_cast<int64>(nSize)) == static_cast<int64>(nSize);
}

// Reads the non-addon base target content without applying the override layer.
static bool FileSystem_ReadKvNonAddonBase(CBaseFileSystem* const thisp, const std::string& svTarget,
	const char* const pszPathID, std::string& svText)
{
	IFileHandle* const pNative = v_CBaseFileSystem__OpenEx(thisp, svTarget.c_str(), "rb", 0, pszPathID, nullptr);
	if (FileSystem_ReadHandleText(pNative, FILESYSTEM_KV_OVERRIDE_MAX_BASE_SIZE, svText))
		return true;

	const std::unique_ptr<CPackedStoreFile> pBase = VPKMount_OpenBaseFile(svTarget.c_str());
	if (pBase && FileSystem_ReadPackedText(pBase.get(), FILESYSTEM_KV_OVERRIDE_MAX_BASE_SIZE, svText))
		return true;

	return false;
}

struct KvOverrideCacheEntry_t
{
	uint64 m_nRevision = 0;
	bool m_bKnown = false;
	FileBytes_t m_pBytes;
};

static std::mutex s_KvOverrideMutex;
static std::unordered_map<std::string, KvOverrideCacheEntry_t> s_KvOverrideCache;
// A base file resolved while building an override may pass through the open
// size/exists hooks again for the same target; serve it unmodified then.
static thread_local bool s_bResolvingKvOverride = false;

static FileBytes_t FileSystem_GetKvOverrideBytes(CBaseFileSystem* const thisp, const std::string& svTarget, const char* const pszPathID)
{
	if (s_bResolvingKvOverride)
		return nullptr;

	const uint64 nRevBefore = Addons_GetRevision();
	std::string svCacheKey;
	if (pszPathID && *pszPathID)
	{
		svCacheKey.assign(pszPathID);
		for (char& c : svCacheKey)
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	}
	svCacheKey.push_back('\n');
	svCacheKey += svTarget;

	{
		std::lock_guard<std::mutex> lock(s_KvOverrideMutex);
		const auto it = s_KvOverrideCache.find(svCacheKey);
		if (it != s_KvOverrideCache.end() && it->second.m_bKnown && it->second.m_nRevision == nRevBefore)
			return it->second.m_pBytes;
	}

	struct ResolveGuard_t
	{
		ResolveGuard_t() : m_bPrevious(s_bResolvingKvOverride) { s_bResolvingKvOverride = true; }
		~ResolveGuard_t() { s_bResolvingKvOverride = m_bPrevious; }
		bool m_bPrevious;
	} resolveGuard;

	std::string svAddonFullBase;
	bool bHasAddonFullBase = false;
	std::vector<std::string> vecPatches;
	FileBytes_t pBytes;

	if (Addons_CollectKvLayers(svTarget.c_str(), svAddonFullBase, bHasAddonFullBase, vecPatches))
	{
		std::string svBase;
		if (bHasAddonFullBase)
			svBase = std::move(svAddonFullBase);
		else
			FileSystem_ReadKvNonAddonBase(thisp, svTarget, pszPathID, svBase);

		std::string svMerged;
		std::string svError;

		if (KvMerge::Apply(svBase, vecPatches, svMerged, svError))
			pBytes = std::make_shared<const std::vector<uint8>>(svMerged.begin(), svMerged.end());
		else
			Warning(eDLL_T::FS, "KV override for '%s' could not be applied: %s; the unmodified file is used.\n",
				svTarget.c_str(), svError.c_str());
	}

	// Only cache if the addon revision did not advance while we were reading/merging.
	if (Addons_GetRevision() == nRevBefore)
	{
		std::lock_guard<std::mutex> lock(s_KvOverrideMutex);
		KvOverrideCacheEntry_t& entry = s_KvOverrideCache[svCacheKey];
		entry.m_nRevision = nRevBefore;
		entry.m_bKnown = true;
		entry.m_pBytes = pBytes;
	}
	return pBytes;
}

static IFileHandle* FileSystem_OpenKvOverrideFile(CBaseFileSystem* const thisp, const std::string& svTarget,
	const char* const pszOptions, const char* const pszPathID)
{
	const FileBytes_t pBytes = FileSystem_GetKvOverrideBytes(thisp, svTarget, pszPathID);
	if (!pBytes)
		return nullptr;

	const int nType = pszOptions && strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CMemoryFileHandle(pBytes, nType);
}

//-----------------------------------------------------------------------------
// Purpose: runtime patch for stock Ogre cockpit assets (no CORE binary edits)
//-----------------------------------------------------------------------------
static IFileHandle* FileSystem_OpenCockpitPatchedAsset(CBaseFileSystem* const thisp,
	const char* const pszFileName, const char* const pszRelative,
	const char* const pszOptions, const char* const pszPathID)
{
	if (IsDedicated() || !pszRelative || !CockpitScreen_IsPatchedStockAsset(pszRelative))
		return nullptr;

	char szNorm[MODFILE_MAX_PATH];
	const size_t nNormLen = CModFileCache::NormalizePath(pszRelative, szNorm, sizeof(szNorm));
	if (!nNormLen)
		return nullptr;

	const std::string svKey(szNorm, nNormLen);
	static std::mutex s_CockpitAssetMutex;
	static std::unordered_map<std::string, FileBytes_t> s_CockpitAssetCache;

	FileBytes_t pCached;
	{
		std::lock_guard<std::mutex> lock(s_CockpitAssetMutex);
		const auto it = s_CockpitAssetCache.find(svKey);
		if (it != s_CockpitAssetCache.end())
			pCached = it->second;
	}

	if (!pCached)
	{
		std::vector<uint8> vecBytes;
		bool bRead = false;

		if (IFileHandle* const pNative = v_CBaseFileSystem__OpenEx(thisp, pszFileName, "rb", 0, pszPathID, nullptr))
		{
			const int64 nSize = pNative->Size();
			if (nSize > 0 && nSize <= static_cast<int64>(FILESYSTEM_KV_OVERRIDE_MAX_BASE_SIZE))
			{
				vecBytes.resize(static_cast<size_t>(nSize));
				bRead = pNative->Read(vecBytes.data(), nSize, nSize) == nSize;
			}
			g_pFullFileSystem->Close(pNative);
		}
		else if (const std::unique_ptr<CPackedStoreFile> pBase = VPKMount_OpenBaseFile(pszRelative))
		{
			const uint64 nSize = pBase->Size();
			if (nSize > 0 && nSize <= FILESYSTEM_KV_OVERRIDE_MAX_BASE_SIZE)
			{
				vecBytes.resize(static_cast<size_t>(nSize));
				bRead = const_cast<CPackedStoreFile*>(pBase.get())->Read(vecBytes.data(), static_cast<int64>(nSize)) == static_cast<int64>(nSize);
			}
		}

		if (bRead && CockpitScreen_PatchStockAsset(svKey, vecBytes))
			pCached = std::make_shared<const std::vector<uint8>>(std::move(vecBytes));

		std::lock_guard<std::mutex> lock(s_CockpitAssetMutex);
		if (pCached)
			s_CockpitAssetCache[svKey] = pCached;
	}

	if (!pCached)
		return nullptr;

	const int nType = pszOptions && strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CMemoryFileHandle(pCached, nType);
}

//-----------------------------------------------------------------------------
// Purpose: the '.pkg' fileset is not part of R1Delta content; it stays
//          unmounted and the hooks below serve the files
//-----------------------------------------------------------------------------
DECLARE_HOOK(FileSystem_InitPackedFileSet, "filesystem_stdio.dll + 0x7A90 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D A8 18 FD FF FF",
	[](auto&, void* /*pContext*/) -> int
{
	return 1;
});

//-----------------------------------------------------------------------------
// Purpose: with nothing mounted the fileset has no file. The original still
//          converts and hashes the path several times to find that out, on
//          every open, size and existence query of the filesystem.
//-----------------------------------------------------------------------------
DECLARE_HOOK(FileSystem_PackedFileSetExists, "filesystem_stdio.dll + 0xCED0 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D A8 F8 FD FF FF",
	[](auto&, void* /*pContext*/, void* /*pwszPath*/, const char* /*pszPathID*/) -> bool
{
	return false;
});

// The first Init runs before engine.dll is loaded. Match engine+0x27E860's
// startup input and OS default; the engine retains validation of -language.
static const char* FileSystem_GetStartupLanguage()
{
	const char* const pszLanguage = CommandLine()->ParmValue("-language", nullptr);
	if (pszLanguage)
		return pszLanguage;

	return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_KOREAN ? "korean" : "english";
}

//-----------------------------------------------------------------------------
// Purpose: sets up the content sources when the game initializes its
//          filesystem
//-----------------------------------------------------------------------------
int CFileSystem_Stdio::Init(CFileSystem_Stdio* thisp)
{
	static bool s_bInitialized = false;

	if (!s_bInitialized)
	{
		s_bInitialized = true;
		g_pFullFileSystem = thisp;

		const std::filesystem::path rootDir(Launcher_GetRootDir());
		const std::filesystem::path modDir = rootDir / FILESYSTEM_MOD_DIR;

		s_svModRoot = VPK_PathToString(modDir) + '\\';
		s_svModRootLower = s_svModRoot;
		for (char& c : s_svModRootLower)
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

		ModFileCache().Start(modDir);
		s_svDxSupportPath = VPK_PathToString(std::filesystem::path(Launcher_GetContentDir()) / FILESYSTEM_DXSUPPORT_INSTALL_PATH);
		VPKMount_SetBase(std::filesystem::path(Launcher_GetContentDir()) / FILESYSTEM_VPK_DIR,
			IsDedicated() ? EPackedStoreTargets::STORE_TARGET_SERVER : EPackedStoreTargets::STORE_TARGET_CLIENT,
			FileSystem_GetStartupLanguage());

		// The index is built while the game goes on initializing; the first
		// lookup waits for it.
		std::thread([]() { VPKMount_GetBase(); }).detach();
	}

	return v_CFileSystem_Stdio__Init(thisp);
}

// The send table stream file the engine reads and writes ('cfg/client/st_data.bin'),
// as the loose file index keys it, and where a write of it goes.
constexpr char FILESYSTEM_SENDTABLE_FILE[] = "cfg\\client\\st_data.bin";
constexpr char FILESYSTEM_SENDTABLE_WRITE_FILE[] = "cfg\\client\\st_data.engine.bin";

const std::string& FileSystem_GetModRoot()
{
	return s_svModRoot;
}

//-----------------------------------------------------------------------------
// Purpose: resolves a write of the send table stream file to the mod directory
//
// 'sv_writeSendTableStreamFile' writes 'cfg/client/st_data.bin' to the first
// directory of the game search path, which is the Titanfall installation's own
// 'r1\cfg\client' (it holds the 2015 game's tables). The file goes to
// '<mod>\cfg\client\st_data.engine.bin' instead: the engine writes a layout
// its own loader does not read, so it is not the file the game loads
// (engine/client/cl_main.cpp).
//-----------------------------------------------------------------------------
static bool FileSystem_ResolveSendTableWrite(const char* pszFileName, char* pszResolved, const size_t nResolvedSize)
{
	char szName[MAX_PATH];
	const char* const pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));

	if (!pszRelative || s_svModRoot.empty() || _stricmp(pszRelative, FILESYSTEM_SENDTABLE_FILE) != 0)
		return false;

	const int nLen = snprintf(pszResolved, nResolvedSize, "%s%s", s_svModRoot.c_str(), FILESYSTEM_SENDTABLE_WRITE_FILE);

	if (nLen < 0 || static_cast<size_t>(nLen) >= nResolvedSize)
		return false;

	std::error_code ec;
	std::filesystem::create_directories(std::filesystem::path(pszResolved).parent_path(), ec);
	return true;
}

bool FileSystem_NormalizeRelativePath(const std::string_view svPath, std::string& svOut)
{
	svOut.clear();
	if (svPath.empty() || svPath.front() == '/' || svPath.front() == '\\')
		return false;

	size_t nSegmentStart = 0;
	for (size_t i = 0; i <= svPath.size(); ++i)
	{
		if (i != svPath.size() && svPath[i] != '/' && svPath[i] != '\\')
		{
			if (svPath[i] == ':')
				return false;
			continue;
		}

		const std::string_view svSegment = svPath.substr(nSegmentStart, i - nSegmentStart);
		nSegmentStart = i + 1;
		if (svSegment.empty() || svSegment == ".")
			continue;
		if (svSegment == "..")
			return false;
		if (!svOut.empty())
			svOut.push_back('/');
		for (const char c : svSegment)
			svOut.push_back(static_cast<char>(tolower(static_cast<unsigned char>(c))));
	}
	return !svOut.empty();
}

// The native async BSP, studio, material and PCF loaders consume file names.
// Keep their shared handle boundary here; conversion belongs to each loader.
static FileBytes_t FileSystem_ReadR2File(const std::string_view svPath)
{
	if (svPath.starts_with("maps/"))
		return CModelLoader::ReadR2MapFile(svPath);
	if (svPath.starts_with("materials/"))
		return CMaterialSystem::ReadR2File(svPath);
	if (svPath.starts_with("models/"))
		return MDLCache_ReadR2File(svPath);
	if (svPath.starts_with("particles/"))
		return CParticleSystemMgr::ReadR2File(svPath);
	if (svPath.starts_with("resource/"))
		return MapOverview_ReadR2File(svPath);
	if (svPath.starts_with("scripts/"))
		return Soundscape_ReadR2File(svPath);
	return nullptr;
}

static bool FileSystem_PrepareR2Path(const char* pszRelative, std::string& svPath)
{
	if (!pszRelative)
		return false;
	const char* pszEnd = strpbrk(pszRelative, "/\\");
	if (!pszEnd)
		return false;
	const size_t nDirectory = pszEnd - pszRelative;
	if (!((nDirectory == 4 && _strnicmp(pszRelative, "maps", 4) == 0)
		|| (nDirectory == 9 && _strnicmp(pszRelative, "materials", 9) == 0)
		|| (nDirectory == 6 && _strnicmp(pszRelative, "models", 6) == 0)
		|| (nDirectory == 9 && _strnicmp(pszRelative, "particles", 9) == 0)
		|| (nDirectory == 8 && _strnicmp(pszRelative, "resource", 8) == 0)
		|| (nDirectory == 7 && _strnicmp(pszRelative, "scripts", 7) == 0)))
		return false;
	return FileSystem_NormalizeRelativePath(pszRelative, svPath);
}

static bool FileSystem_IsR2ModelClaimed(const char* pszRelative, std::string& svPath)
{
	if (!pszRelative || _strnicmp(pszRelative, "models", 6) != 0
		|| (pszRelative[6] != '/' && pszRelative[6] != '\\'))
		return false;
	if (!FileSystem_NormalizeRelativePath(pszRelative, svPath))
	{
		svPath.clear();
		return false;
	}
	return MDLCache_IsR2FileClaimed(svPath);
}

static std::atomic<uint64> s_nR2Opens{ 0 };
static std::atomic<uint64> s_nR2OpenMisses{ 0 };

static IFileHandle* FileSystem_OpenR2File(const std::string& svPath, const char* pszOptions)
{
	FileBytes_t pData = FileSystem_ReadR2File(svPath);
	if (!pData)
	{
		static const bool s_bTraceMisses = []()
		{
			char szValue[8] = {};
			return GetEnvironmentVariableA("R1DELTA_R2PORT_TRACE_MISSES", szValue, sizeof(szValue)) && szValue[0] == '1';
		}();
		if (s_bTraceMisses && s_nR2OpenMisses.load(std::memory_order_relaxed) < 2000)
			Msg(eDLL_T::FS, "R2 file miss: %s\n", svPath.c_str());
		s_nR2OpenMisses.fetch_add(1, std::memory_order_relaxed);
		return nullptr;
	}
	s_nR2Opens.fetch_add(1, std::memory_order_relaxed);
	const int nType = pszOptions && strchr(pszOptions, 'b') ? FT_PACK_BINARY : FT_PACK_TEXT;
	return new CMemoryFileHandle(std::move(pData), nType);
}

static void FileSystem_DumpR2Stats_f(const CCommand&)
{
	uint64 nCacheBytes = 0;
	uint64 nWrittenBytes = 0;
	R2Cache_GetUsage(nCacheBytes, nWrittenBytes);
	const bool bEnabled = !R2Install_GetRoot().empty();
	Msg(eDLL_T::FS, "R2 files: install='%s' enabled=%d active-map=%s opens=%llu open-misses=%llu cache='%s' cache-mib=%llu written-mib=%llu\n",
		VPK_PathToString(R2Install_GetRoot()).c_str(), bEnabled ? 1 : 0, CModelLoader::GetR2MapName().c_str(),
		static_cast<unsigned long long>(s_nR2Opens.load()), static_cast<unsigned long long>(s_nR2OpenMisses.load()),
		VPK_PathToString(R2Cache_GetRoot()).c_str(), static_cast<unsigned long long>(nCacheBytes >> 20),
		static_cast<unsigned long long>(nWrittenBytes >> 20));
	if (bEnabled)
	{
		CMaterialSystem::LogR2Stats();
		MDLCache_LogR2Stats();
	}
}

static void FileSystem_ClearR2Cache_f(const CCommand&)
{
	R2Cache_Clear();
}

static ConCommand r2port_dump_stats("r2port_dump_stats", FileSystem_DumpR2Stats_f, "Prints the Titanfall 2 content loading counters", FCVAR_NONE);
static ConCommand r2port_clear_cache("r2port_clear_cache", FileSystem_ClearR2Cache_f, "Deletes the converted Titanfall 2 files", FCVAR_NONE);

IFileHandle* CBaseFileSystem::OpenEx(CBaseFileSystem* thisp, const char* pszFileName, const char* pszOptions,
	unsigned int nFlags, const char* pszPathID, char** ppszResolvedFileName)
{
	if (!pszFileName)
		return v_CBaseFileSystem__OpenEx(thisp, pszFileName, pszOptions, nFlags, pszPathID, ppszResolvedFileName);

	if (!FileSystem_IsReadOnlyOpen(pszOptions))
	{
		char szRedirected[MAX_PATH];

		if (FileSystem_ResolveSendTableWrite(pszFileName, szRedirected, sizeof(szRedirected)))
			return v_CBaseFileSystem__OpenEx(thisp, szRedirected, pszOptions, nFlags, nullptr, ppszResolvedFileName);

		return v_CBaseFileSystem__OpenEx(thisp, pszFileName, pszOptions, nFlags, pszPathID, ppszResolvedFileName);
	}

	char szName[MAX_PATH];
	const char* const pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));

	if (pszRelative)
	{
		std::string svKvTarget;
		if (FileSystem_GetKvOverrideTarget(pszRelative, svKvTarget))
		{
			if (IFileHandle* const pOverride = FileSystem_OpenKvOverrideFile(thisp, svKvTarget, pszOptions, pszPathID))
				return pOverride;
		}
	}

	// Claimed R2 models must never acquire incompatible R1 companions.
	std::string svR2Path;
	if (FileSystem_IsR2ModelClaimed(pszRelative, svR2Path))
		return FileSystem_OpenR2File(svR2Path, pszOptions);

	if (pszRelative)
	{
		FileSystemResolvedFile_t file;
		const FileSystemFileSource_t source = FileSystem_ResolveRead(pszRelative, file, true);
		if (source == FileSystemFileSource_t::LOOSE)
		{
			if (IFileHandle* const pLoose = v_CBaseFileSystem__OpenEx(thisp, file.m_Path, pszOptions, nFlags, nullptr, ppszResolvedFileName))
				return pLoose;
		}
		else if (source == FileSystemFileSource_t::ADDON_ARCHIVE)
			return FileSystem_CreateVPKHandle(std::move(file.m_pPackedFile), pszOptions);
	}

	if (IFileHandle* const pCockpit = FileSystem_OpenCockpitPatchedAsset(thisp, pszFileName, pszRelative, pszOptions, pszPathID))
		return pCockpit;

	if (IFileHandle* const pNative = v_CBaseFileSystem__OpenEx(thisp, pszFileName, pszOptions, nFlags, pszPathID, ppszResolvedFileName))
		return pNative;

	if (!pszRelative)
		return nullptr;

	if (IFileHandle* const pBase = FileSystem_CreateVPKHandle(VPKMount_OpenBaseFile(pszRelative), pszOptions))
		return pBase;

	// The preview picture of an addon, which exists only in memory.
	if (IFileHandle* const pImage = AddonImage_OpenFile(pszRelative, pszOptions))
		return pImage;

	if (IFileHandle* const pRuntime = RuntimeFiles_OpenFile(pszRelative, pszOptions))
		return pRuntime;

	// Retained addon shader programs: generated shaders\fxc\ names only.
	char szShader[MAX_PATH];
	if (ShaderPacks_ResolveFile(pszRelative, szShader, sizeof(szShader)))
		return v_CBaseFileSystem__OpenEx(thisp, szShader, pszOptions, nFlags, nullptr, ppszResolvedFileName);

	// Mounted R5Reloaded / Apex Legends converted cache (converts maps on demand).
	std::string svR5Norm;
	char szR5Full[MAX_PATH];
	if (FileSystem_NormalizeRelativePath(pszRelative, svR5Norm)
		&& R5Provider_ResolveFile(svR5Norm, szR5Full, sizeof(szR5Full), true))
	{
		if (IFileHandle* const pR5 = v_CBaseFileSystem__OpenEx(thisp, szR5Full, pszOptions, nFlags, nullptr, ppszResolvedFileName))
			return pR5;
	}

	if (svR2Path.empty() && !FileSystem_PrepareR2Path(pszRelative, svR2Path))
		return nullptr;
	return FileSystem_OpenR2File(svR2Path, pszOptions);
}

int32 CBaseFileSystem::MilesFileOpen(const char* const pPath, void** const ppHandle, int64* const pSize)
{
	*ppHandle = nullptr;
	*pSize = 0;
	if (!g_pFullFileSystem)
		return 0;
	IFileHandle* const pFile = g_pFullFileSystem->Open(pPath, "rb", "GAME");
	if (!pFile)
		return 0;
	const int64 nSize = pFile->Size();
	if (nSize < 0)
	{
		g_pFullFileSystem->Close(pFile);
		return 0;
	}
	*ppHandle = pFile;
	*pSize = nSize;
	return 1;
}

int32 CBaseFileSystem::MilesFileClose(void** const ppHandle)
{
	if (*ppHandle)
		g_pFullFileSystem->Close(static_cast<IFileHandle*>(*ppHandle));
	*ppHandle = nullptr;
	return 1;
}

int32 CBaseFileSystem::MilesFileSeek(void** const ppHandle, const int64 nOffset)
{
	return *ppHandle && static_cast<IFileHandle*>(*ppHandle)->Seek(nOffset, SEEK_SET) == 0;
}

size_t CBaseFileSystem::MilesFileRead(void** const ppHandle, void* const pBuffer, const size_t nBytes)
{
	if (!*ppHandle || nBytes > static_cast<size_t>(INT64_MAX))
		return 0;
	const int64 nRead = static_cast<IFileHandle*>(*ppHandle)->Read(pBuffer, static_cast<int64>(nBytes), static_cast<int64>(nBytes));
	return nRead > 0 ? static_cast<size_t>(nRead) : 0;
}

// Native path-based size uses FS_stat's signed 32-bit st_size. FileExists
// rejects its negative result too, so files above 2 GiB can appear missing.
// OpenEx and IFileHandle retain the native search paths and 64-bit length.
static int64 FileSystem_GetNativeFileSize(IBaseFileSystem* const pFileSystem,
	const char* const pszFileName, const char* const pszPathID)
{
	IFileHandle* const pFile = v_CBaseFileSystem__OpenEx(static_cast<CBaseFileSystem*>(pFileSystem),
		pszFileName, "rb", 0, pszPathID, nullptr);
	if (!pFile)
		return FILESYSTEM_INVALID_SIZE;
	const int64 nSize = pFile->Size();
	pFileSystem->Close(pFile);
	return nSize;
}

int64 IBaseFileSystem::Size(IBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID)
{
	if (!pszFileName || !pszFileName[0])
		return v_CBaseFileSystem__Size(thisp, pszFileName, pszPathID);

	char szName[MAX_PATH];
	const char* const pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));
	uint64 nSize = 0;

	if (pszRelative)
	{
		std::string svKvTarget;
		if (FileSystem_GetKvOverrideTarget(pszRelative, svKvTarget))
		{
			if (const FileBytes_t pBytes = FileSystem_GetKvOverrideBytes(static_cast<CBaseFileSystem*>(thisp), svKvTarget, pszPathID))
				return static_cast<int64>(pBytes->size());
		}
	}

	std::string svR2Path;
	if (FileSystem_IsR2ModelClaimed(pszRelative, svR2Path))
	{
		const FileBytes_t pData = MDLCache_ReadR2File(svR2Path);
		return pData ? static_cast<int64>(pData->size()) : FILESYSTEM_INVALID_SIZE;
	}

	if (pszRelative)
	{
		FileSystemResolvedFile_t file;
		const FileSystemFileSource_t source = FileSystem_ResolveRead(pszRelative, file);
		WIN32_FILE_ATTRIBUTE_DATA data;
		if (source == FileSystemFileSource_t::LOOSE
			&& GetFileAttributesExA(file.m_Path, GetFileExInfoStandard, &data))
		{
			return (static_cast<int64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
		}
		if (source == FileSystemFileSource_t::ADDON_ARCHIVE)
			return static_cast<int64>(file.m_nPackedSize);
	}

	const int64 nNativeSize = FileSystem_GetNativeFileSize(thisp, pszFileName, pszPathID);

	if (nNativeSize != FILESYSTEM_INVALID_SIZE || !pszRelative)
		return nNativeSize;

	if (VPKMount_GetBaseFileSize(pszRelative, nSize) || AddonImage_GetFileSize(pszRelative, nSize) || RuntimeFiles_GetFileSize(pszRelative, nSize))
		return static_cast<int64>(nSize);

	char szShader[MAX_PATH];
	WIN32_FILE_ATTRIBUTE_DATA shaderData;
	if (ShaderPacks_ResolveFile(pszRelative, szShader, sizeof(szShader))
		&& GetFileAttributesExA(szShader, GetFileExInfoStandard, &shaderData))
	{
		return (static_cast<int64>(shaderData.nFileSizeHigh) << 32) | shaderData.nFileSizeLow;
	}

	std::string svR5Norm;
	char szR5Full[MAX_PATH];
	WIN32_FILE_ATTRIBUTE_DATA r5Data;
	if (FileSystem_NormalizeRelativePath(pszRelative, svR5Norm)
		&& R5Provider_ResolveFile(svR5Norm, szR5Full, sizeof(szR5Full), true)
		&& GetFileAttributesExA(szR5Full, GetFileExInfoStandard, &r5Data))
	{
		return (static_cast<int64>(r5Data.nFileSizeHigh) << 32) | r5Data.nFileSizeLow;
	}

	if (!svR2Path.empty() || FileSystem_PrepareR2Path(pszRelative, svR2Path))
	{
		if (const FileBytes_t pData = FileSystem_ReadR2File(svR2Path))
			return static_cast<int64>(pData->size());
	}
	return nNativeSize;
}

static bool FileSystem_HasNativeFile(IBaseFileSystem* thisp, const char* pszFileName,
	const char* pszRelative, const char* pszPathID)
{
	if (pszRelative)
	{
		FileSystemResolvedFile_t file;
		uint64 nSize;
		if (FileSystem_ResolveRead(pszRelative, file) != FileSystemFileSource_t::MISSING
			|| VPKMount_GetBaseFileSize(pszRelative, nSize))
			return true;
	}
	if (v_CBaseFileSystem__FileExists(thisp, pszFileName, pszPathID)
		|| FileSystem_GetNativeFileSize(thisp, pszFileName, pszPathID) != FILESYSTEM_INVALID_SIZE)
		return true;
	if (!pszRelative)
		return false;
	if (AddonImage_FileExists(pszRelative) || RuntimeFiles_FileExists(pszRelative))
		return true;
	char szShader[MAX_PATH];
	return ShaderPacks_ResolveFile(pszRelative, szShader, sizeof(szShader));
}

bool FileSystem_NativeFileExists(const char* pszFileName)
{
	if (!g_pFullFileSystem || !pszFileName || !*pszFileName)
		return false;
	char szName[MAX_PATH];
	const char* pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));
	return FileSystem_HasNativeFile(g_pFullFileSystem, pszFileName, pszRelative, "GAME");
}

bool IBaseFileSystem::FileExists(IBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID)
{
	if (!pszFileName || !pszFileName[0])
		return v_CBaseFileSystem__FileExists(thisp, pszFileName, pszPathID);
	char szName[MAX_PATH];
	const char* const pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));

	if (pszRelative)
	{
		std::string svKvTarget;
		if (FileSystem_GetKvOverrideTarget(pszRelative, svKvTarget)
			&& FileSystem_GetKvOverrideBytes(static_cast<CBaseFileSystem*>(thisp), svKvTarget, pszPathID))
		{
			return true;
		}
	}

	std::string svR2Path;
	if (FileSystem_IsR2ModelClaimed(pszRelative, svR2Path))
		return MDLCache_ReadR2File(svR2Path) != nullptr;
	if (FileSystem_HasNativeFile(thisp, pszFileName, pszRelative, pszPathID))
		return true;
	if (pszRelative)
	{
		std::string svR5Norm;
		if (FileSystem_NormalizeRelativePath(pszRelative, svR5Norm) && R5Provider_FileExists(svR5Norm))
			return true;
	}
	if (svR2Path.empty() && !FileSystem_PrepareR2Path(pszRelative, svR2Path))
		return false;
	if (svR2Path.starts_with("maps/"))
		return CModelLoader::HasR2MapFile(svR2Path);
	return FileSystem_ReadR2File(svR2Path) != nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: gives files served by the SDK a full path. A loose override
//          resolves to its own path. A packed file has no path on disk; it
//          gets the path it would have as a loose file of the mod directory,
//          which the open hook maps back to the packed file.
//-----------------------------------------------------------------------------
const char* CBaseFileSystem::RelativePathToFullPath(CBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID,
	char* pszDest, size_t nMaxLen, int nPathFilter, int* pPathType)
{
	if (!pszFileName || !pszFileName[0] || !pszDest || !nMaxLen)
		return v_CBaseFileSystem__RelativePathToFullPath(thisp, pszFileName, pszPathID, pszDest, nMaxLen, nPathFilter, pPathType);

	char szName[MAX_PATH];
	const char* const pszRelative = FileSystem_GetRelativeName(pszFileName, szName, sizeof(szName));
	FileSystemResolvedFile_t file;
	const FileSystemFileSource_t source = pszRelative ? FileSystem_ResolveRead(pszRelative, file)
		: FileSystemFileSource_t::MISSING;
	if (source == FileSystemFileSource_t::LOOSE)
		return strncpy_s(pszDest, nMaxLen, file.m_Path, _TRUNCATE) == 0 ? pszDest : nullptr;

	if (source == FileSystemFileSource_t::MISSING)
	{
		const char* const pszNative = v_CBaseFileSystem__RelativePathToFullPath(thisp, pszFileName, pszPathID, pszDest, nMaxLen, nPathFilter, pPathType);
		if (pszNative || !pszRelative)
			return pszNative;

		std::string svR5Norm;
		char szR5Full[MAX_PATH];
		if (FileSystem_NormalizeRelativePath(pszRelative, svR5Norm)
			&& R5Provider_ResolveFile(svR5Norm, szR5Full, sizeof(szR5Full), false))
		{
			return strncpy_s(pszDest, nMaxLen, szR5Full, _TRUNCATE) == 0 ? pszDest : nullptr;
		}

		uint64 nSize;
		if (!VPKMount_GetBaseFileSize(pszRelative, nSize)
			|| !CModFileCache::NormalizePath(pszRelative, file.m_Path, sizeof(file.m_Path)))
			return nullptr;
	}

	// Packed aliases retain their canonical name so reopening this synthetic
	// path selects the same archive entry rather than falling back to CORE.
	if (snprintf(pszDest, nMaxLen, "%s%s", s_svModRootLower.c_str(), file.m_Path) >= static_cast<int>(nMaxLen))
		return nullptr;

	return pszDest;
}

//-----------------------------------------------------------------------------
// Purpose: the engine mounts each enabled addon archive through this call
//-----------------------------------------------------------------------------
bool CBaseFileSystem::AddVPKFile(CBaseFileSystem* thisp, const char* pszPath, void** ppUnknown,
	bool bUnknown1, int nUnknown2, bool bUnknown3)
{
	const string svAddonDir = Addons_GetDirectory();

	// The engine also announces the archives of the game itself, which are
	// part of the base store already.
	if (pszPath && !svAddonDir.empty())
	{
		string svPath(pszPath);
		for (char& c : svPath)
		{
			if (c == '/')
				c = '\\';
		}

		if (svPath.size() > svAddonDir.size() && svPath[svAddonDir.size()] == '\\'
			&& _strnicmp(svPath.c_str(), svAddonDir.c_str(), svAddonDir.size()) == 0)
		{
			if (VPKMount_AddAddon(svPath))
				Msg(eDLL_T::FS, "Mounted addon archive '%s'\n", svPath.c_str());
			else
			{
				AddonManager_NoteMountFailure();
				Warning(eDLL_T::FS, "Addon archive '%s' is not a VPK directory file; it is not mounted\n", svPath.c_str());
			}
		}
	}

	return v_CBaseFileSystem__AddVPKFile(thisp, pszPath, ppUnknown, bUnknown1, nUnknown2, bUnknown3);
}

// Native handles are 16-bit indices; the SDK's handles start above them and
// stay inside the positive range of a 32-bit integer.
constexpr FileFindHandle_t FILESYSTEM_FIND_HANDLE_BASE = 0x10000;

constexpr char FILESYSTEM_PATHID_GAME[] = "GAME";
constexpr char FILESYSTEM_PATHID_MOD[] = "MOD";

struct FindEntry_t
{
	string m_Name;
	bool m_bIsDirectory = false;
};

struct FindState_t
{
	bool m_bInUse = false;

	// The native search, while it still has results.
	FileFindHandle_t m_hNative = FILESYSTEM_INVALID_FIND_HANDLE;

	vector<FindEntry_t> m_Extra;
	size_t m_nNextExtra = 0;

	// Lowercase names returned so far.
	std::unordered_set<string> m_Seen;

	// The result last returned; the caller holds a pointer to it until its
	// next call for this handle.
	string m_Current;
	bool m_bCurrentIsDirectory = false;
};

static std::mutex s_FindMutex;
static std::deque<FindState_t> s_FindStates; // Elements never move.
static vector<size_t> s_FreeFindStates;

static string Find_Lower(const std::string_view svName)
{
	string svLower(svName);
	for (char& c : svLower)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svLower;
}

static FindState_t* Find_GetState(const FileFindHandle_t hFind)
{
	const size_t nIndex = static_cast<size_t>(hFind - FILESYSTEM_FIND_HANDLE_BASE);

	std::lock_guard<std::mutex> lock(s_FindMutex);
	return nIndex < s_FindStates.size() && s_FindStates[nIndex].m_bInUse ? &s_FindStates[nIndex] : nullptr;
}

static FindState_t* Find_AllocState(FileFindHandle_t& hFind)
{
	std::lock_guard<std::mutex> lock(s_FindMutex);
	size_t nIndex;

	if (!s_FreeFindStates.empty())
	{
		nIndex = s_FreeFindStates.back();
		s_FreeFindStates.pop_back();
	}
	else
	{
		nIndex = s_FindStates.size();
		s_FindStates.emplace_back();
	}

	s_FindStates[nIndex].m_bInUse = true;
	hFind = FILESYSTEM_FIND_HANDLE_BASE + static_cast<FileFindHandle_t>(nIndex);
	return &s_FindStates[nIndex];
}

static void Find_FreeState(const FileFindHandle_t hFind)
{
	const size_t nIndex = static_cast<size_t>(hFind - FILESYSTEM_FIND_HANDLE_BASE);

	std::lock_guard<std::mutex> lock(s_FindMutex);
	s_FindStates[nIndex] = FindState_t();
	s_FreeFindStates.push_back(nIndex);
}

// Makes the next name the native search did not return the current result.
static bool Find_AdvanceExtra(FindState_t& state)
{
	while (state.m_nNextExtra < state.m_Extra.size())
	{
		FindEntry_t& entry = state.m_Extra[state.m_nNextExtra++];

		if (!state.m_Seen.insert(Find_Lower(entry.m_Name)).second)
			continue;

		state.m_Current = std::move(entry.m_Name);
		state.m_bCurrentIsDirectory = entry.m_bIsDirectory;
		return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: splits a search pattern into directory and name pattern
//-----------------------------------------------------------------------------
bool FileSystem_SplitWildcard(const char* pszWildCard, const char* pszPathID, string& svDirectory, string& svPattern)
{
	if (!pszWildCard || !pszWildCard[0])
		return false;

	// The content the SDK serves belongs to the game's content search path.
	if (pszPathID && _stricmp(pszPathID, FILESYSTEM_PATHID_GAME) != 0 && _stricmp(pszPathID, FILESYSTEM_PATHID_MOD) != 0)
		return false;

	if (pszWildCard[0] == '/' || pszWildCard[0] == '\\' || pszWildCard[1] == ':')
		return false;

	const std::string_view svWildCard(pszWildCard);
	const size_t nSeparator = svWildCard.find_last_of("/\\");
	const std::string_view svDir = nSeparator == std::string_view::npos ? std::string_view() : svWildCard.substr(0, nSeparator);
	const std::string_view svName = nSeparator == std::string_view::npos ? svWildCard : svWildCard.substr(nSeparator + 1);

	if (svName.empty() || svDir.find_first_of("*?") != std::string_view::npos)
		return false;

	svDirectory.assign(svDir);
	svPattern.assign(svName);
	return true;
}

const char* CBaseFileSystem::FindFirstEx(CBaseFileSystem* thisp, const char* pszWildCard, const char* pszPathID, FileFindHandle_t* pHandle)
{
	string svDirectory;
	string svPattern;

	if (!pHandle || !FileSystem_SplitWildcard(pszWildCard, pszPathID, svDirectory, svPattern))
		return v_CBaseFileSystem__FindFirstEx(thisp, pszWildCard, pszPathID, pHandle);

	vector<string> vecFiles;
	vector<string> vecDirs;

	ModFileCache().FindFiles(svDirectory.c_str(), svPattern.c_str(), vecFiles, &vecDirs);
	VPKMount_FindFiles(svDirectory.c_str(), svPattern.c_str(), vecFiles, &vecDirs);
	std::string svR2Directory;
	if (FileSystem_NormalizeRelativePath(svDirectory, svR2Directory))
	{
		CModelLoader::FindR2Maps(svR2Directory, svPattern, vecFiles);
		R5Provider_FindMaps(svR2Directory, svPattern, vecFiles);
	}

	FileFindHandle_t hNative = FILESYSTEM_INVALID_FIND_HANDLE;
	const char* const pszNative = v_CBaseFileSystem__FindFirstEx(thisp, pszWildCard, pszPathID, &hNative);

	if (vecFiles.empty() && vecDirs.empty())
	{
		*pHandle = hNative;
		return pszNative;
	}

	FileFindHandle_t hFind;
	FindState_t* const pState = Find_AllocState(hFind);

	pState->m_Extra.reserve(vecDirs.size() + vecFiles.size());

	for (string& svDir : vecDirs)
		pState->m_Extra.push_back({ std::move(svDir), true });

	for (string& svFile : vecFiles)
		pState->m_Extra.push_back({ std::move(svFile), false });

	if (pszNative)
	{
		pState->m_hNative = hNative;
		pState->m_Current = pszNative;
		pState->m_bCurrentIsDirectory = v_CBaseFileSystem__FindIsDirectory(thisp, hNative);
		pState->m_Seen.insert(Find_Lower(pState->m_Current));
	}
	else
	{
		// The first name is new by definition.
		Find_AdvanceExtra(*pState);
	}

	*pHandle = hFind;
	return pState->m_Current.c_str();
}

const char* CBaseFileSystem::FindNext(CBaseFileSystem* thisp, FileFindHandle_t hFind)
{
	if (hFind < FILESYSTEM_FIND_HANDLE_BASE)
		return v_CBaseFileSystem__FindNext(thisp, hFind);

	FindState_t* const pState = Find_GetState(hFind);
	if (!pState)
		return nullptr;

	if (pState->m_hNative != FILESYSTEM_INVALID_FIND_HANDLE)
	{
		if (const char* const pszNative = v_CBaseFileSystem__FindNext(thisp, pState->m_hNative))
		{
			pState->m_Current = pszNative;
			pState->m_bCurrentIsDirectory = v_CBaseFileSystem__FindIsDirectory(thisp, pState->m_hNative);
			pState->m_Seen.insert(Find_Lower(pState->m_Current));
			return pState->m_Current.c_str();
		}

		v_CBaseFileSystem__FindClose(thisp, pState->m_hNative);
		pState->m_hNative = FILESYSTEM_INVALID_FIND_HANDLE;
	}

	return Find_AdvanceExtra(*pState) ? pState->m_Current.c_str() : nullptr;
}

bool CBaseFileSystem::FindIsDirectory(CBaseFileSystem* thisp, FileFindHandle_t hFind)
{
	if (hFind < FILESYSTEM_FIND_HANDLE_BASE)
		return v_CBaseFileSystem__FindIsDirectory(thisp, hFind);

	const FindState_t* const pState = Find_GetState(hFind);
	return pState && pState->m_bCurrentIsDirectory;
}

void CBaseFileSystem::FindClose(CBaseFileSystem* thisp, FileFindHandle_t hFind)
{
	if (hFind < FILESYSTEM_FIND_HANDLE_BASE)
	{
		v_CBaseFileSystem__FindClose(thisp, hFind);
		return;
	}

	FindState_t* const pState = Find_GetState(hFind);
	if (!pState)
		return;

	if (pState->m_hNative != FILESYSTEM_INVALID_FIND_HANDLE)
		v_CBaseFileSystem__FindClose(thisp, pState->m_hNative);

	Find_FreeState(hFind);
}

void FileSystem_FindFilesSorted(IFileSystem* const pFileSystem, const char* const pszWildCard, const char* const pszPathID, vector<string>& vecFiles)
{
	std::unordered_map<string, string> files;
	FileFindHandle_t hFind = FILESYSTEM_INVALID_FIND_HANDLE;
	for (const char* pszFile = pFileSystem->FindFirstEx(pszWildCard, pszPathID, &hFind);
		pszFile; pszFile = pFileSystem->FindNext(hFind))
	{
		if (!pFileSystem->FindIsDirectory(hFind))
			files.emplace(Find_Lower(pszFile), pszFile);
	}
	if (hFind != FILESYSTEM_INVALID_FIND_HANDLE)
		pFileSystem->FindClose(hFind);
	vector<std::pair<string, string>> sorted(files.begin(), files.end());
	std::sort(sorted.begin(), sorted.end());
	for (auto& entry : sorted)
		vecFiles.push_back(std::move(entry.second));
}

ON_DLL_LOAD("filesystem_stdio.dll", BaseFileSystemBindings, [](CModule&)
{
	Module_CheckedRVA(g_FileSystemDll, 0x21070, "48 85 D2 0F 84 AD 01 00 00 56 41 56 48 83 EC 28").GetPtr(v_CBaseFileSystem__Close);
	LogFunAdr("CBaseFileSystem::Close", v_CBaseFileSystem__Close);
});

DECLARE_HOOK(FileSystem_CFileSystem_Stdio__Init, "filesystem_stdio.dll + 0x2F5F0 : 48 89 5C 24 08 57 48 83 EC 40", &v_CFileSystem_Stdio__Init, static_cast<decltype(v_CFileSystem_Stdio__Init)>(&CFileSystem_Stdio::Init));
DECLARE_HOOK(FileSystem_CBaseFileSystem__OpenEx, "filesystem_stdio.dll + 0x20B30 : 44 89 4C 24 20 55 56 57 41 54 41 55 41 56 41 57", &v_CBaseFileSystem__OpenEx, static_cast<decltype(v_CBaseFileSystem__OpenEx)>(&CBaseFileSystem::OpenEx));
DECLARE_HOOK(FileSystem_CBaseFileSystem__Size, "filesystem_stdio.dll + 0x21290 : 48 8B C4 48 89 50 10 55 57 41 56 48 8D A8 C8 FE FF FF", &v_CBaseFileSystem__Size, static_cast<decltype(v_CBaseFileSystem__Size)>(&IBaseFileSystem::Size));
DECLARE_HOOK(FileSystem_CBaseFileSystem__FileExists, "filesystem_stdio.dll + 0x22D20 : 48 8B C4 48 89 50 10 57 48 81 EC 00 02 00 00", &v_CBaseFileSystem__FileExists, static_cast<decltype(v_CBaseFileSystem__FileExists)>(&IBaseFileSystem::FileExists));
DECLARE_HOOK(FileSystem_CBaseFileSystem__RelativePathToFullPath, "filesystem_stdio.dll + 0x24740 : 48 8B C4 48 89 50 10 55 41 54 41 55 41 56 41 57 48 8D A8 78 FC FF FF", &v_CBaseFileSystem__RelativePathToFullPath, static_cast<decltype(v_CBaseFileSystem__RelativePathToFullPath)>(&CBaseFileSystem::RelativePathToFullPath));
DECLARE_HOOK(FileSystem_CBaseFileSystem__FindFirstEx, "filesystem_stdio.dll + 0x23FC0 : 48 83 EC 38 48 C7 44 24 20 00 00 00 00 E8 0E 00 00 00", &v_CBaseFileSystem__FindFirstEx, static_cast<decltype(v_CBaseFileSystem__FindFirstEx)>(&CBaseFileSystem::FindFirstEx));
DECLARE_HOOK(FileSystem_CBaseFileSystem__FindNext, "filesystem_stdio.dll + 0x24550 : 48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 30", &v_CBaseFileSystem__FindNext, static_cast<decltype(v_CBaseFileSystem__FindNext)>(&CBaseFileSystem::FindNext));
DECLARE_HOOK(FileSystem_CBaseFileSystem__FindIsDirectory, "filesystem_stdio.dll + 0x24610 : 0F B7 C2 48 69 D0 D8 01 00 00 48 8B 81 E0 00 00 00", &v_CBaseFileSystem__FindIsDirectory, static_cast<decltype(v_CBaseFileSystem__FindIsDirectory)>(&CBaseFileSystem::FindIsDirectory));
DECLARE_HOOK(FileSystem_CBaseFileSystem__FindClose, "filesystem_stdio.dll + 0x24630 : 48 85 D2 0F 88 F1 00 00 00 57 48 83 EC 20", &v_CBaseFileSystem__FindClose, static_cast<decltype(v_CBaseFileSystem__FindClose)>(&CBaseFileSystem::FindClose));
DECLARE_HOOK(FileSystem_CBaseFileSystem__AddVPKFile, "filesystem_stdio.dll + 0x1B5E0 : B8 01 00 00 00 4D 85 C0 74 07 49 C7 00 00 00 00 00 C3", &v_CBaseFileSystem__AddVPKFile, static_cast<decltype(v_CBaseFileSystem__AddVPKFile)>(&CBaseFileSystem::AddVPKFile));

//-----------------------------------------------------------------------------
// Purpose: serves the embedded voice codec; all other modules retain the
//          native EXECUTABLE_PATH and explicit //pathID/ search behavior
//-----------------------------------------------------------------------------
CSysModule* CBaseFileSystem::LoadModule(CBaseFileSystem* thisp, const char* const pszFileName, const char* const pszPathID,
	const bool bValidatedDllOnly)
{
	if (pszFileName && strcmp(pszFileName, VOICE_CODEC_MODULE_NAME) == 0)
		return VoiceCodec_LoadModule();

	return v_CBaseFileSystem__LoadModule(thisp, pszFileName, pszPathID, bValidatedDllOnly);
}

DECLARE_HOOK(FileSystem_CBaseFileSystem__LoadModule, "filesystem_stdio.dll + 0x255C0 : 48 89 5C 24 18 48 89 6C 24 20 56 57 41 55 41 56 41 57",
	&v_CBaseFileSystem__LoadModule, static_cast<decltype(v_CBaseFileSystem__LoadModule)>(&CBaseFileSystem::LoadModule),
	[] { return !IsDedicated(); });

// CZipPackFile::Prepare (filesystem_stdio.dll+0x1C120) copies each ZIP central
// directory entry's filename into a 272-byte stack buffer without bounds
// checking uint16 fileNameLength (offset +28 of the 46-byte central directory
// header). Zeroing an oversized header aborts Prepare() cleanly with zero leak.
static constexpr size_t ZIP_CD_HEADER_SIZE = 46;
static constexpr size_t ZIP_CD_FILENAME_LEN_OFFSET = 28;
static constexpr uint16 ZIP_CD_MAX_FILENAME_LEN = 259;

static void FileSystem_SanitizeZipCDHeader(uint8* const pHeader)
{
	if (!pHeader || Sec_GuardDisabled("bsp_zip_filename"))
		return;

	uint16 nFileNameLen = 0;
	memcpy(&nFileNameLen, pHeader + ZIP_CD_FILENAME_LEN_OFFSET, sizeof(nFileNameLen));
	if (nFileNameLen > ZIP_CD_MAX_FILENAME_LEN)
	{
		Sec_Refused("bsp_zip_filename", "BSP pakfile ZIP filename length %u exceeds %u-byte stack buffer",
			static_cast<unsigned int>(nFileNameLen), static_cast<unsigned int>(ZIP_CD_MAX_FILENAME_LEN));
		memset(pHeader, 0, ZIP_CD_HEADER_SIZE);
	}
}

DECLARE_HOOK(ZipPackFile_ReadCDHeader_First,
	"filesystem_stdio.dll + 0x27560 : 48 89 5C 24 08 57 48 83 EC 20 44 0F B6 41 28 48 8B FA 48 8B D9 41 F6 C0",
	[](auto& hook, void* pBuf, uint8* pHeader) -> void
{
	hook.Original(pBuf, pHeader);
	FileSystem_SanitizeZipCDHeader(pHeader);
});

DECLARE_HOOK(ZipPackFile_ReadCDHeader_Loop,
	"filesystem_stdio.dll + 0x28BD0 : 48 89 5C 24 08 57 48 83 EC 20 44 0F B6 41 28 48 8B FA 48 8B D9 41 F6 C0",
	[](auto& hook, void* pBuf, uint8* pHeader) -> void
{
	hook.Original(pBuf, pHeader);
	FileSystem_SanitizeZipCDHeader(pHeader);
});
