//=============================================================================//
//
// Purpose: Server side of persistent data: the per slot view of each
//          connected client's data, unacknowledged writes and their resends.
//
//=============================================================================//
#ifndef PERSISTENTDATA_SERVER_H
#define PERSISTENTDATA_SERVER_H

#include "common/netmessages.h"
#include "game/shared/persistentdata_state.h"

// Reconciles accepted and schema-rejected client values against pending writes.
// Only a signon or full snapshot makes the client's persistent data ready.
void PData_ServerReconcileIncoming(const int nSlot, std::vector<NET_SetConVar::cvar_t>& staged,
	const PersistentDataState::KeyList& rejected, const PersistentDataState::ReportKind kind);

// The slot's connection closed; forget everything about it.
void PData_ServerOnClientCleared(const int nSlot);

// Resends unacknowledged writes that are due.
void PData_ServerRunFrame(const double flNow);

// Read/write the current mirrored value, servicing pending resends atomically
// with the operation. Keys are validated against the loaded schema.
bool PData_ServerGetCurrentValue(const int nSlot, const char* const pszKey, std::string& svValue);
void PData_ServerSetCurrentValue(const int nSlot, const char* const pszKey, const char* const pszValue);
bool PData_ServerIsReady(const int nSlot);

#endif // PERSISTENTDATA_SERVER_H
