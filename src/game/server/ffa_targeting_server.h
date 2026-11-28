//=============================================================================//
//
// Purpose: Server side of the FFA (free for all) targeting rules: smart ammo
//          locks and observer targets treat every other player as an enemy
//          when the server script turned FFA on
//
//=============================================================================//
#ifndef FFA_TARGETING_SERVER_H
#define FFA_TARGETING_SERVER_H
#include "tier0/platform.h"
#include "game/server/player.h"

class CBaseEntity;

void* Server_EntityFromHandle(uint32 nHandle);
bool Server_IsObserverTarget(CBaseEntity* pObserver, CBaseEntity* pCandidate);

// Team gates of the smart ammo target filter (server_local.dll 0x5BFEB0).
inline CMemory g_ServerSmartAmmoOwnerGate;  // owner mismatch path: cmp, jnz, jmp
inline CMemory g_ServerSmartAmmoPlayerGate; // player and NPC path: cmp, jz
inline CMemory g_ServerSmartAmmoAccept;
inline CMemory g_ServerSmartAmmoReject;

// The server's entity list (CGlobalEntityList entries: entity, serial).
inline uint8* g_pServerEntityList;


#endif // FFA_TARGETING_SERVER_H
