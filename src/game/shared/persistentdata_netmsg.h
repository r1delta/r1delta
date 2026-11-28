//=============================================================================//
//
// Purpose: SDK persistent-data session identity over native server client slots.
//          Message serialization belongs to common/netmessages.cpp; native
//          client command and signon hooks belong to their engine owners.
//
//=============================================================================//
#ifndef PERSISTENTDATA_NETMSG_H
#define PERSISTENTDATA_NETMSG_H

#include "game/shared/persistentdata_state.h"

// Resolves the connection in a server player slot; false for empty slots.
bool PData_ResolveServerSession(int nSlot, PersistentDataState::SessionKey& session);

// Number of server player slots, 0 while no server runs.
int PData_ServerMaxClients();

#endif // PERSISTENTDATA_NETMSG_H
