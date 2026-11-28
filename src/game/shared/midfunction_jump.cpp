//=============================================================================//
//
// Purpose: Redirects a few instructions inside a game function to an
//          assembly bridge
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/midfunction_jump.h"

constexpr uint8 OPCODE_JMP_REL32 = 0xE9;
constexpr uint8 OPCODE_NOP = 0x90;
constexpr size_t JMP_REL32_SIZE = 5;

// jmp qword ptr [rip+0] followed by the absolute target.
constexpr uint8 JMP_ABS64_PREFIX[] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
constexpr size_t JMP_ABS64_SIZE = sizeof(JMP_ABS64_PREFIX) + sizeof(uint64);

//-----------------------------------------------------------------------------
// Purpose: replaces the instructions at a site with a jump to a bridge
//-----------------------------------------------------------------------------
void CMidFunctionJump::Install(const CMemory site, const size_t nSize, const void* const pBridge, const char* const pszName)
{
	if (nSize < JMP_REL32_SIZE)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Bridge site '%s' is %zu bytes; a jump needs %zu\n", pszName, nSize, JMP_REL32_SIZE);

	// A native DLL unload does not restore unmapped instructions. Reclaim
	// its relay on reload without touching the previous module's site.
	if (m_pRelay)
	{
		VirtualFree(m_pRelay, 0, MEM_RELEASE);
		m_pRelay = nullptr;
	}

	// The bridge is in the SDK, which can be further than a rel32 jump from
	// the game module: go through an absolute jump placed near the site.
	DWORD nRelaySize = 0;
	uint8* const pRelay = static_cast<uint8*>(DetourAllocateRegionWithinJumpBounds(site.RCast<void*>(), &nRelaySize));

	if (!pRelay || nRelaySize < JMP_ABS64_SIZE)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to allocate the jump relay of bridge site '%s'\n", pszName);

	const uint64 nBridge = reinterpret_cast<uint64>(pBridge);
	memcpy(pRelay, JMP_ABS64_PREFIX, sizeof(JMP_ABS64_PREFIX));
	memcpy(pRelay + sizeof(JMP_ABS64_PREFIX), &nBridge, sizeof(nBridge));

	DWORD nOldProtect = 0;
	VirtualProtect(pRelay, nRelaySize, PAGE_EXECUTE_READ, &nOldProtect);
	FlushInstructionCache(GetCurrentProcess(), pRelay, JMP_ABS64_SIZE);

	const int64 nDisplacement = reinterpret_cast<int64>(pRelay) - static_cast<int64>(site.GetPtr() + JMP_REL32_SIZE);
	const int32 nDisplacement32 = static_cast<int32>(nDisplacement);

	vector<uint8> patch(nSize, OPCODE_NOP);
	patch[0] = OPCODE_JMP_REL32;
	memcpy(&patch[1], &nDisplacement32, sizeof(nDisplacement32));

	m_Site = site;
	m_Original.assign(site.RCast<const uint8*>(), site.RCast<const uint8*>() + nSize);
	m_pRelay = pRelay;

	site.Patch(patch);
	FlushInstructionCache(GetCurrentProcess(), site.RCast<void*>(), nSize);
}

//-----------------------------------------------------------------------------
// Purpose: puts the original instructions back
//-----------------------------------------------------------------------------
void CMidFunctionJump::Remove()
{
	if (!m_pRelay)
		return;

	m_Site.Patch(m_Original);
	FlushInstructionCache(GetCurrentProcess(), m_Site.RCast<void*>(), m_Original.size());

	VirtualFree(m_pRelay, 0, MEM_RELEASE);
	m_pRelay = nullptr;
}
