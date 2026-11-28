//===========================================================================//
//
// Purpose: In-memory index of the loose files that override packed content:
//          the SDK's platform layer ('<root>\r1delta\platform'), enabled addon
//          directories in list order, then ordinary mod content under
//          '<root>\r1delta' (except its 'addons' and 'platform' children).
//          Independent of the game.
//
//===========================================================================//
#ifndef FILECACHE_H
#define FILECACHE_H

#include "tier0/platform.h"

#include "filesystem/addonlist_state.h"

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

// Longest relative path the cache resolves, including the terminator.
constexpr size_t MODFILE_MAX_PATH = 260;

enum class ModFileScope_t
{
	ALL,
	// Platform and enabled loose addons, before addon archives.
	OVERRIDES,
	// Ordinary mod content, after addon archives.
	BASE,
};

class CModFileCache
{
public:
	CModFileCache() = default;
	~CModFileCache();

	CModFileCache(const CModFileCache&) = delete;
	CModFileCache& operator=(const CModFileCache&) = delete;

	// Starts indexing 'baseDir' on a background thread. The index is redone
	// when a file or directory below an indexed root is created, deleted or
	// renamed, and on the requests below. Lookups made before the first index
	// is complete wait for it. Before Start, nothing resolves.
	void Start(const std::filesystem::path& baseDir);

	// Lowercases, converts separators to '\', drops '.' segments, repeated
	// separators and a leading '*' segment and resolves '..'. Returns the
	// length written, or 0 for a path the cache never resolves: empty,
	// absolute, with a drive, with a trailing separator, with characters
	// outside printable ASCII, leaving the root, or longer than 'nBufSize'.
	static size_t NormalizePath(const char* pszPath, char* pszBuf, size_t nBufSize);

	// Looks a normalized relative path up: platform, enabled addons in list
	// order, then ordinary mod content. Scopes let the filesystem insert addon
	// archives before ordinary mod content without demoting platform overlays.
	bool Resolve(std::string_view svNormalizedPath, char* pszResolved, size_t nResolvedSize,
		ModFileScope_t scope = ModFileScope_t::ALL);

	// Appends the files of 'pszDirectory' (relative) whose name matches
	// 'pszPattern' ('*' and '?'), and with 'pvecDirs' its matching
	// subdirectories. A name present in several roots is listed once.
	void FindFiles(const char* pszDirectory, const char* pszPattern,
		std::vector<std::string>& vecFiles, std::vector<std::string>* pvecDirs = nullptr);

	// Asks for a new index; returns without waiting for it.
	void RequestRescan();

	// Brackets a change of the addon set. Between the calls the background
	// thread does not publish, and PublishAddonRoot indexes on the calling
	// thread. The outermost End returns once an index made after the change
	// is published, and tells whether that happened.
	void BeginAddonSearchPathUpdate();
	bool EndAddonSearchPathUpdate();

	// Sets the directory that holds the addon directories; its parent holds
	// 'addonlist.txt'. Returns true when a new index was published by this
	// call, which is the case inside an update bracket.
	bool PublishAddonRoot(const std::filesystem::path& addonRoot);

	// Copies the enabled addon directories of the published index. False
	// when there is none yet; never waits.
	bool TryGetEnabledAddonDirectories(std::vector<std::string>& vecDirs) const;

	inline bool IsStarted() const { return m_bStarted.load(std::memory_order_acquire); }

private:
	struct StringHash_t
	{
		using is_transparent = void;
		size_t operator()(const std::string_view svKey) const noexcept { return std::hash<std::string_view>{}(svKey); }
		size_t operator()(const std::string& svKey) const noexcept { return std::hash<std::string_view>{}(svKey); }
	};

	struct Root_t
	{
		std::string m_Path; // Absolute, without a trailing separator.
		// Normalized relative path to the relative path as spelled on disk.
		std::unordered_map<std::string, std::string, StringHash_t, std::equal_to<>> m_Files;
	};

	struct Snapshot_t
	{
		// The platform layer, the mod directory, then the enabled addon
		// directories in list order.
		std::vector<Root_t> m_Roots;
	};

	std::shared_ptr<const Snapshot_t> BuildSnapshot(const std::filesystem::path& addonRoot) const;
	void CommitSnapshot(const uint64 nGeneration, std::shared_ptr<const Snapshot_t> pSnapshot);
	std::shared_ptr<const Snapshot_t> GetSnapshot();
	void ScanThread();

	std::filesystem::path m_BaseDir;

	mutable std::mutex m_Mutex;
	std::condition_variable m_Published;
	CAddonRescanState m_RescanState;
	uint64 m_nPublishedGeneration = 0;
	bool m_bPublished = false;
	bool m_bStop = false;
	std::filesystem::path m_AddonRoot;

	std::atomic<std::shared_ptr<const Snapshot_t>> m_pSnapshot;
	std::atomic<bool> m_bStarted{ false };

	// Auto-reset event that wakes the scan thread.
	void* m_hWake = nullptr;
	std::thread m_Thread;
};

// The game's instance.
CModFileCache& ModFileCache();

#endif // FILECACHE_H
