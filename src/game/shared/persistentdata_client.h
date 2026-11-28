//=============================================================================//
//
// Purpose: Client side of persistent data: the store file, the '__' command
//          and the '__ <key>' userinfo convars.
//
//=============================================================================//
#ifndef PERSISTENTDATA_CLIENT_H
#define PERSISTENTDATA_CLIENT_H

#include "tier0/platform.h"
#include "common/netmessages.h"

// Loads the store once per process and mirrors it into convars.
bool PData_ClientEnsureLoaded();

// Loads the store and marks the archived profile owner before profile.cfg is written.
void PData_ClientPrepareProfileWrite();

// Registers the '__' command (client mode only).
void PData_ClientRegisterCommands();

// True while a '__ <key> <value> nosend' runs: the NET_SetConVar the engine
// writes for that change goes out empty.
bool PData_ClientIsNoSend();

// Sets the flag above; returns its previous value.
bool PData_ClientSetNoSend(const bool bNoSend);

// True while a command the connected server sent runs. A '__' write from the
// server is refused when it would lower gen, initializedVersion or xp (without
// a regeneration's gen increase) or clear previouslyInitialized; the player's
// own console and config commands are never judged. Returns the previous value.
bool PData_ClientSetServerCommand(const bool bServerCommand);

// Number of '__ <key>' convars created; a message carrying at least this
// many entries is the complete data set.
size_t PData_ClientConVarCount();

// Every schema-valid '__ <key>' convar, for the signon message.
void PData_ClientCollectSignonEntries(std::vector<NET_SetConVar::cvar_t>& entries);

// Debounced save, called every frame.
void PData_ClientRunFrame(const double flNow);

// Mirrors the store into the '__ <key>' convars again after the schema was
// reloaded: entries a mod's schema accepts now get their convars and values
// back. No-op until the store is loaded.
void PData_ClientOnSchemaReloaded();

#endif // PERSISTENTDATA_CLIENT_H
