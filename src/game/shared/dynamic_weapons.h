//=============================================================================//
//
// Purpose: Dynamic weapon registration: classes named in
//          scripts/weapon_manifest.txt that client.dll and server_local.dll
//          do not know are registered natively on both sides before the
//          class lists are published (docs/re/dynamic_weapons.md).
//
// No manifest means stock behaviour: nothing is hooked into the registries
// and no connect check is made (the roster token is "none"). The module-
// specific class construction is in client/dynamic_weapons_client.h and
// server/dynamic_weapons_server.h; this unit reads the manifest, owns the
// roster token and the connect gate.
//
// Origin: R1Delta shared/dynamic_weapons.cpp (final state).
//
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_H
#define DYNAMIC_WEAPONS_H

#include "game/shared/dynamic_weapons_registry.h"

#include <string>
#include <vector>

// Reads scripts/weapon_manifest.txt through the GAME search path the first
// time a side publishes its class list and returns the roster: the sorted,
// unique class names, empty without a manifest. Client and server each call
// it; a second read that differs from the first is fatal. A manifest that
// does not parse, or a class without a scripts/weapons definition, is fatal
// with a message naming the problem. 'pszSide' is "client" or "server".
const std::vector<std::string>& DynamicWeapons_ReadRoster(const char* pszSide);

// True once the game filesystem exists, so a manifest can be read.
bool DynamicWeapons_FileSystemReady();

// "none", or "<count>:<fnv1a64>" of the roster once it was read.
std::string DynamicWeapons_RosterToken();

// Client: puts the roster token into the delta_weapon_roster userinfo convar
// (no effect until the convar system is up; called again when it comes up and
// before every connect).
void DynamicWeapons_PublishRosterToken();

// Records that a side registered its classes. When both sides of a listen
// server did, the IDs of every manifest class must agree (fatal otherwise).
void DynamicWeapons_NoteRegistered(const bool bClient, const WeaponRegistry_t* pRegistry);

// Server: false, with the reason written to 'pszReject', when the connecting
// client's roster token differs from this server's (delta_weapon_roster_check).
bool DynamicWeapons_CheckConnect(const char* pszClientToken, char* pszReject, int nRejectLength);

#endif // DYNAMIC_WEAPONS_H
