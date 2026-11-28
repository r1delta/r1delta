//=============================================================================//
//
// Purpose: Script access to the engine and gear sounds a driveable vehicle
//          plays: a per-vehicle log of loop starts and stops
//
//=============================================================================//
#ifndef VEHICLE_SOUND_LOG_H
#define VEHICLE_SOUND_LOG_H

// Called by vehicle_engine_sounds.cpp for the vehicle entity (not its server
// vehicle). pszIntro is null when the loop has no intro; the loop then starts
// at once, else flIntroLength seconds after the intro.
void VehicleSoundLog_OnLoopStart(const void* const pVehicle, const char* const pszLoop, const char* const pszIntro, const float flIntroLength);
void VehicleSoundLog_OnLoopStop(const void* const pVehicle, const char* const pszLoop, const char* const pszIntro);

// From vehicle_engine_sounds.cpp: the loop the vehicle entity plays for its
// sound state, or null.
const char* VehicleSounds_GetPlayingLoop(const void* const pVehicle);


#endif // VEHICLE_SOUND_LOG_H
