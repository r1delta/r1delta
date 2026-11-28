//===========================================================================//
//
// Purpose: Level-load prefetch of decoded VPK chunks. While a level loads,
//          every chunk the store decodes is recorded in order; the list is
//          kept next to the index cache, and the next load of the same level
//          decodes those chunks on worker threads ahead of the game, which
//          then copies the decoded bytes instead of decoding them itself.
//          The bytes are the same either way. Independent of the game.
//
//===========================================================================//
#ifndef PACKEDSTORE_PREFETCH_H
#define PACKEDSTORE_PREFETCH_H

#include "tier0/platform.h"
#include "vpklib/packedstore.h"

//-----------------------------------------------------------------------------
// Totals of one level load, reported by VPKPrefetch_End.
//-----------------------------------------------------------------------------
struct VPKPrefetchStats_t
{
	size_t m_nRecorded = 0;       // Distinct chunks decoded during this load (the next load's list).
	size_t m_nListed = 0;         // Chunks in the list of the previous load.
	size_t m_nTaken = 0;          // Decodes served from a worker's result.
	size_t m_nWaited = 0;         // ... of which the caller waited for a worker to finish.
	size_t m_nMissed = 0;         // Decodes of chunks not in the list, or not decoded yet.
	size_t m_nDropped = 0;        // Worker results nobody took.
	uint64 m_nWaitMicroseconds = 0;
	uint64 m_nWorkerDecodedBytes = 0;
	size_t m_nVerified = 0;       // Check mode: results compared with a decode by the game's thread...
	size_t m_nVerifyMismatches = 0; // ... and found different.
	bool m_bStored = false;       // The new list was written.
};

// Starts a level load on 'vecStores' (base store followed by mounted addon
// stores): loads the list recorded for 'pszLevel' when it was written for
// exactly these stores and archives, and decodes it on 'nThreads' workers,
// holding at most 'nBudgetBytes' of results that were not taken yet. With
// 'nThreads' 0 the load is only recorded. With 'bVerify' every result the game
// takes is also decoded by the taking thread and compared (a check mode: it
// does the work twice). A load already running is ended first without storing
// its list.
void VPKPrefetch_Begin(const std::vector<std::shared_ptr<const CPackedStore>>& vecStores, const std::string& svRootKey,
	const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify);

// Single-store convenience overload.
void VPKPrefetch_Begin(const std::shared_ptr<const CPackedStore>& pStore, const std::string& svRootKey,
	const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify);

// Ends the level load: stops the workers, frees results nobody took, and when
// 'bStore' writes the list of this load for the next one. False when no load
// was running.
bool VPKPrefetch_End(bool bStore, VPKPrefetchStats_t& stats);

// Called by CPackedStore::ReadChunk for every compressed chunk: records it and,
// when a worker decoded it, copies the result to 'pOutput' and returns true.
// False means the caller decodes the chunk itself.
bool VPKPrefetch_TakeChunk(const CPackedStore* pStore, const VPKEntryBlock_t& entry,
	const VPKChunkDescriptor_t& chunk, uint8* pOutput);

#endif // PACKEDSTORE_PREFETCH_H
