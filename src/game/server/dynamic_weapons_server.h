//=============================================================================//
// Purpose: Manifest class registration on the server: before the server
//          class list is published at startup, and before each new game for
//          the classes a changed addon selection adds.
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_SERVER_H
#define DYNAMIC_WEAPONS_SERVER_H

void DynamicWeapons_RegisterServer(bool bDeferrable);

// Engine, before a new game loads its map: reads the manifest the enabled
// addons resolve to now, registers the classes it adds and makes it the
// roster of the game (the classes that may be created, the token clients must
// match, the network order of the weapon IDs). 'bServerDead' tells that no
// game runs, which adding server classes requires. False, with a warning,
// when the manifest is unusable or its classes cannot be added: the game must
// not load then.
bool DynamicWeapons_PrepareServerGame(bool bServerDead);

#endif // DYNAMIC_WEAPONS_SERVER_H
