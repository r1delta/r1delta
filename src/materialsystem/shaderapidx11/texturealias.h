//=============================================================================//
//
// Purpose: Engine-free state machine for DX11 reserved texture-alias lifetime
//          (handles 1..31). Clears aliases before their source record is
//          released and restores them when that source handle is recreated.
//
// See docs/re/tfo_verify_guards.md (#5, commit de62354).
//
//=============================================================================//
#pragma once
#include "tier0/platform.h"
#include <atomic>

namespace TextureAlias
{
constexpr size_t kTextureRecordsPerBucket = 128;
constexpr int16 kAliasHandleCount = 31;

// Owned D3D11 resource leads the 72-byte record; an alias copies the pointer.
struct TextureRecord
{
	void* pResource;
	uint8 remainder[64];
};
static_assert(sizeof(TextureRecord) == 72);

struct TextureBucket
{
	uint64 allocatedSlots[kTextureRecordsPerBucket / 64];
	TextureRecord records[kTextureRecordsPerBucket];
};
static_assert(offsetof(TextureBucket, records) == 16);

struct AliasState
{
	std::atomic<int16> nSourceHandle{ 0 };
	std::atomic<bool> bClearedByRelease{ false };
};

class CTextureAliasTracker
{
public:
	void Reset() noexcept
	{
		for (AliasState& alias : m_Aliases)
		{
			alias.nSourceHandle.store(0, std::memory_order_relaxed);
			alias.bClearedByRelease.store(false, std::memory_order_relaxed);
		}
	}

	void OnNativeWriteAlias(const int16 nAliasSlot, const int16 nSourceHandle) noexcept
	{
		if (nAliasSlot < 0 || nAliasSlot >= kAliasHandleCount)
			return;

		AliasState& alias = m_Aliases[nAliasSlot];
		alias.nSourceHandle.store(nSourceHandle, std::memory_order_relaxed);
		alias.bClearedByRelease.store(false, std::memory_order_relaxed);
	}

	// Clears every alias handle 1..31 that currently shares pSourceResource
	// with nSourceHandle. Invokes fnClear(aliasHandle, aliasSlot) for each.
	template <typename LookupResourceFn, typename ClearFn>
	int ClearAliasesOf(const int16 nSourceHandle, LookupResourceFn&& fnLookupResource, ClearFn&& fnClear)
	{
		if (nSourceHandle <= 0)
			return 0;

		const void* const pSourceResource = fnLookupResource(nSourceHandle);
		if (!pSourceResource)
			return 0;

		int nCleared = 0;

		for (int16 nAliasHandle = 1; nAliasHandle <= kAliasHandleCount; ++nAliasHandle)
		{
			if (nAliasHandle == nSourceHandle)
				continue;

			if (fnLookupResource(nAliasHandle) != pSourceResource)
				continue;

			const int16 nAliasSlot = static_cast<int16>(nAliasHandle - 1);
			fnClear(nAliasHandle, nAliasSlot);

			AliasState& alias = m_Aliases[nAliasSlot];
			alias.bClearedByRelease.store(
				alias.nSourceHandle.load(std::memory_order_relaxed) == nSourceHandle,
				std::memory_order_relaxed);
			++nCleared;
		}

		return nCleared;
	}

	// Restores every alias handle 1..31 that was cleared by a release of
	// nSourceHandle and has not been overwritten by native code since.
	template <typename RestoreFn>
	int RestoreAliasesOf(const int16 nSourceHandle, RestoreFn&& fnRestore)
	{
		if (nSourceHandle <= 0)
			return 0;

		int nRestored = 0;

		for (int16 nAliasHandle = 1; nAliasHandle <= kAliasHandleCount; ++nAliasHandle)
		{
			const int16 nAliasSlot = static_cast<int16>(nAliasHandle - 1);
			AliasState& alias = m_Aliases[nAliasSlot];

			if (alias.nSourceHandle.load(std::memory_order_relaxed) != nSourceHandle)
				continue;

			if (!alias.bClearedByRelease.exchange(false, std::memory_order_relaxed))
				continue;

			fnRestore(nAliasHandle, nAliasSlot);
			++nRestored;
		}

		return nRestored;
	}

private:
	AliasState m_Aliases[kAliasHandleCount];
};
} // namespace TextureAlias
