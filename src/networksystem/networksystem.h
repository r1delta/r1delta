//=============================================================================//
//
// Purpose: Start-up of the networking systems (master server client, script
//          natives, client identity).
//
//=============================================================================//
#ifndef NETWORKSYSTEM_H
#define NETWORKSYSTEM_H

///////////////////////////////////////////////////////////////////////////////
// No engine addresses: attaching this context when engine.dll is mapped is
// the start-up point of the networking systems. It is earlier than any host
// callback and than the creation of the UI and server script VMs, so the
// systems register their convars, host callbacks and natives here.
///////////////////////////////////////////////////////////////////////////////

#endif // NETWORKSYSTEM_H
