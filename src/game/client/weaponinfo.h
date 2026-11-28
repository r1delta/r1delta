//=============================================================================//
//
// Purpose: Engine-free bounds check for the client weapon-info dictionary
//          (g_WeaponInfoDict at client.dll+0xB8E9D8).
//
// In TFO client.dll, C_BaseCombatWeapon stores its FileWeaponInfo_t index at
// +0x2388 (uint16, initialised to 0xFFFF before Precache). GetFileWeaponInfo
// is inlined at ~181 sites including client.dll+0xA8920 (C_WeaponX vtable slot
// 325, counterpart of R1 client.dll+0x242C0) with no bounds check:
//   *(m_pElements + 24 * index + 16)
// When index == 0xFFFF that reads 1.5 MB past m_pElements and dereferences
// byte [result + 0xAD]. See docs/re/tfo_verify_guards.md (#2, commit 314b78d).
//
//=============================================================================//
#ifndef GAME_CLIENT_WEAPONINFO_H
#define GAME_CLIENT_WEAPONINFO_H

#include "tier0/platform.h"
#include <cstring>

namespace WeaponInfo
{
constexpr uint16 kInvalidIndex = 0xFFFFu;
constexpr uintp kMinimumUserPointer = 0x10000u;

// CUtlDict<FileWeaponInfo_t*, uint16> layout in TFO client.dll (+0xB8E9D8):
//   +0x08 (0xB8E9E0): m_LessFunc
//   +0x10 (0xB8E9E8): m_pElements (24-byte nodes, FileWeaponInfo_t* at +0x10)
//   +0x18 (0xB8E9F0): m_nAllocationCount (int64)
//   +0x20 (0xB8E9F8): m_nGrowSize (int64)
//   +0x28 (0xB8EA00): m_Root (uint16)
//   +0x2A (0xB8EA02): m_NumElements (uint16)
//   +0x2C (0xB8EA04): m_FirstFree (uint16)
//   +0x2E (0xB8EA06): m_LastAlloc (uint16)
constexpr size_t kElementsOffset = 0x10;
constexpr size_t kAllocCountOffset = 0x18;
constexpr size_t kNumElementsOffset = 0x2A;
constexpr size_t kLastAllocOffset = 0x2E;
constexpr size_t kNodeSize = 24;
constexpr size_t kNodeValueOffset = 16;

// C_BaseCombatWeapon::m_hWeaponFileInfo offset in TFO client.dll.
constexpr ptrdiff_t kWeaponHandleOffset = 0x2388;

template <typename T>
inline T ReadField(const void* const pBase, const size_t nOffset) noexcept
{
	T value{};
	memcpy(&value, static_cast<const uint8*>(pBase) + nOffset, sizeof(value));
	return value;
}

inline uint16 NumElements(const void* const pDict) noexcept
{
	return pDict ? ReadField<uint16>(pDict, kNumElementsOffset) : 0;
}

// Returns the FileWeaponInfo_t* at 'nIndex' when in range and plausible,
// or nullptr if 'nIndex' is invalid / out of bounds / table freed.
inline void* ResolveRecord(const void* const pDict, const uint16 nIndex) noexcept
{
	if (!pDict || nIndex == kInvalidIndex)
		return nullptr;

	const uint16 nLastAlloc = ReadField<uint16>(pDict, kLastAllocOffset);
	if (nLastAlloc == kInvalidIndex || nIndex > nLastAlloc)
		return nullptr;

	const int64 nAllocCount = ReadField<int64>(pDict, kAllocCountOffset);
	if (nAllocCount <= 0 || static_cast<uint64>(nIndex) >= static_cast<uint64>(nAllocCount))
		return nullptr;

	const uintp nElements = ReadField<uintp>(pDict, kElementsOffset);
	if (nElements < kMinimumUserPointer)
		return nullptr;

	const uint8* const pNode = reinterpret_cast<const uint8*>(nElements) + static_cast<size_t>(nIndex) * kNodeSize;
	const uintp nRecord = ReadField<uintp>(pNode, kNodeValueOffset);
	if (nRecord < kMinimumUserPointer)
		return nullptr;

	return reinterpret_cast<void*>(nRecord);
}
} // namespace WeaponInfo

#endif // GAME_CLIENT_WEAPONINFO_H
