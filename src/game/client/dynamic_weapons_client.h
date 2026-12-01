//=============================================================================//
// Purpose: Manifest class registration on the client: before CHLClient
//          publishes its classes at startup, and before each connect for the
//          classes a changed addon selection adds
//          (DynamicWeapons_PublishRosterToken).
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_CLIENT_H
#define DYNAMIC_WEAPONS_CLIENT_H

void DynamicWeapons_RegisterClient();

#endif // DYNAMIC_WEAPONS_CLIENT_H
