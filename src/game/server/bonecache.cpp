//=============================================================================//
//
// Purpose: Server bone cache size (docs/re/entity_limits.md 2.4,
//          'Implemented').
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/bonecache.h"

// Offset of the imm32 inside 'mov qword ptr [rip+disp32], imm32'
// (48 C7 05 disp32 imm32).
constexpr ptrdiff_t SERVER_BONE_CACHE_IMMEDIATE_OFFSET = 7;

static_assert(SERVER_BONE_CACHE_SIZE_SDK > SERVER_BONE_CACHE_SIZE_STOCK);

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerBoneCache, [](CModule&)
{
	g_pServerBoneCacheSize = Module_CheckedRVA(g_ServerDll, 0x6656F7, "48 C7 05 D6 78 7A 00 00 00 02 00");
	LogVarAdr("g_pServerBoneCacheSize", g_pServerBoneCacheSize);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VServerBoneCachePatches, VServerBoneCache, [](CModule&)
{

	// This runs from the loader notification, before server_local.dll's
	// entry point. The static constructor at +0x665670 is reached from the
	// dynamic initializer at +0x6E510 (an entry of the CRT initializer table),
	// so it stores the patched size; the only reader of the size is the cache
	// at +0x6660F0.
	//
	// 'mov qword ptr [0xE0CFD8], 20000h' sets the cache's target size. The
	// sign-extended 32-bit immediate (00 00 02 00 -> 00 00 20 00) is the only
	// change; the instruction keeps its length and has no relocation in the
	// immediate.
	g_pServerBoneCacheSize.Offset(SERVER_BONE_CACHE_IMMEDIATE_OFFSET).Patch({
		static_cast<uint8>(SERVER_BONE_CACHE_SIZE_SDK),
		static_cast<uint8>(SERVER_BONE_CACHE_SIZE_SDK >> 8),
		static_cast<uint8>(SERVER_BONE_CACHE_SIZE_SDK >> 16),
		static_cast<uint8>(SERVER_BONE_CACHE_SIZE_SDK >> 24) });

	DevMsg(eDLL_T::SERVER, "Raised the server bone cache from %u KiB to %u KiB\n",
		SERVER_BONE_CACHE_SIZE_STOCK / 1024, SERVER_BONE_CACHE_SIZE_SDK / 1024);
});
