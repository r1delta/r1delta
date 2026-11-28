//=============================================================================//
//
// Purpose: Persistent data ("pdata"): the client owns a player's progression,
//          keeps it in its store file and mirrors it into userinfo convars
//          named '__ <key>'; servers read what the client replicated and
//          write by sending the client '__ "<key>" "<value>"'.
//
//          persistentdata.cpp      schema loading, shared helpers, lifecycle
//          persistentdata_client   store file, '__' command, convars, natives
//          persistentdata_server   per-slot state, natives, resends
//          persistentdata_netmsg   NET_SetConVar transport and the client's
//                                  string command filter (engine.dll hooks)
//
//=============================================================================//
#ifndef PERSISTENTDATA_H
#define PERSISTENTDATA_H

#include "tier0/platform.h"
#include <string>

// The command servers send and the prefix of every pdata convar name.
#define PERSIST_COMMAND "__"
constexpr char PDATA_CONVAR_PREFIX[] = PERSIST_COMMAND " ";
constexpr size_t PDATA_CONVAR_PREFIX_LENGTH = sizeof(PDATA_CONVAR_PREFIX) - 1;

// Longest key, value or convar name the pipeline accepts.
constexpr size_t PDATA_MAX_TOKEN_LENGTH = 254;

// Marks the '__ <key>' convars. The engine does not use this bit.
constexpr int FCVAR_PERSIST = static_cast<int>(1u << 31);

// Entry a client appends when a NET_SetConVar carries its complete data set.
constexpr char PDATA_FULL_SNAPSHOT_MARKER[] = "_r1dpfull";

//-----------------------------------------------------------------------------
// Shared helpers
//-----------------------------------------------------------------------------
// True for a non-empty printable token without the characters a console
// command could be broken out with (see PersistentDataStore::IsSafeToken).
bool PData_IsValidUserInfo(const char* const pszValue);

bool PData_IsPersistentConVarName(const char* const pszName);

// Builds '__ <key>'; false for keys that are empty or too long.
bool PData_MakeConVarName(const char* const pszKey, std::string& svName);

// Schema checks against '_pdef.nut'; the schema is loaded on first use.
bool PDef_IsValidKeyAndValue(const char* const pszKey, const char* const pszValue);
// Index check only; prints the out of bound index.
bool PDef_ValidateKeyIndices(const char* const pszKey);
// Parses the schema again after the addon set changed (called from
// persistentdata_flush.cpp); false when nothing was replaced. Main thread only.
bool PDef_Reload();

// Monotonic seconds used for save debouncing and resend timers.
double PData_Now();

//-----------------------------------------------------------------------------
// Lifecycle (registered by VPersistentDataNet when engine.dll maps)
//-----------------------------------------------------------------------------
void PData_Init();

// Per frame: server resends and the client's debounced save.
void PData_RunFrame(double flRealTime);

// Client: saves the store now if it has unsaved changes.
void PData_Flush(const bool bQuiet);

//-----------------------------------------------------------------------------
// Server
//-----------------------------------------------------------------------------
// The value the server considers current for a player's bare schema key
// ('xp', not '__ xp'): an unacknowledged server write, else the value the
// client replicated. False when nothing is known for that slot and key.
bool PData_ServerGetValue(int nSlot, const char* pszKey, std::string& svOut);

#endif // PERSISTENTDATA_H
