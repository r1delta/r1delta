//=============================================================================//
//
// Purpose: Engine-free error recovery, pending authority queue, rate limiting
//          and session fallback policy shared by movement_client.cpp,
//          movement_authority.cpp, movement_transport.cpp and tests/game.
//
//          The server is always authoritative: client bookkeeping hiccups,
//          lag spikes, malformed snapshots, program mismatches or script
//          errors must degrade cleanly to native movement prediction and
//          recover automatically instead of disconnecting the player.
//
//=============================================================================//
#ifndef MOVEMENT_RECOVERY_H
#define MOVEMENT_RECOVERY_H
#include "tier0/platform.h"

#include "game/shared/movement/movement_types.h"
#include "game/shared/movement/movement_message.h"

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

constexpr uint64 MOVEMENT_WARN_INTERVAL_MS = 5000;

//-----------------------------------------------------------------------------
// Purpose: rate limits recurring runtime warnings so transient hiccups log
//          immediately once and then summarize suppressed repeats
//-----------------------------------------------------------------------------
struct MovementRateLimiter_t
{
	uint64 lastWarnMs = 0;
	uint32 suppressed = 0;
	bool warnedOnce = false;

	bool ShouldWarn(const uint64 nNowMs, const uint64 nIntervalMs, uint32& nSuppressedOut)
	{
		if (!warnedOnce || (nNowMs >= lastWarnMs && nNowMs - lastWarnMs >= nIntervalMs))
		{
			nSuppressedOut = suppressed;
			suppressed = 0;
			lastWarnMs = nNowMs;
			warnedOnce = true;
			return true;
		}

		++suppressed;
		nSuppressedOut = 0;
		return false;
	}

	void Reset()
	{
		lastWarnMs = 0;
		suppressed = 0;
		warnedOnce = false;
	}
};

inline bool MovementCommandAfter(const uint32 a, const uint32 b)
{
	return static_cast<int32>(a - b) > 0;
}

//-----------------------------------------------------------------------------
// Purpose: per-command cached prediction state on the client
//-----------------------------------------------------------------------------
struct MovementCommandState_t
{
	MovementState_t state = {};
	MovementJumpState_t jump;
	uint32 command = 0;
	float time = 0.0f;
	bool valid = false;
};

//-----------------------------------------------------------------------------
// Purpose: thread-safe ring buffer of incoming authority snapshots. Malformed
//          commands are dropped and counted without poisoning valid snapshots;
//          if the client stalls longer than MOVEMENT_COMMAND_STORAGE frames,
//          the newest snapshots overwrite the oldest so prediction resyncs.
//-----------------------------------------------------------------------------
struct MovementPendingAuthorityQueue_t
{
	std::mutex mutex;
	std::array<MovementAuthorityMessage_t, MOVEMENT_COMMAND_STORAGE> entries = {};
	size_t head = 0;
	size_t count = 0;
	uint32 malformedCount = 0;
	uint32 droppedCount = 0;
	std::atomic<bool> available{ false };

	bool PushCommand(const char* const pszCommand)
	{
		MovementAuthorityMessage_t parsed;
		const bool bValid = MovementMessage_Parse(pszCommand, parsed);

		std::lock_guard<std::mutex> lock(mutex);

		if (!bValid)
		{
			++malformedCount;
			available.store(true, std::memory_order_release);
			return false;
		}

		if (count == entries.size())
		{
			entries[head] = parsed;
			head = (head + 1) % entries.size();
			++droppedCount;
		}
		else
		{
			entries[(head + count) % entries.size()] = parsed;
			++count;
		}

		available.store(true, std::memory_order_release);
		return true;
	}

	template<class Fn>
	size_t Drain(Fn&& onEntry, uint32& nMalformedOut, uint32& nDroppedOut)
	{
		nMalformedOut = 0;
		nDroppedOut = 0;

		if (!available.load(std::memory_order_acquire))
			return 0;

		std::lock_guard<std::mutex> lock(mutex);
		const size_t nDrained = count;

		for (size_t i = 0; i < nDrained; ++i)
			onEntry(entries[(head + i) % entries.size()]);

		nMalformedOut = malformedCount;
		nDroppedOut = droppedCount;
		head = 0;
		count = 0;
		malformedCount = 0;
		droppedCount = 0;
		available.store(false, std::memory_order_release);
		return nDrained;
	}

	void Clear()
	{
		std::lock_guard<std::mutex> lock(mutex);
		head = 0;
		count = 0;
		malformedCount = 0;
		droppedCount = 0;
		available.store(false, std::memory_order_release);
	}
};

//-----------------------------------------------------------------------------
// Purpose: resolves whether the client should run its local movement program
//          for an authoritative snapshot or fall back to native prediction
//-----------------------------------------------------------------------------
enum class MovementProgramResolution_t
{
	DISABLED,              // server has no program active for this player
	DISABLED_FOR_SESSION,  // local evaluation failed earlier in this generation; wait for next session
	MISMATCH_FALLBACK,     // local program missing or fingerprint/slots differ; warn once per generation
	ACTIVE                 // local program matches and may predict
};

inline MovementProgramResolution_t MovementResolveClientProgram(const MovementAuthorityMessage_t& message,
	const MovementProgram_t* const pLocal, const uint32 nDisabledGeneration,
	uint32& nMismatchReported, bool& bReportMismatchOut)
{
	bReportMismatchOut = false;

	if (!message.enabled)
		return MovementProgramResolution_t::DISABLED;

	if (nDisabledGeneration != 0 && message.generation == nDisabledGeneration)
		return MovementProgramResolution_t::DISABLED_FOR_SESSION;

	if (!pLocal || pLocal->slots != message.slots || strcmp(pLocal->fingerprint, message.fingerprint) != 0)
	{
		bReportMismatchOut = nMismatchReported != message.generation;
		nMismatchReported = message.generation;
		return MovementProgramResolution_t::MISMATCH_FALLBACK;
	}

	return MovementProgramResolution_t::ACTIVE;
}

//-----------------------------------------------------------------------------
// Purpose: selects the predecessor state for command 'nCommand' inside the
//          prediction window; returns false (native fallback) when out of
//          window or when a predecessor snapshot is unavailable
//-----------------------------------------------------------------------------
inline bool MovementSelectPredecessor(const uint32 nCommand, const bool bBaselineValid,
	const uint32 nBaselineCommand, const MovementState_t& baselineState, const MovementJumpState_t& baselineJump,
	const std::array<MovementCommandState_t, MOVEMENT_COMMAND_STORAGE>& predictions,
	const MovementState_t*& pStateOut, const MovementJumpState_t*& pJumpOut)
{
	pStateOut = nullptr;
	pJumpOut = nullptr;

	if (!bBaselineValid || !MovementCommandAfter(nCommand, nBaselineCommand)
		|| nCommand - nBaselineCommand > MOVEMENT_COMMAND_WINDOW)
		return false;

	if (nCommand == nBaselineCommand + 1)
	{
		pStateOut = &baselineState;
		pJumpOut = &baselineJump;
		return true;
	}

	const MovementCommandState_t& preceding = predictions[(nCommand - 1) % MOVEMENT_COMMAND_STORAGE];

	if (!preceding.valid || preceding.command != nCommand - 1)
		return false;

	pStateOut = &preceding.state;
	pJumpOut = &preceding.jump;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: detects when the engine's acknowledged command index moved
//          backwards (e.g. killcam, full snapshot reset, reconnect)
//-----------------------------------------------------------------------------
inline bool MovementCheckBackwardsAck(const bool bAckValid, const uint32 nPreviousAck, const uint32 nAcknowledged)
{
	return bAckValid && MovementCommandAfter(nPreviousAck, nAcknowledged);
}

//-----------------------------------------------------------------------------
// Purpose: resolves which movement domain owns a Squirrel VM or coroutine
//          without ever dereferencing a stale or freed cached owner pointer.
//          A cached domain owner is inspected ONLY when it matches the
//          currently live VM handle for that domain.
// Output : domain index (0..MOVEMENT_DOMAIN_COUNT-1), or -1 if none matches
//-----------------------------------------------------------------------------
template<class LiveOwnerFn, class SharedStateFn>
inline int MovementResolveOwningDomain(const void* const pQuerySharedState,
	const std::array<const void*, MOVEMENT_DOMAIN_COUNT>& cachedOwners,
	LiveOwnerFn&& getLiveOwner, SharedStateFn&& getLiveSharedState)
{
	if (!pQuerySharedState)
		return -1;

	for (unsigned i = 0; i < MOVEMENT_DOMAIN_COUNT; ++i)
	{
		const MovementDomain_t domain = static_cast<MovementDomain_t>(i);
		const void* const pCached = cachedOwners[i];

		if (!pCached)
			continue;

		const void* const pLive = getLiveOwner(domain);

		if (!pLive || pLive != pCached)
			continue;

		const void* const pLiveShared = getLiveSharedState(pLive);

		if (pLiveShared && pLiveShared == pQuerySharedState)
			return static_cast<int>(i);
	}

	return -1;
}

#endif // MOVEMENT_RECOVERY_H
