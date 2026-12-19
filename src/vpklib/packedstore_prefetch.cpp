//===========================================================================//
//
// Purpose: Level-load prefetch of decoded VPK chunks.
//
// A level load decodes the same chunks in nearly the same order every time:
// the textures, models and sounds of the level's materials and entities. The
// main thread decodes them one by one (most VPK content is ZSTD or LZHAM
// compressed, 1 MiB per chunk), which on the stock maps is about a third of
// the load. During a load every compressed chunk the store decodes is
// recorded (pack file and offset); at the end the list is written next to the
// index cache. The next load of the same level reads the list and decodes it
// on worker threads in list order, holding a bounded amount of results; a
// decode the game asks for takes the worker's result (waiting for it when a
// worker is on it) and otherwise decodes as before. Nothing the game sees
// changes: the bytes are those of the same chunk, read with the same decoder.
//
// List file layout (little-endian): uint64 magic 'R1VPKLO1', uint32 version,
// string rootKey, string level, uint32 storeCount, per store { uint32
// archiveCount, per archive { string filename, uint64 size, int64 writeTime } };
// uint32 chunkCount, per chunk { uint16 storeIndex, uint32 archiveIndex,
// uint16 packFileIndex, uint64 offset, uint64 compressedSize,
// uint64 uncompressedSize }; uint64 FNV-1a 64 of everything before it.
// A string is a uint32 length followed by its bytes.
//
//===========================================================================//
#include "core/stdafx.h"
#include "vpklib/packedstore_prefetch.h"
#include "vpklib/packedstore_cache.h"

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <unordered_set>

constexpr uint64 VPK_PREFETCH_MAGIC = 0x314F4C4B50565231ULL; // 'R1VPKLO1'
constexpr uint32 VPK_PREFETCH_VERSION = 2;
constexpr uint32 VPK_PREFETCH_MAX_STORES = 1024;
constexpr uint32 VPK_PREFETCH_MAX_CHUNKS = 1u << 20;
constexpr uint32 VPK_PREFETCH_MAX_STRING = 4096;
constexpr uint64 VPK_PREFETCH_MAX_FILE_BYTES = 64ULL * 1024 * 1024;

// A worker result not taken by the time the game took one this many list
// positions later is freed: the game's order changed and it will not come.
constexpr size_t VPK_PREFETCH_STALE_DISTANCE = 2048;

constexpr uint64 VPK_PREFETCH_FNV_BASIS = 14695981039346656037ULL;
constexpr uint64 VPK_PREFETCH_FNV_PRIME = 1099511628211ULL;

namespace
{
	struct ChunkKey_t
	{
		uint16 m_nStoreIndex;
		uint16 m_nPackFileIndex;
		uint32 m_nArchiveIndex;
		uint64 m_nOffset;

		bool operator==(const ChunkKey_t& other) const
		{
			return m_nStoreIndex == other.m_nStoreIndex && m_nArchiveIndex == other.m_nArchiveIndex
				&& m_nPackFileIndex == other.m_nPackFileIndex && m_nOffset == other.m_nOffset;
		}
	};

	struct ChunkKeyHash_t
	{
		size_t operator()(const ChunkKey_t& key) const noexcept
		{
			const uint64 nHigh = (static_cast<uint64>(key.m_nStoreIndex) << 48)
				| (static_cast<uint64>(key.m_nArchiveIndex) << 16)
				| key.m_nPackFileIndex;
			return std::hash<uint64>{}(key.m_nOffset ^ (nHigh * 0x9E3779B97F4A7C15ULL));
		}
	};

	struct ChunkRecord_t
	{
		ChunkKey_t m_Key;
		uint64 m_nCompressedSize;
		uint64 m_nUncompressedSize;
	};

	enum class ItemState_t : uint8
	{
		QUEUED,   // No worker has it yet.
		DECODING, // A worker decodes it.
		READY,    // Decoded, waiting for the game.
		DONE,     // Taken, freed, failed, or decoded by the game itself.
	};

	struct Item_t
	{
		ChunkRecord_t m_Chunk;
		ItemState_t m_State = ItemState_t::QUEUED;
		std::unique_ptr<uint8[]> m_pData;
	};

	struct Session_t
	{
		std::vector<std::shared_ptr<const CPackedStore>> m_vecStores;
		std::string m_RootKey;
		std::string m_Level;
		bool m_bVerify = false;

		std::mutex m_Mutex;
		std::condition_variable m_Changed;

		// The previous load's list, decoded by the workers.
		std::vector<Item_t> m_Items;
		std::unordered_map<ChunkKey_t, size_t, ChunkKeyHash_t> m_ItemIndex;
		size_t m_nNextItem = 0;
		size_t m_nPendingBytes = 0;  // Results in DECODING or READY.
		size_t m_nBudgetBytes = 0;
		size_t m_nHighestTaken = 0;
		size_t m_nStaleCursor = 0;
		bool m_bStop = false;
		std::vector<std::thread> m_Workers;

		// This load's list.
		std::vector<ChunkRecord_t> m_Recorded;
		std::unordered_set<ChunkKey_t, ChunkKeyHash_t> m_RecordedKeys;

		VPKPrefetchStats_t m_Stats;
	};

	// The session the decode path consults; the flag keeps that path free of
	// the shared pointer's lock while no level loads.
	std::atomic<bool> s_bActive{ false };
	std::atomic<std::shared_ptr<Session_t>> s_pSession;
	std::mutex s_BeginEndMutex;
}

//-----------------------------------------------------------------------------
// Purpose: serialization helpers
//-----------------------------------------------------------------------------
template <typename T>
static void Prefetch_Append(vector<uint8>& vecBytes, const T value)
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&value);
	vecBytes.insert(vecBytes.end(), pBytes, pBytes + sizeof(T));
}

static void Prefetch_AppendString(vector<uint8>& vecBytes, const std::string& svValue)
{
	Prefetch_Append(vecBytes, static_cast<uint32>(svValue.size()));
	vecBytes.insert(vecBytes.end(), svValue.begin(), svValue.end());
}

template <typename T>
static bool Prefetch_Read(const uint8*& pCursor, const uint8* const pEnd, T& value)
{
	if (static_cast<size_t>(pEnd - pCursor) < sizeof(T))
		return false;

	memcpy(&value, pCursor, sizeof(T));
	pCursor += sizeof(T);
	return true;
}

static bool Prefetch_ReadString(const uint8*& pCursor, const uint8* const pEnd, std::string& svValue)
{
	uint32 nSize;
	if (!Prefetch_Read(pCursor, pEnd, nSize) || nSize > VPK_PREFETCH_MAX_STRING
		|| static_cast<size_t>(pEnd - pCursor) < nSize)
	{
		return false;
	}

	svValue.assign(reinterpret_cast<const char*>(pCursor), nSize);
	pCursor += nSize;
	return true;
}

static uint64 Prefetch_Hash(const uint8* const pBytes, const size_t nSize)
{
	uint64 nHash = VPK_PREFETCH_FNV_BASIS;

	for (size_t i = 0; i < nSize; ++i)
	{
		nHash ^= pBytes[i];
		nHash *= VPK_PREFETCH_FNV_PRIME;
	}

	return nHash;
}

//-----------------------------------------------------------------------------
// Purpose: loads the list of a level when it was written for these archives
//-----------------------------------------------------------------------------
static bool Prefetch_LoadList(const std::filesystem::path& listPath, const Session_t& session,
	vector<ChunkRecord_t>& vecChunks)
{
	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(listPath, error);

	if (error || nSize < sizeof(uint64) * 2 || nSize > VPK_PREFETCH_MAX_FILE_BYTES)
		return false;

	vector<uint8> vecBytes(static_cast<size_t>(nSize));
	{
		std::ifstream stream(listPath, std::ios::binary);
		if (!stream.read(reinterpret_cast<char*>(vecBytes.data()), static_cast<std::streamsize>(vecBytes.size())))
			return false;
	}

	const uint8* pCursor = vecBytes.data();
	const uint8* const pEnd = vecBytes.data() + vecBytes.size() - sizeof(uint64);

	uint64 nStoredHash;
	memcpy(&nStoredHash, pEnd, sizeof(nStoredHash));
	if (nStoredHash != Prefetch_Hash(vecBytes.data(), vecBytes.size() - sizeof(uint64)))
		return false;

	uint64 nMagic;
	uint32 nVersion;
	std::string svRootKey, svLevel;

	if (!Prefetch_Read(pCursor, pEnd, nMagic) || nMagic != VPK_PREFETCH_MAGIC
		|| !Prefetch_Read(pCursor, pEnd, nVersion) || nVersion != VPK_PREFETCH_VERSION
		|| !Prefetch_ReadString(pCursor, pEnd, svRootKey) || svRootKey != session.m_RootKey
		|| !Prefetch_ReadString(pCursor, pEnd, svLevel) || svLevel != session.m_Level)
	{
		return false;
	}

	uint32 nStores;
	if (!Prefetch_Read(pCursor, pEnd, nStores) || nStores > VPK_PREFETCH_MAX_STORES
		|| nStores != session.m_vecStores.size())
	{
		return false;
	}

	for (const std::shared_ptr<const CPackedStore>& pStore : session.m_vecStores)
	{
		const vector<VPKArchiveStamp_t>& vecArchives = pStore->GetArchives();
		uint32 nArchives;

		if (!Prefetch_Read(pCursor, pEnd, nArchives) || nArchives != vecArchives.size())
			return false;

		for (const VPKArchiveStamp_t& archive : vecArchives)
		{
			std::string svFileName;
			uint64 nArchiveSize;
			int64 nWriteTime;

			if (!Prefetch_ReadString(pCursor, pEnd, svFileName)
				|| !Prefetch_Read(pCursor, pEnd, nArchiveSize)
				|| !Prefetch_Read(pCursor, pEnd, nWriteTime)
				|| svFileName != archive.m_Path.filename().string()
				|| nArchiveSize != archive.m_nSize || nWriteTime != archive.m_nWriteTime)
			{
				return false;
			}
		}
	}

	uint32 nChunks;
	if (!Prefetch_Read(pCursor, pEnd, nChunks) || nChunks > VPK_PREFETCH_MAX_CHUNKS)
		return false;

	vecChunks.resize(nChunks);

	for (ChunkRecord_t& chunk : vecChunks)
	{
		if (!Prefetch_Read(pCursor, pEnd, chunk.m_Key.m_nStoreIndex)
			|| !Prefetch_Read(pCursor, pEnd, chunk.m_Key.m_nArchiveIndex)
			|| !Prefetch_Read(pCursor, pEnd, chunk.m_Key.m_nPackFileIndex)
			|| !Prefetch_Read(pCursor, pEnd, chunk.m_Key.m_nOffset)
			|| !Prefetch_Read(pCursor, pEnd, chunk.m_nCompressedSize)
			|| !Prefetch_Read(pCursor, pEnd, chunk.m_nUncompressedSize)
			|| chunk.m_Key.m_nStoreIndex >= session.m_vecStores.size()
			|| chunk.m_Key.m_nArchiveIndex >= session.m_vecStores[chunk.m_Key.m_nStoreIndex]->GetArchives().size()
			|| chunk.m_nCompressedSize > UINT32_MAX || chunk.m_nUncompressedSize > UINT32_MAX)
		{
			vecChunks.clear();
			return false;
		}
	}

	return pCursor == pEnd;
}

//-----------------------------------------------------------------------------
// Purpose: a copy of this load's list and archive stamps, so the file write
//          runs off the main thread after the level load ends
//-----------------------------------------------------------------------------
struct PrefetchStoreArchive_t
{
	std::string m_svName;
	uint64 m_nSize;
	int64 m_nWriteTime;
};

struct PrefetchStoreTask_t
{
	std::filesystem::path m_ListPath;
	std::string m_RootKey;
	std::string m_Level;
	std::vector<std::vector<PrefetchStoreArchive_t>> m_Stores;
	std::vector<ChunkRecord_t> m_Recorded;
};

static vector<uint8> Prefetch_BuildListBytes(const PrefetchStoreTask_t& task)
{
	vector<uint8> vecBytes;
	vecBytes.reserve(128 + task.m_Recorded.size() * 34);

	Prefetch_Append(vecBytes, VPK_PREFETCH_MAGIC);
	Prefetch_Append(vecBytes, VPK_PREFETCH_VERSION);
	Prefetch_AppendString(vecBytes, task.m_RootKey);
	Prefetch_AppendString(vecBytes, task.m_Level);

	Prefetch_Append(vecBytes, static_cast<uint32>(task.m_Stores.size()));

	for (const std::vector<PrefetchStoreArchive_t>& vecArchives : task.m_Stores)
	{
		Prefetch_Append(vecBytes, static_cast<uint32>(vecArchives.size()));

		for (const PrefetchStoreArchive_t& archive : vecArchives)
		{
			Prefetch_AppendString(vecBytes, archive.m_svName);
			Prefetch_Append(vecBytes, archive.m_nSize);
			Prefetch_Append(vecBytes, archive.m_nWriteTime);
		}
	}

	Prefetch_Append(vecBytes, static_cast<uint32>(task.m_Recorded.size()));

	for (const ChunkRecord_t& chunk : task.m_Recorded)
	{
		Prefetch_Append(vecBytes, chunk.m_Key.m_nStoreIndex);
		Prefetch_Append(vecBytes, chunk.m_Key.m_nArchiveIndex);
		Prefetch_Append(vecBytes, chunk.m_Key.m_nPackFileIndex);
		Prefetch_Append(vecBytes, chunk.m_Key.m_nOffset);
		Prefetch_Append(vecBytes, chunk.m_nCompressedSize);
		Prefetch_Append(vecBytes, chunk.m_nUncompressedSize);
	}

	Prefetch_Append(vecBytes, Prefetch_Hash(vecBytes.data(), vecBytes.size()));
	return vecBytes;
}

// Pending background list writes. A new load waits for them before reading
// the list: in normal play a map change is seconds away and the write has
// finished; a test that ends and begins a load back to back still sees the
// list deterministically.
static std::mutex s_StoreTaskMutex;
static std::condition_variable s_StoreTaskCV;
static size_t s_nPendingStoreTasks = 0;

static void Prefetch_WaitPendingStores()
{
	std::unique_lock<std::mutex> lock(s_StoreTaskMutex);
	s_StoreTaskCV.wait(lock, [] { return s_nPendingStoreTasks == 0; });
}

static void Prefetch_StoreTaskDone()
{
	{
		std::lock_guard<std::mutex> lock(s_StoreTaskMutex);
		if (s_nPendingStoreTasks)
			--s_nPendingStoreTasks;
	}
	s_StoreTaskCV.notify_all();
}

//-----------------------------------------------------------------------------
// Purpose: writes the list of this load, replacing the file atomically; runs
//          on a background thread so a map change does not wait for the write
//-----------------------------------------------------------------------------
static void Prefetch_StoreListTask(PrefetchStoreTask_t task)
{
	struct CPendingGuard
	{
		~CPendingGuard() { Prefetch_StoreTaskDone(); }
	} pendingGuard;

	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

	const vector<uint8> vecBytes = Prefetch_BuildListBytes(task);

	// One writer at a time; the temporary name is shared.
	static std::mutex s_StoreFileMutex;
	std::lock_guard<std::mutex> lock(s_StoreFileMutex);

	std::error_code error;
	std::filesystem::create_directories(task.m_ListPath.parent_path(), error);

	std::filesystem::path temporary = task.m_ListPath;
	temporary += L".tmp";
	{
		std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
		if (!stream.write(reinterpret_cast<const char*>(vecBytes.data()), static_cast<std::streamsize>(vecBytes.size())))
			return;
	}

	std::filesystem::rename(temporary, task.m_ListPath, error);
	if (error)
	{
		std::filesystem::remove(temporary, error);
	}
}

//-----------------------------------------------------------------------------
// Purpose: decodes the list in order while the results fit the budget
//-----------------------------------------------------------------------------
static void Prefetch_Worker(Session_t* const pSession)
{
	vector<uint8> vecScratch;
	std::unique_lock<std::mutex> lock(pSession->m_Mutex);

	for (;;)
	{
		pSession->m_Changed.wait(lock, [pSession]
		{
			if (pSession->m_bStop || pSession->m_nNextItem >= pSession->m_Items.size())
				return true;

			const size_t nSize = static_cast<size_t>(pSession->m_Items[pSession->m_nNextItem].m_Chunk.m_nUncompressedSize);
			return pSession->m_nPendingBytes == 0 || pSession->m_nPendingBytes + nSize <= pSession->m_nBudgetBytes;
		});

		if (pSession->m_bStop || pSession->m_nNextItem >= pSession->m_Items.size())
			return;

		Item_t& item = pSession->m_Items[pSession->m_nNextItem++];

		if (item.m_State != ItemState_t::QUEUED)
			continue;

		const size_t nSize = static_cast<size_t>(item.m_Chunk.m_nUncompressedSize);
		item.m_State = ItemState_t::DECODING;
		pSession->m_nPendingBytes += nSize;
		lock.unlock();

		// Only the archive and pack file index of an entry select the pack file.
		VPKEntryBlock_t entry;
		entry.m_nArchiveIndex = item.m_Chunk.m_Key.m_nArchiveIndex;
		entry.m_nPackFileIndex = item.m_Chunk.m_Key.m_nPackFileIndex;

		VPKChunkDescriptor_t chunk;
		chunk.m_nPackFileOffset = item.m_Chunk.m_Key.m_nOffset;
		chunk.m_nCompressedSize = item.m_Chunk.m_nCompressedSize;
		chunk.m_nUncompressedSize = item.m_Chunk.m_nUncompressedSize;

		std::unique_ptr<uint8[]> pData(new uint8[nSize]);
		const CPackedStore* const pStore = pSession->m_vecStores[item.m_Chunk.m_Key.m_nStoreIndex].get();
		const bool bDecoded = pStore->DecodeChunk(entry, chunk, pData.get(), vecScratch);

		lock.lock();

		if (bDecoded)
		{
			item.m_pData = std::move(pData);
			item.m_State = ItemState_t::READY;
			pSession->m_Stats.m_nWorkerDecodedBytes += nSize;
		}
		else
		{
			// The game decodes it itself and reports the failure.
			item.m_State = ItemState_t::DONE;
			pSession->m_nPendingBytes -= nSize;
		}

		pSession->m_Changed.notify_all();
	}
}

//-----------------------------------------------------------------------------
// Purpose: frees results the game skipped (called with the lock held)
//-----------------------------------------------------------------------------
static void Prefetch_DropStale(Session_t& session)
{
	if (session.m_nHighestTaken < VPK_PREFETCH_STALE_DISTANCE)
		return;

	const size_t nLimit = session.m_nHighestTaken - VPK_PREFETCH_STALE_DISTANCE;
	bool bFreed = false;

	for (; session.m_nStaleCursor < nLimit; ++session.m_nStaleCursor)
	{
		Item_t& item = session.m_Items[session.m_nStaleCursor];

		if (item.m_State == ItemState_t::READY)
		{
			session.m_nPendingBytes -= static_cast<size_t>(item.m_Chunk.m_nUncompressedSize);
			item.m_pData.reset();
			item.m_State = ItemState_t::DONE;
			session.m_Stats.m_nDropped++;
			bFreed = true;
		}
		else if (item.m_State == ItemState_t::QUEUED)
		{
			item.m_State = ItemState_t::DONE;
		}
		else if (item.m_State == ItemState_t::DECODING)
		{
			break; // Revisited after the worker finished.
		}
	}

	if (bFreed)
		session.m_Changed.notify_all();
}

//-----------------------------------------------------------------------------
// Purpose: ends the running session (called with s_BeginEndMutex held)
//-----------------------------------------------------------------------------
static std::shared_ptr<Session_t> Prefetch_Detach()
{
	s_bActive.store(false, std::memory_order_release);
	std::shared_ptr<Session_t> pSession = s_pSession.exchange(nullptr);

	if (!pSession)
		return nullptr;

	{
		std::lock_guard<std::mutex> lock(pSession->m_Mutex);
		pSession->m_bStop = true;
	}

	pSession->m_Changed.notify_all();

	for (std::thread& worker : pSession->m_Workers)
		worker.join();

	return pSession;
}

void VPKPrefetch_Begin(const std::vector<std::shared_ptr<const CPackedStore>>& vecStores, const std::string& svRootKey,
	const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify)
{
	Prefetch_WaitPendingStores();

	std::lock_guard<std::mutex> beginEnd(s_BeginEndMutex);
	Prefetch_Detach();

	if (vecStores.empty() || vecStores.size() > VPK_PREFETCH_MAX_STORES || !pszLevel || !pszLevel[0])
		return;

	std::shared_ptr<Session_t> pSession = std::make_shared<Session_t>();
	pSession->m_vecStores.reserve(vecStores.size());

	for (const std::shared_ptr<const CPackedStore>& pStore : vecStores)
	{
		if (pStore)
			pSession->m_vecStores.push_back(pStore);
	}

	if (pSession->m_vecStores.empty())
		return;

	pSession->m_RootKey = svRootKey;
	pSession->m_Level = pszLevel;
	pSession->m_nBudgetBytes = nBudgetBytes;
	pSession->m_bVerify = bVerify;

	vector<ChunkRecord_t> vecChunks;
	if (Prefetch_LoadList(VPKCache_GetLoadListPath(svRootKey, pszLevel), *pSession, vecChunks))
	{
		pSession->m_Items.resize(vecChunks.size());
		pSession->m_ItemIndex.reserve(vecChunks.size());

		for (size_t i = 0; i < vecChunks.size(); ++i)
		{
			pSession->m_Items[i].m_Chunk = vecChunks[i];
			pSession->m_ItemIndex.emplace(vecChunks[i].m_Key, i);
		}

		pSession->m_Stats.m_nListed = vecChunks.size();
	}

	if (!pSession->m_Items.empty())
	{
		for (size_t i = 0; i < nThreads; ++i)
			pSession->m_Workers.emplace_back(Prefetch_Worker, pSession.get());
	}

	s_pSession.store(pSession);
	s_bActive.store(true, std::memory_order_release);
}

void VPKPrefetch_Begin(const std::shared_ptr<const CPackedStore>& pStore, const std::string& svRootKey,
	const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify)
{
	std::vector<std::shared_ptr<const CPackedStore>> vecStores;
	if (pStore)
		vecStores.push_back(pStore);
	VPKPrefetch_Begin(vecStores, svRootKey, pszLevel, nThreads, nBudgetBytes, bVerify);
}

bool VPKPrefetch_End(bool bStore, VPKPrefetchStats_t& stats)
{
	std::lock_guard<std::mutex> beginEnd(s_BeginEndMutex);
	const std::shared_ptr<Session_t> pSession = Prefetch_Detach();

	if (!pSession)
		return false;

	std::lock_guard<std::mutex> lock(pSession->m_Mutex);

	for (Item_t& item : pSession->m_Items)
	{
		if (item.m_State == ItemState_t::READY)
			pSession->m_Stats.m_nDropped++;

		item.m_pData.reset();
	}

	pSession->m_Stats.m_nRecorded = pSession->m_Recorded.size();

	if (bStore && !pSession->m_Recorded.empty())
	{
		PrefetchStoreTask_t task;
		task.m_ListPath = VPKCache_GetLoadListPath(pSession->m_RootKey, pSession->m_Level.c_str());
		task.m_RootKey = pSession->m_RootKey;
		task.m_Level = pSession->m_Level;
		task.m_Stores.reserve(pSession->m_vecStores.size());

		for (const std::shared_ptr<const CPackedStore>& pStore : pSession->m_vecStores)
		{
			std::vector<PrefetchStoreArchive_t> vecStamps;
			if (pStore)
			{
				const vector<VPKArchiveStamp_t>& vecArchives = pStore->GetArchives();
				vecStamps.reserve(vecArchives.size());

				for (const VPKArchiveStamp_t& archive : vecArchives)
					vecStamps.push_back({ archive.m_Path.filename().string(), archive.m_nSize, archive.m_nWriteTime });
			}
			task.m_Stores.push_back(std::move(vecStamps));
		}

		task.m_Recorded = pSession->m_Recorded;

		try
		{
			{
				std::lock_guard<std::mutex> taskLock(s_StoreTaskMutex);
				++s_nPendingStoreTasks;
			}
			std::thread(&Prefetch_StoreListTask, std::move(task)).detach();
			pSession->m_Stats.m_bStored = true;
		}
		catch (const std::exception&)
		{
			// Out of thread resources: the load still ends; the next load records again.
			Prefetch_StoreTaskDone();
		}
	}

	stats = pSession->m_Stats;
	return true;
}

bool VPKPrefetch_TakeChunk(const CPackedStore* const pStore, const VPKEntryBlock_t& entry,
	const VPKChunkDescriptor_t& chunk, uint8* const pOutput)
{
	if (!s_bActive.load(std::memory_order_acquire))
		return false;

	const std::shared_ptr<Session_t> pSession = s_pSession.load();
	if (!pSession)
		return false;

	uint16 nStoreIndex = UINT16_MAX;
	for (size_t i = 0; i < pSession->m_vecStores.size(); ++i)
	{
		if (pSession->m_vecStores[i].get() == pStore)
		{
			nStoreIndex = static_cast<uint16>(i);
			break;
		}
	}

	if (nStoreIndex == UINT16_MAX)
		return false;

	const ChunkKey_t key{ nStoreIndex, entry.m_nPackFileIndex, entry.m_nArchiveIndex, chunk.m_nPackFileOffset };
	std::unique_lock<std::mutex> lock(pSession->m_Mutex);

	if (pSession->m_RecordedKeys.insert(key).second)
		pSession->m_Recorded.push_back({ key, chunk.m_nCompressedSize, chunk.m_nUncompressedSize });

	const auto it = pSession->m_ItemIndex.find(key);
	if (it == pSession->m_ItemIndex.end())
	{
		pSession->m_Stats.m_nMissed++;
		return false;
	}

	Item_t& item = pSession->m_Items[it->second];

	if (item.m_Chunk.m_nCompressedSize != chunk.m_nCompressedSize
		|| item.m_Chunk.m_nUncompressedSize != chunk.m_nUncompressedSize)
	{
		pSession->m_Stats.m_nMissed++;
		return false;
	}

	if (item.m_State == ItemState_t::QUEUED)
	{
		// Decoding it here is quicker than waiting for a worker to reach it.
		item.m_State = ItemState_t::DONE;
		pSession->m_Stats.m_nMissed++;
		return false;
	}

	if (item.m_State == ItemState_t::DECODING)
	{
		const auto waitStart = std::chrono::steady_clock::now();
		pSession->m_Changed.wait(lock, [&item] { return item.m_State != ItemState_t::DECODING; });
		pSession->m_Stats.m_nWaitMicroseconds += static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - waitStart).count());
		pSession->m_Stats.m_nWaited++;
	}

	if (item.m_State != ItemState_t::READY)
	{
		pSession->m_Stats.m_nMissed++;
		return false;
	}

	const size_t nSize = static_cast<size_t>(item.m_Chunk.m_nUncompressedSize);
	std::unique_ptr<uint8[]> pData = std::move(item.m_pData);
	item.m_State = ItemState_t::DONE;
	pSession->m_nPendingBytes -= nSize;
	pSession->m_nHighestTaken = Max(pSession->m_nHighestTaken, it->second);
	pSession->m_Stats.m_nTaken++;
	Prefetch_DropStale(*pSession);
	pSession->m_Changed.notify_all();
	lock.unlock();

	memcpy(pOutput, pData.get(), nSize);

	if (pSession->m_bVerify)
	{
		// Check mode: the worker's bytes against a decode by the calling thread.
		vector<uint8> vecDecoded(nSize), vecScratch;
		const bool bSame = pStore->DecodeChunk(entry, chunk, vecDecoded.data(), vecScratch)
			&& memcmp(vecDecoded.data(), pOutput, nSize) == 0;

		std::lock_guard<std::mutex> verifyLock(pSession->m_Mutex);
		pSession->m_Stats.m_nVerified++;
		if (!bSame)
			pSession->m_Stats.m_nVerifyMismatches++;
	}

	return true;
}
