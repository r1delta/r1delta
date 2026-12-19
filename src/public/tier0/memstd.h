//===========================================================================//
//
// Purpose: TFO native allocators and SDK allocations shared with the game.
//
// Every game module links its own static C runtime. By default its CRT
// entries are redirected to mimalloc (tier0/mimalloc_redirect.cpp), while the
// SDK and unhooked modules allocate from the process heap (HeapAlloc on
// GetProcessHeap, see docs/re/cvar.md). Shared blocks can therefore be owned
// by either allocator; GameHeap_Free/Realloc/GetSize dispatch on ownership.
//
//===========================================================================//
#ifndef TIER0_MEMSTD_H
#define TIER0_MEMSTD_H
#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "tier0/mimalloc_redirect.h"
#include <windows.h>

// Module-local CRT entries. Keep malloc's nullable result and operator new's
// new-handler/exception behavior; sharing a heap does not make them equivalent.
extern void*(*v_EngineMalloc)(size_t nSize);
extern void(*v_EngineFree)(void* pBlock);
extern void*(*v_EngineOperatorNew)(size_t nSize);
extern void*(*v_ServerOperatorNew)(size_t nSize);
// The server CRT's free (jump thunk) and _msize: HeapSize on the CRT heap,
// which is the process heap (__acrt_initialize_heap, +0x729748).
extern void(*v_ServerFree)(void* pBlock);
extern size_t(*v_Server_msize)(void* pBlock);
extern void*(*v_MaterialSystem_OperatorNew)(size_t nSize);

//-----------------------------------------------------------------------------
// Purpose: allocates a block the game may reallocate or free
// Input  : nSize - in bytes, must not be 0
//-----------------------------------------------------------------------------
inline void* GameHeap_Alloc(const size_t nSize)
{
	void* const pMem = HeapAlloc(GetProcessHeap(), 0, nSize);

	if (!pMem)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Out of memory allocating %zu bytes from the game heap\n", nSize);
	}

	return pMem;
}

//-----------------------------------------------------------------------------
// Purpose: resizes a block that came from the game heap
// Input  : *pMem - block to resize, null allocates a new block
//          nSize - in bytes, 0 frees the block
//-----------------------------------------------------------------------------
inline void* GameHeap_Realloc(void* const pMem, const size_t nSize)
{
	if (!nSize)
	{
		MimallocRedirect_Free(pMem);
		return nullptr;
	}
	if (!pMem)
		return GameHeap_Alloc(nSize);

	if (MimallocRedirect_Owns(pMem))
		return MimallocRedirect_Realloc(pMem, nSize);

	void* const pNewMem = HeapReAlloc(GetProcessHeap(), 0, pMem, nSize);

	if (!pNewMem)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Out of memory growing a game heap block to %zu bytes\n", nSize);
	}

	return pNewMem;
}

//-----------------------------------------------------------------------------
// Purpose: frees a block that came from the game heap; null is ignored
//-----------------------------------------------------------------------------
inline void GameHeap_Free(void* const pMem)
{
	MimallocRedirect_Free(pMem);
}

//-----------------------------------------------------------------------------
// Purpose: returns the size of a non-null block from the game heap
//-----------------------------------------------------------------------------
inline size_t GameHeap_GetSize(void* const pMem)
{
	if (!pMem)
		return HeapSize(GetProcessHeap(), 0, pMem);
	return MimallocRedirect_Owns(pMem)
		? MimallocRedirect_GetSize(pMem)
		: HeapSize(GetProcessHeap(), 0, pMem);
}

#endif // TIER0_MEMSTD_H
