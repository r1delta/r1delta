//===========================================================================//
//
// Purpose: Raw storage of the graphics flight recorder. Its bytes are copied
//          into the crash minidump as they are, so the layout is a file
//          format: magic 'R1GF', version 1.
//
//===========================================================================//
#ifndef GRAPHICS_FLIGHT_RECORDER_STORAGE_H
#define GRAPHICS_FLIGHT_RECORDER_STORAGE_H

#include <array>
#include <atomic>
#include "tier0/platform.h"
#include <type_traits>

#include "materialsystem/graphics_flight_recorder.h"

namespace gfr
{
// Raw little-endian x64 layout, independent of the existing capture manifest.
// A slot is usable only when its stamp has a nonzero version and Busy is clear.
// Sealed|Busy is permanently incomplete, including after an interrupted writer
// resumes. Offline readers must also compare a resource's IdentityEpoch with its
// bucket epoch. Borrowed addresses are evidence, never an ownership assertion.
inline constexpr uint32 kMagic = 0x46473152; // "R1GF"
inline constexpr uint32 kVersion = 1;
inline constexpr size_t kResourceCapacity = 16384;
inline constexpr size_t kBucketWays = 4;
inline constexpr size_t kBucketCount = kResourceCapacity / kBucketWays;
inline constexpr size_t kLifecycleCapacity = 1024;
inline constexpr size_t kSubmissionCapacity = 8192;
inline constexpr size_t kBoundaryCapacity = 64;
inline constexpr uint64 kSealed = uint64{1} << 63;
inline constexpr uint64 kBusy = 1;
inline constexpr uint64 kVersionMask = ~(kSealed | kBusy);
inline constexpr uint64 kMaximumSequence = kVersionMask >> 1;

// All payload fields are 64-bit words; paired 32-bit fields use low/high halves.
enum EventWord : size_t
{
	Sequence, Qpc, Frame, ResetEpoch, MapEpoch, DeviceEpoch,
	Key, Generation, ThreadAndKind, Value1, Value2, Value3, Value4, EventWords
};
enum ResourceWord : size_t
{
	ResourceKey, StateGeneration, CreateSequence, CreateQpc,
	LastSequence, LastQpc, LastFrame, LastMapEpoch, LastDeviceEpoch,
	RetirementSequence, LastUseSequence, UseAfterRetirementCount,
	Result, LastThreadAndKind, Status, Resource, ShaderView, TargetView,
	WidthAndHeight, FormatAndMips, ArraySizeAndFlags,
	ViewLayoutAndDimension, Depth, IdentityEpoch, ResourceWords
};
enum ResourceStatus : uint64
{
	CreationStarted = 1,
	CreationReturned = 2,
	OwnerRetired = 4,
	ReleaseReturned = 8,
};

template <size_t Words>
struct AtomicSlot
{
	std::atomic<uint64> stamp{};
	std::array<std::atomic<uint64>, Words> words{};
};
using EventSlot = AtomicSlot<EventWords>;
using ResourceSlot = AtomicSlot<ResourceWords>;
using EventData = std::array<uint64, EventWords>;
using ResourceData = std::array<uint64, ResourceWords>;

enum class ReadResult { Empty, Complete, Incomplete };

template <size_t Words>
ReadResult ReadSlot(const AtomicSlot<Words>& slot,
	std::array<uint64, Words>& data) noexcept
{
	const auto before = slot.stamp.load(std::memory_order_acquire);
	if (before & kBusy)
		return ReadResult::Incomplete;
	if ((before & kVersionMask) == 0)
		return ReadResult::Empty;
	// Each word is release/acquire, not merely relaxed. Seeing any word from
	// a newer writer orders its Busy publication before the final stamp load;
	// equality therefore cannot validate a mix of two publications, even in a
	// non-crash report while recording continues. No reader claims or waits.
	for (size_t i = 0; i < Words; ++i)
		data[i] = slot.words[i].load(std::memory_order_acquire);
	return slot.stamp.load(std::memory_order_acquire) == before
		? ReadResult::Complete : ReadResult::Incomplete;
}

struct ResourceBucket
{
	// Single-attempt writer reservation, never waited on. A lost lifecycle
	// update invalidates identities in this bucket rather than serving stale
	// generations from before an unobserved same-address creation.
	std::atomic<uint64> writing{};
	std::atomic<uint64> identityEpoch{};
};

struct LayoutHeader
{
	uint32 magic;
	uint32 version;
	uint32 layoutSize;
	uint32 headerSize;
	uint32 storageSize;
	uint32 endianMarker;
	uint32 pointerSize;
	uint32 eventSlotSize;
	uint32 resourceSlotSize;
	uint32 bucketSize;
	uint32 resourceCapacity;
	uint32 lifecycleCapacity;
	uint32 submissionCapacity;
	uint32 bucketWays;
	uint32 bucketsOffset;
	uint32 resourcesOffset;
	uint32 coverageOffset;
	uint32 reservedOffset;
	uint64 historyAddress;
	uint32 historySize;
	uint32 reserved;
	uint64 sealedBit;
	uint64 busyBit;
};

struct HistoryHeader
{
	uint32 magic;
	uint32 version;
	uint32 headerSize;
	uint32 storageSize;
	uint32 eventSlotSize;
	uint32 lifecycleCapacity;
	uint32 submissionCapacity;
	uint32 boundaryCapacity;
	uint32 lifecycleOffset;
	uint32 submissionsOffset;
	uint32 boundariesOffset;
	uint32 reserved;
};

struct RawHeader
{
	LayoutHeader layout{};
	// initialization: 0 not attempted, 1 registering, 2 registered, 3 failed.
	std::atomic<uint64> initialization{};
	// Bit 0 registers RawStorage, bit 1 registers HistoryStorage.
	std::atomic<uint64> registeredRegions{};
	std::atomic<uint64> coverageDropped{};
	std::atomic<uint64> qpcFrequency{};
	// High bit closes admission; low bits count admitted, unfinished operations.
	std::atomic<uint64> writerGate{};
	std::atomic<uint64> freezeComplete{};
	std::atomic<uint64> freezeSequence{};
	std::atomic<uint64> freezeQpc{};
	std::atomic<uint64> writersAtFreeze{};
	std::atomic<uint64> sequence{};
	std::atomic<uint64> generation{};
	std::atomic<uint64> frame{};
	std::atomic<uint64> resetEpoch{};
	std::atomic<uint64> mapEpoch{};
	std::atomic<uint64> deviceEpoch{};
	std::atomic<uint64> activity{};
	std::atomic<uint64> lifecycleTickets{};
	std::atomic<uint64> submissionTickets{};
	std::atomic<uint64> lifecyclePublished{};
	std::atomic<uint64> submissionPublished{};
	std::atomic<uint64> lifecycleOverwritten{};
	std::atomic<uint64> submissionOverwritten{};
	std::atomic<uint64> lifecycleDropped{};
	std::atomic<uint64> submissionDropped{};
	std::atomic<uint64> boundaryTickets{};
	std::atomic<uint64> boundaryPublished{};
	std::atomic<uint64> boundaryOverwritten{};
	std::atomic<uint64> boundaryDropped{};
	std::atomic<uint64> stateCollisions{};
	std::atomic<uint64> liveEvictions{};
	std::atomic<uint64> retiredEvictions{};
	std::atomic<uint64> recreations{};
	std::atomic<uint64> stateContention{};
	std::atomic<uint64> stateUpdateMisses{};
	std::atomic<uint64> identityInvalidations{};
	std::atomic<uint64> lookupMisses{};
	std::atomic<uint64> staleGenerations{};
	std::atomic<uint64> useAfterRetirement{};
	std::atomic<uint64> rejectedAfterFreeze{};
	std::atomic<uint64> sequenceOverflow{};
	std::atomic<uint64> generationOverflow{};
};

struct RawStorage
{
	RawHeader header;
	EventSlot coverage;
	std::array<ResourceBucket, kBucketCount> buckets;
	std::array<ResourceSlot, kResourceCapacity> resources;
};

struct HistoryStorage
{
	HistoryHeader header{};
	std::array<EventSlot, kLifecycleCapacity> lifecycle;
	std::array<EventSlot, kSubmissionCapacity> submissions;
	std::array<EventSlot, kBoundaryCapacity> boundaries;
};

static_assert(std::atomic<uint64>::is_always_lock_free);
static_assert(sizeof(std::atomic<uint64>) == sizeof(uint64));
static_assert(sizeof(EventSlot) == (EventWords + 1) * sizeof(uint64));
static_assert(sizeof(ResourceSlot) == (ResourceWords + 1) * sizeof(uint64));
static_assert(std::is_standard_layout_v<RawStorage>);
static_assert(std::is_trivially_copyable_v<LayoutHeader>);

} // namespace gfr

#endif // GRAPHICS_FLIGHT_RECORDER_STORAGE_H
