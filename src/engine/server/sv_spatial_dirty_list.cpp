//=============================================================================//
//
// Purpose: Start the spatial partition dirty-entity list at the capacity a
//          64-player server needs instead of growing it from 8 entries.
//
// server_local.dll + 0xDFBD0 grows a 4-byte-element array (capacity at +8,
// alignment at +16) by doubling from 8 entries. Its only caller,
// CDirtySpatialPartitionEntityList (+0xDC2D0), rebuilds a temporary list of
// dirty entity indices on every ObstaclePushawayThink spatial query; on a
// 63-bot server that grew 64 -> 128 -> ... -> 131072 bytes on every call.
// Starting at 32768 entries removes those reallocs and their copies; larger
// lists still grow by doubling.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/hooks.h"

namespace
{
	constexpr int64_t SPATIAL_DIRTY_LIST_INITIAL_CAPACITY = 32768;
	constexpr ptrdiff_t SPATIAL_DIRTY_LIST_CAPACITY_OFFSET = 8;
	constexpr ptrdiff_t SPATIAL_DIRTY_LIST_ALIGNMENT_OFFSET = 16;
}

DECLARE_HOOK(Server_SpatialDirtyListGrowth,
	"server_local.dll + 0xDFBD0 : 40 53 48 83 EC 20 4C 8B 49 10 48 8B D9 4D 85 C9 0F 88 A3 00 00 00 48 8B 49 08 4C 8D 04 11 74 14",
	[](auto& hook, void* pArray, int64_t nAdd) -> void
{
	const uint8* const pBytes = static_cast<const uint8*>(pArray);
	const int64_t capacity = *reinterpret_cast<const int64_t*>(pBytes + SPATIAL_DIRTY_LIST_CAPACITY_OFFSET);
	const int64_t alignment = *reinterpret_cast<const int64_t*>(pBytes + SPATIAL_DIRTY_LIST_ALIGNMENT_OFFSET);

	// Only the empty auto-growing case is changed: ask the native helper for
	// the initial 32768-entry capacity instead of letting it start at 8.
	// Every other array keeps the native growth path and allocator ownership.
	if (alignment == 0 && capacity == 0 && nAdd < SPATIAL_DIRTY_LIST_INITIAL_CAPACITY)
	{
		hook.Original(pArray, SPATIAL_DIRTY_LIST_INITIAL_CAPACITY);
		return;
	}

	hook.Original(pArray, nAdd);
});
