//=============================================================================//
// Purpose: Manifest class registration on the server: before the server
//          class list is published at startup, and before each new game for
//          the classes a changed addon selection adds.
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_SERVER_H
#define DYNAMIC_WEAPONS_SERVER_H

void DynamicWeapons_RegisterServer(bool bDeferrable);

// Read-only pre-flight check before Host_NewGame tears down the current map.
bool DynamicWeapons_ValidateServerRoster();

// Engine, after old-level teardown (CGameServer::Clear) and before SpawnServer
// copies m_nServerClasses: reads the manifest the enabled addons resolve to
// now, registers/relinks/unlinks classes, renumbers class IDs, and invalidates
// cached weapon KeyValues when addons changed.
bool DynamicWeapons_PrepareServerGame(bool bServerDead);

#endif // DYNAMIC_WEAPONS_SERVER_H
