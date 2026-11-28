//=============================================================================//
// Purpose: Native Memory_Init hunk reservation for converted maps.
//=============================================================================//
#include "core/stdafx.h"
#include "engine/zone.h"

static void* (*s_pHunkAllocName)(int, const char*, bool);

void* Hunk_AllocName(int nSize, const char* pszName, bool bClear)
{
	return s_pHunkAllocName(nSize, pszName, bClear);
}

ON_DLL_LOAD("engine.dll", VMemoryInitBindings, [](CModule&)
{
	g_pHunkMemoryStackMaxSize = Module_CheckedRVA(g_EngineDll, 0x1D9950, "40 53 48 83 EC 40 BB 00 00 00 20 48 C7 44 24 28 10 00 00 00 44 8B C3").Offset(7);
	Module_CheckedRVA(g_EngineDll, 0x1D9720, "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 30").GetPtr(s_pHunkAllocName);
});
ON_DLL_LOAD_RELIESON("engine.dll", VR2MapsPatches, (VLimitStatsEnginePatches, VR2MapsBindings, VMemoryInitBindings), [](CModule&)
{
	// Converted maps (and their lightmaps) need more hunk than the stock 512 MiB; the patch is applied before
	// Host_Init runs Memory_Init, in every mode (the dedicated server loads the same BSPs).
	const unsigned int nMaxSize = HUNK_MEMORY_STACK_MAX_SIZE;
	g_pHunkMemoryStackMaxSize.Patch({ static_cast<uint8>(nMaxSize), static_cast<uint8>(nMaxSize >> 8),
		static_cast<uint8>(nMaxSize >> 16), static_cast<uint8>(nMaxSize >> 24) });

});

ON_DLL_UNLOAD("engine.dll", VR2MapsCleanup, [](CModule&)
{
	const unsigned int nMaxSize = HUNK_MEMORY_STACK_MAX_SIZE_STOCK;
	g_pHunkMemoryStackMaxSize.Patch({ static_cast<uint8>(nMaxSize), static_cast<uint8>(nMaxSize >> 8),
		static_cast<uint8>(nMaxSize >> 16), static_cast<uint8>(nMaxSize >> 24) });
});
