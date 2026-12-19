//===========================================================================//
//
// Purpose: Installed addons: scan, list reconciliation, info and selection.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/addonmanager.h"
#include "filesystem/filecache.h"
#include "filesystem/vpkmount.h"
#include "vpklib/packedstore.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <system_error>

// An 'addoninfo.txt' larger than this is not read.
constexpr uint64 ADDONS_MAX_INFO_SIZE = 1024 * 1024;
// A per-key KV override patch larger than this is not read.
constexpr uint64 ADDONS_MAX_OVERRIDE_SIZE = 8 * 1024 * 1024;

static std::mutex s_AddonsMutex;
static std::filesystem::path s_ModDir;
static void (*s_pfnApply)() = nullptr;
// The list Addons_GetList/Addons_Apply last reconciled, so the override
// reader never has to reconcile (or invalidate its own cache) on every open.
static vector<AddonListEntry_t> s_LastEntries;
static bool s_bHasLastEntries = false;
static std::atomic<uint64> s_nRevision{ 1 };

static void AddonManager_BumpRevision()
{
	s_nRevision.fetch_add(1, std::memory_order_acq_rel);
}

uint64 Addons_GetRevision()
{
	return s_nRevision.load(std::memory_order_acquire);
}

static bool AddonManager_EqualsNoCase(const std::string_view svLeft, const std::string_view svRight)
{
	return svLeft.size() == svRight.size() && _strnicmp(svLeft.data(), svRight.data(), svLeft.size()) == 0;
}

static bool AddonManager_IsArchiveName(const std::string_view svName)
{
	const size_t nExtLen = sizeof(ADDONS_ARCHIVE_EXTENSION) - 1;
	return svName.size() > nExtLen && AddonManager_EqualsNoCase(svName.substr(svName.size() - nExtLen), ADDONS_ARCHIVE_EXTENSION);
}

//-----------------------------------------------------------------------------
// Purpose: tells whether a file starts like a VPK directory file; the pack
//          files of a multi-file archive do not, and are not addons
//-----------------------------------------------------------------------------
static bool AddonManager_IsDirectoryFile(const std::filesystem::path& file)
{
	ifstream stream(file, std::ios::binary);
	uint32 nMarker = 0;

	return stream.read(reinterpret_cast<char*>(&nMarker), sizeof(nMarker)) && nMarker == VPK_HEADER_MARKER;
}

static std::filesystem::path AddonManager_GetModDirectory()
{
	std::lock_guard<std::mutex> lock(s_AddonsMutex);
	return s_ModDir;
}

void AddonManager_SetModDirectory(const std::filesystem::path& modDir)
{
	std::lock_guard<std::mutex> lock(s_AddonsMutex);
	const std::filesystem::path normalized = modDir.lexically_normal();

	if (normalized != s_ModDir)
	{
		s_ModDir = normalized;
		s_bHasLastEntries = false;
		AddonManager_BumpRevision();
	}
}

void AddonManager_SetApplyCallback(void (*pfnApply)())
{
	s_pfnApply = pfnApply;
}

//-----------------------------------------------------------------------------
// Purpose: lists the installed addons
//-----------------------------------------------------------------------------
void AddonManager_ScanInstalled(const std::filesystem::path& addonDir, vector<string>& vecInstalled)
{
	vector<string> vecDirs;
	vector<string> vecArchives;

	std::error_code error;
	std::filesystem::directory_iterator item(addonDir, error);

	for (const std::filesystem::directory_iterator end; !error && item != end; item.increment(error))
	{
		const string svName = VPK_PathToString(item->path().filename());
		if (svName.empty() || svName[0] == '.' || !AddonList_IsSafeName(svName))
			continue;

		std::error_code typeError;

		if (item->is_directory(typeError))
		{
			if (std::filesystem::is_regular_file(item->path() / ADDONS_INFO_FILE_NAME, typeError))
				vecDirs.push_back(svName);
		}
		else if (AddonManager_IsArchiveName(svName) && item->is_regular_file(typeError)
			&& AddonManager_IsDirectoryFile(item->path()))
		{
			vecArchives.push_back(svName);
		}
	}

	const auto lessNoCase = [](const string& svLeft, const string& svRight) { return _stricmp(svLeft.c_str(), svRight.c_str()) < 0; };
	std::sort(vecDirs.begin(), vecDirs.end(), lessNoCase);
	std::sort(vecArchives.begin(), vecArchives.end(), lessNoCase);

	for (string& svDir : vecDirs)
	{
		// An archive replaces the directory it was packed from.
		const string svArchive = svDir + ADDONS_ARCHIVE_EXTENSION;
		const bool bPacked = std::any_of(vecArchives.begin(), vecArchives.end(),
			[&svArchive](const string& svName) { return AddonManager_EqualsNoCase(svName, svArchive); });

		if (!bPacked)
			vecInstalled.push_back(std::move(svDir));
	}

	for (string& svArchive : vecArchives)
		vecInstalled.push_back(std::move(svArchive));
}

//-----------------------------------------------------------------------------
// Purpose: brings the addon list file in line with the installed addons
//-----------------------------------------------------------------------------
static bool AddonManager_ReconcileIn(const std::filesystem::path& modDir, vector<AddonListEntry_t>& vecEntries)
{
	if (modDir.empty())
		return false;

	const std::filesystem::path listFile = modDir / ADDONS_LIST_FILE_NAME;
	vecEntries.clear();

	const AddonListLoad_t loaded = AddonList_Load(listFile, vecEntries);
	if (loaded == AddonListLoad_t::INVALID)
	{
		Warning(eDLL_T::FS, "Addon list '%s' could not be parsed; it is rebuilt with every installed addon enabled.\n",
			listFile.string().c_str());
	}

	vector<string> vecInstalled;
	AddonManager_ScanInstalled(modDir / ADDONS_DIR_NAME, vecInstalled);

	const bool bChanged = AddonList_Reconcile(vecEntries, vecInstalled);

	if ((bChanged || loaded == AddonListLoad_t::INVALID) && !AddonList_Save(listFile, vecEntries))
		Warning(eDLL_T::FS, "Addon list '%s' could not be written.\n", listFile.string().c_str());

	s_LastEntries = vecEntries;
	s_bHasLastEntries = true;
	return true;
}

bool AddonManager_Reconcile(vector<AddonListEntry_t>& vecEntries)
{
	const bool bResult = [&]()
	{
		std::lock_guard<std::mutex> lock(s_AddonsMutex);
		return AddonManager_ReconcileIn(s_ModDir, vecEntries);
	}();

	// Any search path update calls this; invalidate overlays even when the
	// addon list itself did not change, as the content below an addon may.
	if (bResult)
		AddonManager_BumpRevision();

	return bResult;
}

//-----------------------------------------------------------------------------
// Purpose: reads one file of an addon directory or archive
// Input  : &addonPath - the addon's directory, or its '.vpk' directory file
//          *pszFile   - name in the addon's root
//          nMaxSize   - larger files are not read
//          &buffer    - receives the bytes (std::string or vector of bytes)
// Output : false when the file is missing, empty, too large or unreadable
//-----------------------------------------------------------------------------
template <typename Buffer>
static bool AddonManager_ReadAddonFile(const std::filesystem::path& addonPath, const bool bIsArchive,
	const char* const pszFile, const uint64 nMaxSize, Buffer& buffer)
{
	if (!bIsArchive)
	{
		const std::filesystem::path file = addonPath / pszFile;

		std::error_code error;
		const uint64 nSize = std::filesystem::file_size(file, error);
		if (error || !nSize || nSize > nMaxSize)
			return false;

		buffer.resize(static_cast<size_t>(nSize));
		ifstream stream(file, std::ios::binary);

		return static_cast<bool>(stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size())));
	}

	const std::shared_ptr<const CPackedStore> pStore = CPackedStore::CreateFromArchive(addonPath);
	const std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, pszFile);

	if (!pFile || !pFile->Size() || static_cast<uint64>(pFile->Size()) > nMaxSize)
		return false;

	buffer.resize(static_cast<size_t>(pFile->Size()));
	return pFile->Read(reinterpret_cast<char*>(buffer.data()), static_cast<int64>(buffer.size())) == static_cast<int64>(buffer.size());
}

static void AddonManager_FillInfo(const std::filesystem::path& addonDir, AddonInfo_t& info)
{
	string svText;
	if (!AddonManager_ReadAddonFile(addonDir / info.m_Name, info.m_bIsArchive, ADDONS_INFO_FILE_NAME, ADDONS_MAX_INFO_SIZE, svText))
		return;

	if (!AddonInfo_Parse(svText, info.m_KeyValues))
	{
		Warning(eDLL_T::FS, "Addon info of '%s' could not be parsed.\n", info.m_Name.c_str());
		return;
	}

	const pair<const char*, string AddonInfo_t::*> fields[] =
	{
		{ "addontitle", &AddonInfo_t::m_Title },
		{ "addonauthor", &AddonInfo_t::m_Author },
		{ "addonversion", &AddonInfo_t::m_Version },
		{ "addondescription", &AddonInfo_t::m_Description },
		{ "addonlocalization", &AddonInfo_t::m_Localization },
	};

	for (const auto& [svKey, svValue] : info.m_KeyValues)
	{
		for (const auto& [pszField, pMember] : fields)
		{
			if (AddonManager_EqualsNoCase(svKey, pszField))
				info.*pMember = svValue;
		}
	}
}

string Addons_GetDirectory()
{
	const std::filesystem::path modDir = AddonManager_GetModDirectory();
	return modDir.empty() ? string() : (modDir / ADDONS_DIR_NAME).string();
}

bool Addons_GetList(vector<AddonInfo_t>& vecAddons)
{
	vecAddons.clear();

	const std::filesystem::path modDir = AddonManager_GetModDirectory();
	vector<AddonListEntry_t> vecEntries;

	if (!AddonManager_Reconcile(vecEntries))
		return false;

	vecAddons.reserve(vecEntries.size());

	for (AddonListEntry_t& entry : vecEntries)
	{
		AddonInfo_t& info = vecAddons.emplace_back();
		info.m_bEnabled = entry.m_bEnabled;
		info.m_bIsArchive = AddonManager_IsArchiveName(entry.m_Name);
		info.m_Name = std::move(entry.m_Name);

		AddonManager_FillInfo(modDir / ADDONS_DIR_NAME, info);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the directory, or '.vpk' file, of an installed addon
// Output : false for a name that is not a plain addon name. The name comes
//          from the addon list, which only holds safe names; it is a file
//          path here, so it is checked again.
//-----------------------------------------------------------------------------
static bool AddonManager_GetAddonPath(const char* const pszAddon, std::filesystem::path& addonPath)
{
	const std::filesystem::path modDir = AddonManager_GetModDirectory();

	if (modDir.empty() || !pszAddon || !pszAddon[0] || strpbrk(pszAddon, "/\\:") || !strcmp(pszAddon, ".."))
		return false;

	addonPath = modDir / ADDONS_DIR_NAME / pszAddon;
	return true;
}

bool Addons_ReadFile(const char* pszAddon, const char* pszFile, size_t nMaxSize, vector<uint8>& vecData)
{
	vecData.clear();

	std::filesystem::path addonPath;
	return pszFile && AddonManager_GetAddonPath(pszAddon, addonPath)
		&& AddonManager_ReadAddonFile(addonPath, AddonManager_IsArchiveName(pszAddon), pszFile, nMaxSize, vecData);
}

bool Addons_StatFile(const char* pszAddon, const char* pszFile, uint64& nSize, int64& nStamp)
{
	std::filesystem::path addonPath;
	if (!pszFile || !AddonManager_GetAddonPath(pszAddon, addonPath))
		return false;

	std::error_code error;

	if (!AddonManager_IsArchiveName(pszAddon))
	{
		const std::filesystem::path file = addonPath / pszFile;
		const uint64 nFileSize = std::filesystem::file_size(file, error);
		if (error || !nFileSize)
			return false;

		const std::filesystem::file_time_type time = std::filesystem::last_write_time(file, error);
		if (error)
			return false;

		nSize = nFileSize;
		nStamp = static_cast<int64>(time.time_since_epoch().count());
		return true;
	}

	const std::shared_ptr<const CPackedStore> pStore = CPackedStore::CreateFromArchive(addonPath);
	const std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, pszFile);
	if (!pFile || !pFile->Size())
		return false;

	// The file lives in the archive, so the archive's own time tells when it changed.
	const std::filesystem::file_time_type time = std::filesystem::last_write_time(addonPath, error);
	if (error)
		return false;

	nSize = static_cast<uint64>(pFile->Size());
	nStamp = static_cast<int64>(time.time_since_epoch().count());
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: changes one entry of the addon list and saves the file
// Input  : *pszName - entry to change, or null to change the one at 'nIndex'
//-----------------------------------------------------------------------------
static bool AddonManager_SetEnabled(const char* const pszName, const size_t nIndex, const bool bEnabled)
{
	std::lock_guard<std::mutex> lock(s_AddonsMutex);

	vector<AddonListEntry_t> vecEntries;
	if (!AddonManager_ReconcileIn(s_ModDir, vecEntries))
	{
		Warning(eDLL_T::FS, "Addons cannot be changed before the engine has loaded its search paths.\n");
		return false;
	}

	size_t nEntry = nIndex;

	if (pszName)
	{
		nEntry = 0;
		while (nEntry < vecEntries.size() && !AddonManager_EqualsNoCase(vecEntries[nEntry].m_Name, pszName))
			++nEntry;
	}

	if (nEntry >= vecEntries.size())
	{
		if (pszName)
			Warning(eDLL_T::FS, "Addon '%s' is not installed.\n", pszName);
		else
			Warning(eDLL_T::FS, "Addon index %zu is out of range (%zu installed).\n", nIndex, vecEntries.size());

		return false;
	}

	if (vecEntries[nEntry].m_bEnabled == bEnabled)
		return true;

	vecEntries[nEntry].m_bEnabled = bEnabled;

	const std::filesystem::path listFile = s_ModDir / ADDONS_LIST_FILE_NAME;
	if (!AddonList_Save(listFile, vecEntries))
	{
		Warning(eDLL_T::FS, "Addon list '%s' could not be written.\n", listFile.string().c_str());
		return false;
	}

	s_LastEntries = vecEntries;
	s_bHasLastEntries = true;
	AddonManager_BumpRevision();
	return true;
}

bool Addons_SetEnabled(const char* pszName, bool bEnabled)
{
	return pszName && AddonManager_SetEnabled(pszName, 0, bEnabled);
}

bool Addons_SetEnabledByIndex(size_t nIndex, bool bEnabled)
{
	return AddonManager_SetEnabled(nullptr, nIndex, bEnabled);
}

bool Addons_Apply()
{
	if (!s_pfnApply || AddonManager_GetModDirectory().empty())
	{
		Warning(eDLL_T::FS, "Addons cannot be applied before the engine has loaded its search paths.\n");
		return false;
	}

	s_pfnApply();
	AddonManager_BumpRevision();
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: collects the per-key override patches of one target path
//-----------------------------------------------------------------------------
bool Addons_GetOverrides(const char* const pszTarget, vector<std::string>& vecPatches)
{
	vecPatches.clear();

	if (!pszTarget || !pszTarget[0] || pszTarget[0] == '\\' || strchr(pszTarget, ':') || strstr(pszTarget, ".."))
		return false;

	vector<AddonListEntry_t> vecEntries;
	bool bReconcile = false;
	{
		std::lock_guard<std::mutex> lock(s_AddonsMutex);
		if (s_bHasLastEntries)
			vecEntries = s_LastEntries;
		else
			bReconcile = true;
	}

	if (bReconcile)
	{
		if (!AddonManager_Reconcile(vecEntries))
			return false;
	}

	const std::filesystem::path modDir = AddonManager_GetModDirectory();
	if (modDir.empty())
		return false;

	const string svPatch = string("overrides/") + pszTarget;
	// The engine asks for the playlist under either name; accept a patch under
	// the alias too, preferring the canonical file.
	const string svAliasPatch = strcmp(pszTarget, "playlists.txt") == 0
		? string("overrides/tfoplaylists.txt") : string();

	// First listed addon wins, so apply the list back to front.
	for (size_t i = vecEntries.size(); i-- > 0;)
	{
		const AddonListEntry_t& entry = vecEntries[i];
		if (!entry.m_bEnabled)
			continue;

		std::filesystem::path addonPath;
		if (!AddonManager_GetAddonPath(entry.m_Name.c_str(), addonPath))
			continue;

		const bool bArchive = AddonManager_IsArchiveName(entry.m_Name);
		string svText;

		if (!AddonManager_ReadAddonFile(addonPath, bArchive, svPatch.c_str(), ADDONS_MAX_OVERRIDE_SIZE, svText))
		{
			if (svAliasPatch.empty()
				|| !AddonManager_ReadAddonFile(addonPath, bArchive, svAliasPatch.c_str(), ADDONS_MAX_OVERRIDE_SIZE, svText))
			{
				continue;
			}
		}

		vecPatches.push_back(std::move(svText));
	}

	return !vecPatches.empty();
}

bool Addons_TryGetEnabledPaths(vector<string>& vecPaths)
{
	if (!ModFileCache().TryGetEnabledAddonDirectories(vecPaths))
		return false;

	vector<std::filesystem::path> vecArchives;
	VPKMount_GetAddonPaths(vecArchives);

	for (const std::filesystem::path& archive : vecArchives)
		vecPaths.push_back(archive.string());

	return true;
}
