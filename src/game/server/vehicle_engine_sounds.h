//=============================================================================//
//
// Purpose: Engine and gear sounds of driveable vehicles: the looping half of
//          the SDK 2007 vehicle sound state machine, which TFO dropped
//
//=============================================================================//
#ifndef VEHICLE_ENGINE_SOUNDS_H
#define VEHICLE_ENGINE_SOUNDS_H

class ConVar;

// Drops all tracked vehicle loops when the server tears down a level so stale
// CBaseServerVehicle pointers never survive across map changes.
void VehicleSounds_OnLevelShutdown();

// g_debug_vehiclesound (server): above 0 prints every looping sound change and
// when each loop that waited for its intro starts.
inline ConVar* g_pVehicleSoundDebugConVar;


#endif // VEHICLE_ENGINE_SOUNDS_H
