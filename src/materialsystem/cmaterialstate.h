//=============================================================================//
// Purpose: Native CMaterial state and shader-record ownership invariants.
//=============================================================================//
#pragma once
#include "tier0/platform.h"
#include <cstring>

namespace MaterialShaderRecord
{
constexpr size_t kMaterialShaderRecordOffset = 0x68;
constexpr size_t kShaderRecordFlagsOffset = 0x04;
constexpr size_t kShaderRecordTableOffset = 0x10;
constexpr uint32 kShaderRecordOwnsTableFlag = 0x80000000u;
constexpr uint64 kMinimumUserPointer = 0x10000u;
constexpr size_t kUnlitGenericTableBytes = 32;
constexpr size_t kVertexLitGenericTableBytes = 32;
constexpr size_t kLightmappedGenericTableBytes = 34;
using AllocateFn = void* (*)(size_t);
enum class RepairResult { Intact, Repaired, AllocationFailed };

inline uint64 ReadQword(const uint8* pRecord, size_t nOffset) noexcept
{
	uint64 nValue;
	memcpy(&nValue, pRecord + nOffset, sizeof(nValue));
	return nValue;
}
inline uint32 ReadDword(const uint8* pRecord, size_t nOffset) noexcept
{
	uint32 nValue;
	memcpy(&nValue, pRecord + nOffset, sizeof(nValue));
	return nValue;
}
inline void WriteQword(uint8* pRecord, size_t nOffset, uint64 nValue) noexcept
{
	memcpy(pRecord + nOffset, &nValue, sizeof(nValue));
}
inline void WriteDword(uint8* pRecord, size_t nOffset, uint32 nValue) noexcept
{
	memcpy(pRecord + nOffset, &nValue, sizeof(nValue));
}
inline constexpr bool IsInlineTextureHandle(uint64 nSlot) noexcept
{
	return nSlot != 0 && nSlot < kMinimumUserPointer;
}
inline RepairResult RepairShaderRecordTable(uint8* pRecord, size_t nTableBytes,
	AllocateFn pfnAllocate, uint64* pStaleValue = nullptr) noexcept
{
	if (!pRecord || !pfnAllocate || !nTableBytes)
		return RepairResult::Intact;
	const uint64 nSlot = ReadQword(pRecord, kShaderRecordTableOffset);
	if (!IsInlineTextureHandle(nSlot))
		return RepairResult::Intact;
	if (pStaleValue)
		*pStaleValue = nSlot;
	void* pBlock = pfnAllocate(nTableBytes);
	if (!pBlock)
		return RepairResult::AllocationFailed;
	memset(pBlock, 0, nTableBytes);
	WriteQword(pRecord, kShaderRecordTableOffset, reinterpret_cast<uintp>(pBlock));
	WriteDword(pRecord, kShaderRecordFlagsOffset, ReadDword(pRecord, kShaderRecordFlagsOffset) | kShaderRecordOwnsTableFlag);
	return RepairResult::Repaired;
}
inline bool ClearUnownedShaderRecordTable(uint8* pRecord) noexcept
{
	if (!pRecord || (ReadDword(pRecord, kShaderRecordFlagsOffset) & kShaderRecordOwnsTableFlag)
		|| !ReadQword(pRecord, kShaderRecordTableOffset))
		return false;
	WriteQword(pRecord, kShaderRecordTableOffset, 0);
	return true;
}
}

namespace MaterialLoad
{
constexpr size_t kKeyValuesBytes = 80;
constexpr uint16 kMaterialInitializedFlag = 0x4u;
// CMaterial's data starts after its inherited vptr. Offsets below are relative
// to that data, not a second object/vtable model.
struct State_t
{
	uint8 unknown08[8];
	void* pShader;
	uint8 unknown18[14];
	uint16 nFlags;
	uint8 unknown28[16];
	void* pContexts[2];
	uint8 unknown48[0x20];
	uint8 shaderRecord[24];
	uint8 unknown80[0x48];
	void* pKeyValues;
};
static_assert(sizeof(State_t) == 0xC8);
static_assert(offsetof(State_t, pShader) + 8 == 0x10);
static_assert(offsetof(State_t, nFlags) + 8 == 0x26);
static_assert(offsetof(State_t, pContexts) + 8 == 0x38);
static_assert(offsetof(State_t, shaderRecord) + 8 == MaterialShaderRecord::kMaterialShaderRecordOffset);
static_assert(offsetof(State_t, pKeyValues) + 8 == 0xC8);
inline bool FailedToReadVmt(const State_t& material) noexcept
{
	return !(material.nFlags & kMaterialInitializedFlag) && !material.pKeyValues
		&& !material.pShader && !material.pContexts[0] && !material.pContexts[1];
}
inline bool HasValidContexts(const State_t& material) noexcept
{
	return material.pContexts[0] && material.pContexts[1];
}
}
