//===========================================================================//
//
// Purpose: The VPK archives the game reads content from.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/vpkmount.h"
#include "vpklib/packedstore_cache.h"

typedef vector<std::shared_ptr<const CPackedStore>> VPKStoreList_t;

static std::filesystem::path s_BaseDir;
static EPackedStoreTargets s_BaseTarget = EPackedStoreTargets::STORE_TARGET_CLIENT;
static string s_BaseLanguage;
static bool s_bBaseSet = false;

static std::once_flag s_BaseOnce;
static std::shared_ptr<const CPackedStore> s_pBaseStore;

// Replaced as a whole on every change, so lookups never take the mutex.
static std::mutex s_AddonMutex;
static std::atomic<std::shared_ptr<const VPKStoreList_t>> s_pAddonStores;

//-----------------------------------------------------------------------------
// Purpose: sets the directory, target and language of the base archives
//-----------------------------------------------------------------------------
void VPKMount_SetBase(const std::filesystem::path& vpkDir, EPackedStoreTargets target, const char* pszLanguage)
{
	s_BaseDir = vpkDir;
	s_BaseTarget = target;
	s_BaseLanguage = pszLanguage;
	for (char& c : s_BaseLanguage)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	s_bBaseSet = true;
}

//-----------------------------------------------------------------------------
// Purpose: builds the index of the base archives
//-----------------------------------------------------------------------------
static void VPKMount_BuildBase()
{
	if (!s_bBaseSet)
		return;

	VPKIndexStats_t stats;
	s_pBaseStore = CPackedStore::CreateFromDirectory(s_BaseDir, s_BaseTarget, s_BaseLanguage, &stats);

	if (!s_pBaseStore)
	{
		Warning(eDLL_T::FS, "VPK directory '%s' cannot be read; no packed content is available\n", s_BaseDir.string().c_str());
		return;
	}

	Msg(eDLL_T::FS, "VPK ready: %zu archives, %zu files, %llu bytes indexed in %llums, source=%s\n",
		stats.m_nArchiveCount, stats.m_nEntryCount, static_cast<unsigned long long>(stats.m_nIndexedBytes),
		static_cast<unsigned long long>(stats.m_nElapsedMs), stats.m_bFromCache ? "cache" : "scan");

	if (!stats.m_bFromCache && !stats.m_bCacheStored)
		Warning(eDLL_T::FS, "VPK index cache '%s' could not be written\n", stats.m_CachePath.string().c_str());
}

std::shared_ptr<const CPackedStore> VPKMount_GetBase()
{
	std::call_once(s_BaseOnce, &VPKMount_BuildBase);
	return s_pBaseStore;
}

//-----------------------------------------------------------------------------
// Purpose: starts the level-load prefetch on the base and mounted addon stores
//-----------------------------------------------------------------------------
void VPKMount_BeginLevelLoad(const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify)
{
	vector<std::shared_ptr<const CPackedStore>> vecStores;

	if (const std::shared_ptr<const CPackedStore> pBase = VPKMount_GetBase())
		vecStores.push_back(pBase);

	if (const std::shared_ptr<const VPKStoreList_t> pAddons = s_pAddonStores.load(std::memory_order_acquire))
	{
		for (const std::shared_ptr<const CPackedStore>& pAddon : *pAddons)
		{
			if (pAddon)
				vecStores.push_back(pAddon);
		}
	}

	if (!vecStores.empty())
		VPKPrefetch_Begin(vecStores, VPKCache_GetRootKey(s_BaseDir) + "|" + s_BaseLanguage,
			pszLevel, nThreads, nBudgetBytes, bVerify);
}

bool VPKMount_EndLevelLoad(bool bStore, VPKPrefetchStats_t& stats)
{
	return VPKPrefetch_End(bStore, stats);
}

//-----------------------------------------------------------------------------
// Purpose: mounts an addon archive
//-----------------------------------------------------------------------------
bool VPKMount_AddAddon(const std::filesystem::path& dirFile)
{
	// Entries of an addon archive may reference the delta pack of the base.
	std::shared_ptr<const CPackedStore> pStore = CPackedStore::CreateFromArchive(dirFile, s_BaseDir);
	if (!pStore)
		return false;

	pStore->VerifyPackFiles();

	std::lock_guard<std::mutex> lock(s_AddonMutex);

	const std::shared_ptr<const VPKStoreList_t> pCurrent = s_pAddonStores.load(std::memory_order_acquire);
	std::shared_ptr<VPKStoreList_t> pUpdated = pCurrent ? std::make_shared<VPKStoreList_t>(*pCurrent) : std::make_shared<VPKStoreList_t>();

	pUpdated->push_back(std::move(pStore));
	s_pAddonStores.store(std::move(pUpdated), std::memory_order_release);
	return true;
}

void VPKMount_RemoveAllAddons()
{
	std::lock_guard<std::mutex> lock(s_AddonMutex);
	s_pAddonStores.store(nullptr, std::memory_order_release);
}

void VPKMount_GetAddonPaths(vector<std::filesystem::path>& vecPaths)
{
	const std::shared_ptr<const VPKStoreList_t> pStores = s_pAddonStores.load(std::memory_order_acquire);
	if (!pStores)
		return;

	for (const std::shared_ptr<const CPackedStore>& pStore : *pStores)
		vecPaths.push_back(pStore->GetArchives().front().m_Path);
}

std::shared_ptr<const CPackedStore> VPKMount_FindAddonStore(const std::filesystem::path& dirFile)
{
	const std::shared_ptr<const VPKStoreList_t> pStores = s_pAddonStores.load(std::memory_order_acquire);
	if (!pStores)
		return nullptr;

	const std::filesystem::path normalized = dirFile.lexically_normal();
	for (const std::shared_ptr<const CPackedStore>& pStore : *pStores)
	{
		if (!pStore || pStore->GetArchives().empty())
			continue;
		const std::filesystem::path mounted = pStore->GetArchives().front().m_Path.lexically_normal();
		if (_wcsicmp(mounted.c_str(), normalized.c_str()) == 0)
			return pStore;
	}

	return nullptr;
}

std::unique_ptr<CPackedStoreFile> VPKMount_OpenAddonFile(const char* pszPath)
{
	const std::shared_ptr<const VPKStoreList_t> pStores = s_pAddonStores.load(std::memory_order_acquire);
	if (!pStores)
		return nullptr;

	for (const std::shared_ptr<const CPackedStore>& pStore : *pStores)
	{
		if (std::unique_ptr<CPackedStoreFile> pFile = CPackedStoreFile::Open(pStore, pszPath))
			return pFile;
	}

	return nullptr;
}

std::unique_ptr<CPackedStoreFile> VPKMount_OpenBaseFile(const char* pszPath)
{
	return CPackedStoreFile::Open(VPKMount_GetBase(), pszPath);
}

bool VPKMount_GetAddonFileSize(const char* pszPath, uint64& nSize)
{
	const std::shared_ptr<const VPKStoreList_t> pStores = s_pAddonStores.load(std::memory_order_acquire);
	if (!pStores)
		return false;

	for (const std::shared_ptr<const CPackedStore>& pStore : *pStores)
	{
		if (pStore->GetFileSize(pszPath, nSize))
			return true;
	}

	return false;
}

bool VPKMount_GetBaseFileSize(const char* pszPath, uint64& nSize)
{
	const std::shared_ptr<const CPackedStore> pBase = VPKMount_GetBase();
	return pBase && pBase->GetFileSize(pszPath, nSize);
}

void VPKMount_FindFiles(const char* pszDirectory, const char* pszPattern,
	vector<string>& vecFiles, vector<string>* pvecDirs)
{
	if (const std::shared_ptr<const VPKStoreList_t> pStores = s_pAddonStores.load(std::memory_order_acquire))
	{
		for (const std::shared_ptr<const CPackedStore>& pStore : *pStores)
			pStore->FindFiles(pszDirectory, pszPattern, vecFiles, pvecDirs);
	}

	if (const std::shared_ptr<const CPackedStore> pBase = VPKMount_GetBase())
		pBase->FindFiles(pszDirectory, pszPattern, vecFiles, pvecDirs);
}
