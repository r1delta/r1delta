//=============================================================================//
//
// Purpose: Server bone cache size (docs/re/entity_limits.md 2.1, 2.4; rank 4).
//
// g_StudioBoneCache (CDataManager<CBoneCache>, server_local.dll+0xE0CFD0) keeps
// the bone matrices that hitbox, attachment and lag compensation queries use.
// Its target size is 128 KiB, a fraction of what 64 players with titans and
// NPCs need (about 800 KiB); the least recently used caches are purged and a
// purged entity runs a full SetupBones on its next query. The size is raised
// to 2 MiB.
//
//=============================================================================//
#ifndef SERVER_BONECACHE_H
#define SERVER_BONECACHE_H
#include "tier0/platform.h"

/* ==== BONE CACHE ====================================================================================================================================================== */
// The imm32 (sign-extended to 64 bits) of 'mov qword [g_StudioBoneCache+8], imm32' in the
// static constructor (server_local.dll+0x665670): the cache's target size in
// bytes. Stock value 128 KiB, SDK value 2 MiB.
constexpr uint32 SERVER_BONE_CACHE_SIZE_STOCK = 0x20000;
constexpr uint32 SERVER_BONE_CACHE_SIZE_SDK = 0x200000;

// The whole 'mov qword ptr [rip+disp], imm32' instruction.
inline CMemory g_pServerBoneCacheSize;


#endif // SERVER_BONECACHE_H
