//=============================================================================//
//
// Purpose: Keep large vcollide_t keyvalues in plain text so vphysics's packed
//          KV format cannot overflow its 16-bit header offsets.
//
// vphysics.dll's packed keyvalues header (0x4CEF0 -> 0x4C530) stores the token
// count, string count, values byte count and values byte offset in uint16
// fields. A converted map with many virtual tricoll records (e.g. Kings Canyon
// unclipped with 23,303 vtric blocks = 93,222 tokens, ~746 KB packed) wraps
// those offsets modulo 65,536, overwrites earlier tokens with value data, and
// crashes CPhysicsKeyParser at vphysics.dll+0x4C2E9.
//
// When a vcollide_t's keyvalues text is large enough to approach that limit,
// VCollideLoad skips packing via a thread-local flag, stores a plain-text copy
// allocated with vphysics.dll's own malloc (freed by VCollideUnload), and
// clears bit 15 of solidCount so VPhysicsKeyParserCreate selects the native
// plain-text CPhysicsKeyParser (+0x104F4).
//
//=============================================================================//
#include "core/stdafx.h"
#include <cstring>

struct VCollideHeader_t
{
	uint16 m_nSolidCountAndPacked;
	uint16 m_nDescSize;
	void** m_ppSolids;
	char* m_pKeyValues;
	void* m_pUserData;
};

static constexpr uint16 VCOLLIDE_PACKED_FLAG = 0x8000;
static constexpr uint16 VCOLLIDE_SOLID_COUNT_MASK = 0x7FFF;
// Packed header stores tokens*8 + 12 + strings + align in uint16. Even a
// dense block of short key/value pairs reaches 8,190 tokens well under 64 KB
// of text; keeping anything >= 32 KB plain avoids any uint16 wrap with wide margin.
static constexpr size_t VCOLLIDE_MAX_PACKED_TEXT_BYTES = 32 * 1024;

typedef void* (*VPhysicsMallocFn)(size_t nBytes);
static VPhysicsMallocFn s_pVPhysicsMalloc = nullptr;

static thread_local bool t_bSkipKeyValuesPack = false;
static thread_local bool t_bSkippedKeyValuesPack = false;
static thread_local size_t t_nRawKeyValuesLen = 0;
ON_DLL_LOAD("vphysics.dll", VPhysicsKeyValuesMallocBind, [](CModule& module)
{
	s_pVPhysicsMalloc = Module_CheckedRVA(module, 0xFD0B8,
		"40 53 48 83 EC 20 48 8B D9 EB 21 48 8B CB E8 5D F8 00 00 85 C0 75 12").RCast<VPhysicsMallocFn>();
});

static size_t VCollide_ComputeKeyValuesOffset(const char* const pBuffer, const int nSolidCount, const int nSize)
{
	if (!pBuffer || nSolidCount < 0 || nSize <= 0)
		return static_cast<size_t>(nSize > 0 ? nSize : 0);

	size_t nOffset = 0;
	const size_t nLimit = static_cast<size_t>(nSize);
	for (int i = 0; i < nSolidCount; ++i)
	{
		if (nOffset + sizeof(int32) > nLimit)
			return nLimit;

		int32 nSolidSize = 0;
		memcpy(&nSolidSize, pBuffer + nOffset, sizeof(nSolidSize));
		nOffset += sizeof(int32);
		if (nSolidSize < 0 || static_cast<size_t>(nSolidSize) > nLimit - nOffset)
			return nLimit;

		nOffset += static_cast<size_t>(nSolidSize);
	}
	return nOffset;
}

DECLARE_HOOK(Physics_PackKeyValues,
	"vphysics.dll + 0x4CEF0 : 4C 89 44 24 18 89 54 24 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC",
	[](auto& hook, const char* const pText, int nTextSize, int* const pOutSize) -> char*
{
	if (!t_bSkipKeyValuesPack || !s_pVPhysicsMalloc || !pText)
		return hook.Original(pText, nTextSize, pOutSize);

	const size_t nLen = t_nRawKeyValuesLen;
	char* const pCopy = static_cast<char*>(s_pVPhysicsMalloc(nLen + 1));
	if (!pCopy)
		return hook.Original(pText, nTextSize, pOutSize);

	memcpy(pCopy, pText, nLen);
	pCopy[nLen] = '\0';
	if (pOutSize)
		*pOutSize = 0;

	t_bSkippedKeyValuesPack = true;
	return pCopy;
});

DECLARE_HOOK(Physics_VCollideLoad,
	"vphysics.dll + 0x101C0 : 40 53 55 56 41 55 41 57 48 83 EC 20 33 C0 4D 63 E8 48 89 02 B9 FF 7F 00",
	[](auto& hook, void* const pThis, VCollideHeader_t* const pOutput, int nSolidCount,
		const char* const pBuffer, int nSize, bool bSwap) -> void
{
	if (!pOutput || !pBuffer || nSize <= 0 || nSolidCount < 0 || bSwap)
	{
		hook.Original(pThis, pOutput, nSolidCount, pBuffer, nSize, bSwap);
		return;
	}

	const size_t nKvOffset = VCollide_ComputeKeyValuesOffset(pBuffer, nSolidCount, nSize);
	const size_t nKvBytes = (nKvOffset < static_cast<size_t>(nSize))
		? static_cast<size_t>(nSize) - nKvOffset
		: 0;

	if (nKvBytes < VCOLLIDE_MAX_PACKED_TEXT_BYTES || !s_pVPhysicsMalloc)
	{
		hook.Original(pThis, pOutput, nSolidCount, pBuffer, nSize, bSwap);
		return;
	}

	const bool bPrevSkip = t_bSkipKeyValuesPack;
	const bool bPrevSkipped = t_bSkippedKeyValuesPack;
	const size_t nPrevLen = t_nRawKeyValuesLen;

	t_bSkipKeyValuesPack = true;
	t_bSkippedKeyValuesPack = false;
	t_nRawKeyValuesLen = nKvBytes;

	hook.Original(pThis, pOutput, nSolidCount, pBuffer, nSize, bSwap);

	if (t_bSkippedKeyValuesPack)
	{
		pOutput->m_nSolidCountAndPacked &= VCOLLIDE_SOLID_COUNT_MASK;
		pOutput->m_nDescSize = 0;
		DevMsg(eDLL_T::ENGINE, "VPhysics: kept %zu-byte vcollide keyvalues in plain text (avoiding uint16 packed overflow)\n",
			nKvBytes);
	}

	t_bSkipKeyValuesPack = bPrevSkip;
	t_bSkippedKeyValuesPack = bPrevSkipped;
	t_nRawKeyValuesLen = nPrevLen;
});
