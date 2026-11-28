//===========================================================================//
//
// Purpose: Extra memory and breadcrumbs carried by the crash minidump.
//
//===========================================================================//
#ifndef CRASH_REPORT_MEMORY_CAPTURE_H
#define CRASH_REPORT_MEMORY_CAPTURE_H

#include <Windows.h>
#include <array>

#include "tier0/platform.h"
#include <limits>
#include <type_traits>

namespace r1delta::logging::crash_report_minidump
{

inline constexpr size_t kAdditionalMemoryBudget = 32u * 1024u * 1024u;
inline constexpr size_t kMaximumAdditionalMemoryRegions = 512;
inline constexpr size_t kMaximumRegisteredMemoryRegions = 64;
inline constexpr size_t kMaximumRegisteredMemoryRegionBytes = 4u * 1024u * 1024u;
inline constexpr size_t kMaximumCrashBreadcrumbs = 128;
inline constexpr uint32 kCaptureManifestStreamType = 0x5231444Du;
inline constexpr uint32 kCaptureManifestMagic = 0x4D433152u;
inline constexpr uint16 kCaptureManifestVersion = 1;

enum class CrashMemoryRegionPriority : uint32
{
	Critical,
	High,
	Normal,
	Low,
};

enum CrashMemoryRegionSource : uint32
{
	CrashMemoryRegionRegistered = 1u << 0,
	CrashMemoryRegionRegisterPointer = 1u << 1,
	CrashMemoryRegionStackPointer = 1u << 2,
	CrashMemoryRegionExceptionParameter = 1u << 4,
	CrashMemoryRegionIndirectPointer = 1u << 3,
};

struct CrashCaptureMemoryRegion
{
	uint64 base;
	uint32 size;
	uint32 sources;
};

struct CrashBreadcrumb
{
	uint64 sequence;
	uint64 timestamp;
	uint32 threadId;
	uint32 category;
	uint32 event;
	uint32 reserved;
	uint64 value1;
	uint64 value2;
};

struct CrashCaptureManifestHeader
{
	uint32 magic;
	uint16 version;
	uint16 headerSize;
	uint32 manifestSize;
	uint32 memoryRegionSize;
	uint32 breadcrumbSize;
	uint32 memoryRegionCount;
	uint32 breadcrumbCount;
	uint64 memoryBudget;
	uint64 plannedMemoryBytes;
	uint64 candidateRegionCount;
	uint64 rejectedRegionCount;
};

struct CrashCaptureManifest
{
	CrashCaptureManifestHeader header;
	std::array<CrashCaptureMemoryRegion, kMaximumAdditionalMemoryRegions> memoryRegions;
	std::array<CrashBreadcrumb, kMaximumCrashBreadcrumbs> breadcrumbs;
};

static_assert(sizeof(CrashCaptureMemoryRegion) == 16);
static_assert(sizeof(CrashBreadcrumb) == 48);
static_assert(sizeof(CrashCaptureManifestHeader) == 64);
static_assert(sizeof(CrashCaptureManifest) == 14400);
static_assert(std::is_trivially_copyable_v<CrashCaptureManifest>);
static_assert(kCaptureManifestStreamType > 0xffffu);
static_assert(sizeof(CrashCaptureManifest) <= (std::numeric_limits<ULONG>::max)());

class BoundedMemoryRegionPlan
{
public:
	explicit BoundedMemoryRegionPlan(uint64 byteBudget = kAdditionalMemoryBudget) noexcept;

	bool Add(uint64 base, size_t size, uint32 sources) noexcept;

	size_t Count() const noexcept;
	uint64 PlannedBytes() const noexcept;
	uint64 CandidateCount() const noexcept;
	uint64 RejectedCount() const noexcept;
	const CrashCaptureMemoryRegion& Region(size_t index) const noexcept;

private:
	uint64 byteBudget_;
	uint64 plannedBytes_ = 0;
	uint64 candidateCount_ = 0;
	uint64 rejectedCount_ = 0;
	size_t count_ = 0;
	std::array<CrashCaptureMemoryRegion, kMaximumAdditionalMemoryRegions> regions_{};
};

bool RegisterCrashMemoryRegion(
	const void* address,
	size_t size,
	CrashMemoryRegionPriority priority = CrashMemoryRegionPriority::Normal) noexcept;

bool UnregisterCrashMemoryRegion(const void* address) noexcept;

void WriteCrashBreadcrumb(
	uint32 category,
	uint32 event,
	uint64 value1 = 0,
	uint64 value2 = 0) noexcept;

namespace detail
{
struct CrashMemoryCaptureClaims
{
	uint32 count = 0;
	std::array<uint16, kMaximumRegisteredMemoryRegions> slots{};
};


void BuildCrashCaptureMemory(
	const EXCEPTION_POINTERS& exceptionPointers,
	BoundedMemoryRegionPlan& plan,
	CrashCaptureManifest& manifest,
	CrashMemoryCaptureClaims& claims,
	uint8* scratchBuffer,
	size_t scratchBufferSize) noexcept;

void ReleaseCrashCaptureMemoryClaims(CrashMemoryCaptureClaims& claims) noexcept;

} // namespace detail

} // namespace r1delta::logging::crash_report_minidump

#endif // CRASH_REPORT_MEMORY_CAPTURE_H
