//===========================================================================//
//
// Purpose: mimalloc redirect for TFO module CRT allocations (default on).
//
//===========================================================================//
#ifndef TIER0_MIMALLOC_REDIRECT_H
#define TIER0_MIMALLOC_REDIRECT_H

#include <stddef.h>

// Enables the redirect unless '-r1delta_nomimalloc' is on the command line.
void MimallocRedirect_Init(const char* pszCmdLine);

// Helpers for shared blocks that may be mimalloc-owned (game CRT) or on the
// process heap (SDK / unhooked modules).
bool MimallocRedirect_Owns(const void* pMem);
void* MimallocRedirect_Realloc(void* pMem, size_t nSize);
void MimallocRedirect_Free(void* pMem);
size_t MimallocRedirect_GetSize(const void* pMem);

#endif // TIER0_MIMALLOC_REDIRECT_H
