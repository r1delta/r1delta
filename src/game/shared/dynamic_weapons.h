//=============================================================================//
//
// Purpose: Dynamic weapon registration: classes named in
//          scripts/weapon_manifest.txt that client.dll and server_local.dll
//          do not know are registered natively on both sides
//          (docs/re/dynamic_weapons.md).
//
// No manifest means stock behaviour: nothing is hooked into the registries
// and no connect check is made (the roster token is "none"). The manifest
// follows the enabled addons: each module half registers the classes of the
// manifest it reads at startup, and the classes a later manifest adds when
// the addons change (the server before a new game, the client before it
// connects). Native registries cannot forget a class, so a class whose addon
// was disabled stays registered but cannot be created. Registration order, so
// the native weapon IDs, then differ between processes; the two networked
// weapon IDs travel in a network order derived from the roster alone (see
// DynamicWeapons_NetworkOrder). The module-specific class construction is in
// client/dynamic_weapons_client.h and server/dynamic_weapons_server.h; this
// unit reads the manifest, owns the roster tokens and the connect gate.
//
// Origin: R1Delta shared/dynamic_weapons.cpp (final state).
//
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_H
#define DYNAMIC_WEAPONS_H

#include "game/shared/dynamic_weapons_registry.h"

#include <string>
#include <vector>

// The classes one mount of scripts/weapon_manifest.txt declares.
struct DynamicWeaponsRoster_t
{
	bool m_bPresent = false;            // a manifest exists
	std::vector<std::string> m_Names;   // sorted, unique; empty without a manifest
	std::string m_Token = "none";       // "none", or "<count>:<fnv1a64>" of m_Names
};

// True once the game filesystem exists, so a manifest can be read.
bool DynamicWeapons_FileSystemReady();

// Reads scripts/weapon_manifest.txt as the GAME search path resolves it now
// (the enabled addons decide which one wins). False, with the reason in
// 'svError', when it exists but cannot be read, does not parse or names a
// class without a scripts/weapons definition.
bool DynamicWeapons_ReadRoster(DynamicWeaponsRoster_t& roster, std::string& svError);

// The read a module half makes when it first publishes its classes: fatal
// with the reason when the manifest is unusable. 'pszSide' is "client" or
// "server".
DynamicWeaponsRoster_t DynamicWeapons_ReadStartupRoster(const char* pszSide);

// The classes of 'names' that travel under a weapon ID of their own: the
// sorted names the TFO modules do not register natively. The class at index i
// travels as DYNAMIC_WEAPONS_STOCK_COUNT + 1 + i, a stock class as its native
// ID. Server and client agree on the roster (the connect gate), so they agree
// on these IDs whatever their registries hold.
std::vector<std::string> DynamicWeapons_NetworkOrder(const std::vector<std::string>& names);

// Server: the roster of the running level: the classes that may be created
// and the token connecting clients must match. Set when the server registers
// its classes at startup and before every new game.
void DynamicWeapons_SetServerRoster(const DynamicWeaponsRoster_t& roster);
bool DynamicWeapons_IsServerClassEnabled(const char* pszName);

// Client: registers the classes 'roster' needs and adopts its network order;
// false, with the reason, when a class cannot be registered. Installed by the
// client.dll half.
typedef bool (*DynamicWeaponsClientPrepareFn_t)(const DynamicWeaponsRoster_t& roster, std::string& svError);
void DynamicWeapons_SetClientPrepare(DynamicWeaponsClientPrepareFn_t pfnPrepare);

// Client: reads the manifest now, has the client half prepare its roster and
// puts the roster token into the delta_weapon_roster userinfo convar. Called
// when the convar system comes up, before every connect, after FastDL mounts
// addons and before every new game of a listen server. No effect until the
// convar system and the filesystem are up.
void DynamicWeapons_PublishRosterToken();

// Server: false, with the reason written to 'pszReject', when the connecting
// client's roster token differs from the running level's (delta_weapon_roster_check).
bool DynamicWeapons_CheckConnect(const char* pszClientToken, char* pszReject, int nRejectLength);

// Client: handles a server connect rejection caused by a weapon roster
// mismatch. Finds the enabled addons whose scripts/weapon_manifest.txt keeps
// the local roster from matching the server's token in the reason, disables
// only those (leaving compatible addons enabled), applies the addon list and
// publishes the new roster. Returns true when the local roster now matches
// the server ('bChanged' says whether addons were disabled); false when no
// enabled addon can resolve the mismatch (the caller shows the reason).
bool DynamicWeapons_ClientRecoverFromReject(const char* pszRejectReason, bool& bChanged, std::string& svExplanation);

#endif // DYNAMIC_WEAPONS_H
