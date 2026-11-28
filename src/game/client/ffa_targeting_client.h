//=============================================================================//
//
// Purpose: Client side of the FFA (free for all) targeting rules: the smart
//          ammo lock and the minimap treat every other player as an enemy
//          when the client script turned FFA on
//
//=============================================================================//
#ifndef FFA_TARGETING_CLIENT_H
#define FFA_TARGETING_CLIENT_H
#include "tier0/module.h"

// The player an entity belongs to: itself, its boss player or up its owner
// chain; null when it belongs to none. Dispatch uses the canonical native model.
void* FfaClient_ResolveOwningPlayer(void* pEntity);

// Team gate of the smart ammo target filter (client.dll 0x4D0A90).
inline CMemory g_ClientSmartAmmoGate;
inline CMemory g_ClientSmartAmmoAccept;
inline CMemory g_ClientSmartAmmoReject;

// Minimap object update (client.dll 0x38F1C0): the instruction after the
// relationship classification, and the default visibility team gate.
inline CMemory g_ClientMinimapClassificationSite;
inline CMemory g_ClientMinimapClassificationContinue;
inline CMemory g_ClientMinimapDefaultVisibilityGate;
inline CMemory g_ClientMinimapDefaultVisibilityShow;
inline CMemory g_ClientMinimapDefaultVisibilityEnemy;


#endif // FFA_TARGETING_CLIENT_H
