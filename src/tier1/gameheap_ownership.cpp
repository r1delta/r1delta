//===========================================================================//
//
// Purpose: Shared game heap blocks owned by mimalloc (redirected game CRT) or
//          by the process heap (SDK and unhooked modules).
//
//===========================================================================//
#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "tier0/mimalloc_redirect.h"
#include <windows.h>
#include <mimalloc.h>

bool MimallocRedirect_Owns(const void* const pMem)
{
	return pMem && mi_any_heap_contains(pMem);
}

void* MimallocRedirect_Realloc(void* const pMem, const size_t nSize)
{
	if (!pMem)
		return mi_malloc(nSize ? nSize : 1);
	if (!nSize)
	{
		mi_free(pMem);
		return nullptr;
	}
	void* pNew = nullptr;
	if (mi_any_heap_contains(pMem))
		pNew = mi_realloc(pMem, nSize);
	else
		pNew = HeapReAlloc(GetProcessHeap(), 0, pMem, nSize);
	if (!pNew)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Out of memory growing a game heap block to %zu bytes\n", nSize);
	return pNew;
}

void MimallocRedirect_Free(void* const pMem)
{
	if (!pMem)
		return;
	if (mi_any_heap_contains(pMem))
		mi_free(pMem);
	else
		HeapFree(GetProcessHeap(), 0, pMem);
}

size_t MimallocRedirect_GetSize(const void* const pMem)
{
	if (!pMem)
		return 0;
	if (mi_any_heap_contains(pMem))
		return mi_usable_size(pMem);
	return HeapSize(GetProcessHeap(), 0, pMem);
}
