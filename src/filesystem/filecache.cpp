//===========================================================================//
//
// Purpose: In-memory index of the loose files that override packed content.
//
// One background thread owns the index. It publishes immutable snapshots;
// lookups read the current snapshot without taking a lock.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/filecache.h"
#include "vpklib/packedstore.h"

#include <system_error>
#include <unordered_set>

constexpr wchar_t MODFILE_ADDONS_DIR[] = L"addons";
constexpr char MODFILE_ADDONLIST_NAME[] = "addonlist.txt";

// Content the SDK ships ('src/resource/r1delta/platform', installed by the
// build into '<root>\r1delta\platform'): files under it take the place of the
// same relative path in the mod directory, which in a test root reaches the
// content checkout through junctions, and of packed content (r5sdk's name for
// the same layer).
constexpr wchar_t MODFILE_PLATFORM_DIR[] = L"platform";

// Roots before the addons: the platform layer, then the mod directory.
constexpr size_t MODFILE_PLATFORM_ROOT = 0;
constexpr size_t MODFILE_BASE_ROOTS = 2;

// Changes below a root usually come in bursts (a copy, an extraction); the
// index is redone once the burst had this long to finish.
constexpr DWORD MODFILE_CHANGE_SETTLE_MS = 150;

constexpr DWORD MODFILE_CHANGE_FILTER = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME;

constexpr wchar_t ASCII_FIRST_PRINTABLE_W = 0x20;
constexpr wchar_t ASCII_LAST_PRINTABLE_W = 0x7E;

//-----------------------------------------------------------------------------
// Purpose: converts a file name to ASCII
// Output : false when it has characters a lookup can never carry
//-----------------------------------------------------------------------------
static bool ModFileCache_ToAscii(const wchar_t* const pwszName, string& svName)
{
	svName.clear();

	for (const wchar_t* p = pwszName; *p; ++p)
	{
		if (*p < ASCII_FIRST_PRINTABLE_W || *p > ASCII_LAST_PRINTABLE_W)
			return false;

		svName.push_back(static_cast<char>(*p));
	}

	return !svName.empty();
}

static string ModFileCache_Lower(const std::string_view svValue)
{
	string svLower(svValue);
	for (char& c : svLower)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svLower;
}

//-----------------------------------------------------------------------------
// Purpose: indexes the regular files below a directory
// Input  : &svAbsDir     - directory to list, without a trailing separator
//          &svRelPrefix  - its path relative to the root, with a trailing
//                          separator unless it is the root
//          &files        - receives normalized path -> path as on disk
//          bModRoot      - skip the 'addons' and 'platform' children (root of
//                          the mod directory; both are roots of their own)
//-----------------------------------------------------------------------------
template <typename FileMap>
static void ModFileCache_ScanDirectory(const wstring& svAbsDir, const string& svRelPrefix, FileMap& files, const bool bModRoot)
{
	WIN32_FIND_DATAW findData;
	const HANDLE hFind = FindFirstFileExW((svAbsDir + L"\\*").c_str(), FindExInfoBasic, &findData,
		FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);

	if (hFind == INVALID_HANDLE_VALUE)
		return;

	string svName;

	do
	{
		const wchar_t* const pwszName = findData.cFileName;

		if (pwszName[0] == L'.' && (!pwszName[1] || (pwszName[1] == L'.' && !pwszName[2])))
			continue;

		if (!ModFileCache_ToAscii(pwszName, svName))
			continue;

		if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		{
			if (bModRoot && (_wcsicmp(pwszName, MODFILE_ADDONS_DIR) == 0 || _wcsicmp(pwszName, MODFILE_PLATFORM_DIR) == 0))
				continue;

			ModFileCache_ScanDirectory(svAbsDir + L"\\" + pwszName, svRelPrefix + svName + "\\", files, false);
		}
		else
		{
			string svRelPath = svRelPrefix + svName;
			string svKey = ModFileCache_Lower(svRelPath);
			files.emplace(std::move(svKey), std::move(svRelPath));
		}
	}
	while (FindNextFileW(hFind, &findData));

	FindClose(hFind);
}

//-----------------------------------------------------------------------------
// Purpose: normalizes a requested path into the form the index is keyed by
//-----------------------------------------------------------------------------
size_t CModFileCache::NormalizePath(const char* pszPath, char* pszBuf, size_t nBufSize)
{
	if (!pszPath || !pszPath[0] || !nBufSize)
		return 0;

	if (pszPath[0] == '/' || pszPath[0] == '\\' || pszPath[1] == ':')
		return 0;

	size_t nLen = 0;
	bool bFirstSegment = true;
	const char* p = pszPath;

	while (*p)
	{
		const char* const pszSegment = p;

		while (*p && *p != '/' && *p != '\\')
		{
			if (!isprint(static_cast<unsigned char>(*p)))
				return 0;

			++p;
		}

		const size_t nSegmentLen = static_cast<size_t>(p - pszSegment);
		const bool bLastSegment = *p == '\0';

		while (*p == '/' || *p == '\\')
			++p;

		// A path that ends in a separator names a directory.
		if (!bLastSegment && *p == '\0')
			return 0;

		const bool bWasFirst = bFirstSegment;
		bFirstSegment = false;

		if (nSegmentLen == 1 && (pszSegment[0] == '.' || (bWasFirst && pszSegment[0] == '*')))
			continue;

		if (nSegmentLen == 2 && pszSegment[0] == '.' && pszSegment[1] == '.')
		{
			if (!nLen)
				return 0;

			while (nLen > 0 && pszBuf[nLen - 1] != '\\')
				--nLen;

			if (nLen > 0)
				--nLen;

			continue;
		}

		const size_t nNeeded = nSegmentLen + (nLen > 0 ? 1 : 0);
		if (nLen + nNeeded >= nBufSize)
			return 0;

		if (nLen > 0)
			pszBuf[nLen++] = '\\';

		for (size_t i = 0; i < nSegmentLen; ++i)
			pszBuf[nLen++] = static_cast<char>(tolower(static_cast<unsigned char>(pszSegment[i])));
	}

	pszBuf[nLen] = '\0';
	return nLen;
}

CModFileCache::~CModFileCache()
{
	if (!m_Thread.joinable())
		return;

	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_bStop = true;
	}

	SetEvent(m_hWake);
	m_Published.notify_all();
	m_Thread.join();
	CloseHandle(m_hWake);
}

//-----------------------------------------------------------------------------
// Purpose: starts the background index of a mod directory
//-----------------------------------------------------------------------------
void CModFileCache::Start(const std::filesystem::path& baseDir)
{
	if (m_bStarted.exchange(true, std::memory_order_acq_rel))
		return;

	std::error_code error;
	m_BaseDir = std::filesystem::absolute(baseDir, error);
	if (error)
		m_BaseDir = baseDir;

	m_BaseDir = m_BaseDir.lexically_normal();
	m_hWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	m_Thread = std::thread([this]() { ScanThread(); });
}

//-----------------------------------------------------------------------------
// Purpose: indexes the SDK's platform layer, the mod directory and the
//          enabled addon directories
//-----------------------------------------------------------------------------
std::shared_ptr<const CModFileCache::Snapshot_t> CModFileCache::BuildSnapshot(const std::filesystem::path& addonRoot) const
{
	std::shared_ptr<Snapshot_t> pSnapshot = std::make_shared<Snapshot_t>();

	// Always present (empty when the directory is missing) so the base roots
	// keep their indices.
	const std::filesystem::path platformDir = m_BaseDir / MODFILE_PLATFORM_DIR;
	Root_t& platform = pSnapshot->m_Roots.emplace_back();
	platform.m_Path = VPK_PathToString(platformDir);
	ModFileCache_ScanDirectory(platformDir.wstring(), string(), platform.m_Files, false);

	Root_t& base = pSnapshot->m_Roots.emplace_back();
	base.m_Path = VPK_PathToString(m_BaseDir);
	ModFileCache_ScanDirectory(m_BaseDir.wstring(), string(), base.m_Files, true);

	static_assert(MODFILE_PLATFORM_ROOT == 0 && MODFILE_BASE_ROOTS == 2, "the platform layer, then the mod directory");

	if (addonRoot.empty())
		return pSnapshot;

	const std::filesystem::path listFile = addonRoot.parent_path() / MODFILE_ADDONLIST_NAME;
	vector<AddonListEntry_t> vecEntries;

	switch (AddonList_Load(listFile, vecEntries))
	{
	case AddonListLoad_t::LOADED:
		break;
	case AddonListLoad_t::MISSING:
		return pSnapshot;
	case AddonListLoad_t::INVALID:
		Warning(eDLL_T::FS, "Addon list '%s' could not be parsed; addon file replacements are disabled until it is fixed.\n",
			listFile.string().c_str());
		return pSnapshot;
	}

	for (const AddonListEntry_t& entry : vecEntries)
	{
		if (!entry.m_bEnabled)
			continue;

		std::filesystem::path addonDir = addonRoot / entry.m_Name;
		std::error_code error;

		// Addon archives are listed too; only directories hold loose files.
		if (!std::filesystem::is_directory(addonDir, error))
			continue;

		Root_t root;
		root.m_Path = VPK_PathToString(addonDir);
		ModFileCache_ScanDirectory(addonDir.wstring(), string(), root.m_Files, false);
		pSnapshot->m_Roots.push_back(std::move(root));
	}

	return pSnapshot;
}

// Caller holds m_Mutex.
void CModFileCache::CommitSnapshot(const uint64 nGeneration, std::shared_ptr<const Snapshot_t> pSnapshot)
{
	m_pSnapshot.store(std::move(pSnapshot), std::memory_order_release);
	m_nPublishedGeneration = nGeneration;
	m_bPublished = true;
}

//-----------------------------------------------------------------------------
// Purpose: gets the published index, waiting for the first one
//-----------------------------------------------------------------------------
std::shared_ptr<const CModFileCache::Snapshot_t> CModFileCache::GetSnapshot()
{
	std::shared_ptr<const Snapshot_t> pSnapshot = m_pSnapshot.load(std::memory_order_acquire);

	if (pSnapshot || !IsStarted())
		return pSnapshot;

	std::unique_lock<std::mutex> lock(m_Mutex);
	m_Published.wait(lock, [this]() { return m_bPublished || m_bStop; });

	return m_pSnapshot.load(std::memory_order_acquire);
}

//-----------------------------------------------------------------------------
// Purpose: owner of the index; rebuilds it on request and on file changes
//-----------------------------------------------------------------------------
void CModFileCache::ScanThread()
{
	for (;;)
	{
		std::filesystem::path addonRoot;
		uint64 nGeneration;
		bool bSuspended;
		bool bCurrent;
		{
			std::lock_guard<std::mutex> lock(m_Mutex);

			if (m_bStop)
				return;

			bSuspended = m_RescanState.IsSuspended();
			nGeneration = m_RescanState.Generation();
			bCurrent = m_bPublished && m_nPublishedGeneration == nGeneration;
			addonRoot = m_AddonRoot;
		}

		if (bSuspended)
		{
			WaitForSingleObject(m_hWake, INFINITE);
			continue;
		}

		// Watching starts before the scan, so a change made while scanning is
		// not lost. The wake event comes first: it wins when both are set.
		HANDLE handles[3] = { m_hWake };
		DWORD nHandles = 1;

		for (const std::filesystem::path* pDir : { &m_BaseDir, &addonRoot })
		{
			if (pDir->empty())
				continue;

			const HANDLE hChange = FindFirstChangeNotificationW(pDir->c_str(), TRUE, MODFILE_CHANGE_FILTER);
			if (hChange != INVALID_HANDLE_VALUE)
				handles[nHandles++] = hChange;
		}

		// A snapshot published by PublishAddonRoot for this generation is
		// current; only the watches had to be renewed.
		if (!bCurrent)
		{
			std::shared_ptr<const Snapshot_t> pSnapshot = BuildSnapshot(addonRoot);

			std::lock_guard<std::mutex> lock(m_Mutex);
			bCurrent = m_RescanState.CanPublish(nGeneration);

			if (bCurrent)
				CommitSnapshot(nGeneration, std::move(pSnapshot));
		}

		if (bCurrent)
		{
			m_Published.notify_all();

			for (;;)
			{
				const DWORD nResult = WaitForMultipleObjects(nHandles, handles, FALSE, INFINITE);

				if (nResult == WAIT_OBJECT_0)
				{
					std::lock_guard<std::mutex> lock(m_Mutex);

					if (m_bStop || !m_RescanState.CanPublish(nGeneration))
						break;

					continue;
				}

				// A change below a root, or a failed wait: index again once
				// the burst of changes had time to finish.
				Sleep(MODFILE_CHANGE_SETTLE_MS);

				std::lock_guard<std::mutex> lock(m_Mutex);
				m_RescanState.RequestRescan();
				break;
			}
		}

		for (DWORD i = 1; i < nHandles; ++i)
			FindCloseChangeNotification(handles[i]);
	}
}

//-----------------------------------------------------------------------------
// Purpose: resolves a normalized relative path to the file that overrides it
//-----------------------------------------------------------------------------
bool CModFileCache::Resolve(std::string_view svNormalizedPath, char* pszResolved, size_t nResolvedSize, ModFileScope_t scope)
{
	if (svNormalizedPath.empty() || !pszResolved || !nResolvedSize)
		return false;

	const std::shared_ptr<const Snapshot_t> pSnapshot = GetSnapshot();
	if (!pSnapshot)
		return false;

	const vector<Root_t>& vecRoots = pSnapshot->m_Roots;
	const size_t nRoots = vecRoots.size();
	const size_t nBegin = scope == ModFileScope_t::BASE ? nRoots - 1 : 0;
	const size_t nEnd = scope == ModFileScope_t::OVERRIDES ? nRoots - 1 : nRoots;

	for (size_t i = nBegin; i < nEnd; ++i)
	{
		const size_t nRoot = i == 0 ? MODFILE_PLATFORM_ROOT : (i + 1 < nRoots ? i + 1 : 1);
		const Root_t& root = vecRoots[nRoot];

		const auto it = root.m_Files.find(svNormalizedPath);
		if (it == root.m_Files.end())
			continue;

		const size_t nNeeded = root.m_Path.size() + 1 + it->second.size() + 1;
		if (nNeeded > nResolvedSize)
			return false;

		memcpy(pszResolved, root.m_Path.data(), root.m_Path.size());
		pszResolved[root.m_Path.size()] = '\\';
		memcpy(pszResolved + root.m_Path.size() + 1, it->second.c_str(), it->second.size() + 1);
		return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: lists the indexed files and subdirectories of a directory
//-----------------------------------------------------------------------------
void CModFileCache::FindFiles(const char* pszDirectory, const char* pszPattern,
	vector<string>& vecFiles, vector<string>* pvecDirs)
{
	if (!pszPattern || !pszPattern[0])
		return;

	char szDir[MODFILE_MAX_PATH];
	size_t nDirLen = 0;

	if (pszDirectory && pszDirectory[0])
	{
		nDirLen = NormalizePath(pszDirectory, szDir, sizeof(szDir) - 1);
		if (!nDirLen)
			return;

		szDir[nDirLen++] = '\\';
	}

	const std::string_view svPrefix(szDir, nDirLen);
	const std::string_view svPattern(pszPattern);

	const std::shared_ptr<const Snapshot_t> pSnapshot = GetSnapshot();
	if (!pSnapshot)
		return;

	std::unordered_set<string> seenFiles;
	std::unordered_set<string> seenDirs;

	const size_t nRoots = pSnapshot->m_Roots.size();
	for (size_t i = 0; i < nRoots; ++i)
	{
		const size_t nRoot = i == 0 ? MODFILE_PLATFORM_ROOT : (i + 1 < nRoots ? i + 1 : 1);
		const Root_t& root = pSnapshot->m_Roots[nRoot];
		for (const auto& [svKey, svDiskPath] : root.m_Files)
		{
			if (svKey.size() <= svPrefix.size() || svKey.compare(0, svPrefix.size(), svPrefix) != 0)
				continue;

			const size_t nNameEnd = svKey.find('\\', svPrefix.size());
			const size_t nNameLen = (nNameEnd == string::npos ? svKey.size() : nNameEnd) - svPrefix.size();

			// The key is the disk path lowercased, so offsets carry over.
			const std::string_view svName = std::string_view(svDiskPath).substr(svPrefix.size(), nNameLen);
			const bool bIsDir = nNameEnd != string::npos;

			if ((bIsDir && !pvecDirs) || !VPK_WildcardMatch(svPattern, svName))
				continue;

			if ((bIsDir ? seenDirs : seenFiles).emplace(svKey.substr(svPrefix.size(), nNameLen)).second)
				(bIsDir ? *pvecDirs : vecFiles).emplace_back(svName);
		}
	}
}

void CModFileCache::RequestRescan()
{
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_RescanState.RequestRescan();
	}

	if (m_hWake)
		SetEvent(m_hWake);
}

void CModFileCache::BeginAddonSearchPathUpdate()
{
	// The update supersedes the first index, but lookups made by other
	// threads meanwhile still need one to exist.
	GetSnapshot();
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_RescanState.BeginSearchPathUpdate();
	}

	if (m_hWake)
		SetEvent(m_hWake);
}

//-----------------------------------------------------------------------------
// Purpose: sets the addon root and, inside an update bracket, indexes it now
//-----------------------------------------------------------------------------
bool CModFileCache::PublishAddonRoot(const std::filesystem::path& addonRoot)
{
	if (addonRoot.empty())
		return false;

	std::error_code error;
	std::filesystem::path root = std::filesystem::absolute(addonRoot, error);
	if (error)
		return false;

	root = root.lexically_normal();
	std::filesystem::create_directories(root, error);

	if (error)
		Warning(eDLL_T::FS, "Could not create directory '%s': %s\n", root.string().c_str(), error.message().c_str());

	uint64 nGeneration = 0;
	bool bSuspended;
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_AddonRoot = root;
		bSuspended = m_RescanState.IsSuspended();

		if (bSuspended)
			nGeneration = m_RescanState.Generation();
		else
			m_RescanState.RequestRescan();
	}

	if (!bSuspended || !IsStarted())
	{
		if (m_hWake)
			SetEvent(m_hWake);

		return false;
	}

	std::shared_ptr<const Snapshot_t> pSnapshot = BuildSnapshot(root);
	{
		std::lock_guard<std::mutex> lock(m_Mutex);

		if (!m_RescanState.IsSuspended() || m_RescanState.Generation() != nGeneration)
			return false;

		CommitSnapshot(nGeneration, std::move(pSnapshot));
	}

	m_Published.notify_all();
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: ends an update bracket
//-----------------------------------------------------------------------------
bool CModFileCache::EndAddonSearchPathUpdate()
{
	std::unique_lock<std::mutex> lock(m_Mutex);

	const uint64 nGenerationBefore = m_RescanState.Generation();
	const AddonSearchPathUpdateEnd_t completion = m_RescanState.EndSearchPathUpdate();

	if (completion == AddonSearchPathUpdateEnd_t::UNMATCHED)
	{
		lock.unlock();
		Warning(eDLL_T::FS, "Addon search path update ended without a matching begin.\n");
		return false;
	}

	if (completion == AddonSearchPathUpdateEnd_t::NESTED)
		return false;

	const uint64 nTarget = m_RescanState.Generation();

	if (!IsStarted())
		return false;

	if (m_bPublished && m_nPublishedGeneration == nGenerationBefore)
	{
		// PublishAddonRoot indexed inside this bracket and nothing asked for
		// a rescan since, so that index already reflects the change.
		m_nPublishedGeneration = nTarget;
	}

	SetEvent(m_hWake);
	m_Published.wait(lock, [this, nTarget]() { return m_bStop || m_nPublishedGeneration >= nTarget; });

	return m_nPublishedGeneration >= nTarget;
}

bool CModFileCache::TryGetEnabledAddonDirectories(vector<string>& vecDirs) const
{
	const std::shared_ptr<const Snapshot_t> pSnapshot = m_pSnapshot.load(std::memory_order_acquire);
	if (!pSnapshot)
		return false;

	vecDirs.clear();
	for (size_t i = MODFILE_BASE_ROOTS; i < pSnapshot->m_Roots.size(); ++i)
		vecDirs.push_back(pSnapshot->m_Roots[i].m_Path);

	return true;
}

CModFileCache& ModFileCache()
{
	// Never destroyed: joining the scan thread from a static destructor
	// would run under the loader lock, which the exiting thread needs.
	static CModFileCache* const s_pModFileCache = new CModFileCache();
	return *s_pModFileCache;
}
