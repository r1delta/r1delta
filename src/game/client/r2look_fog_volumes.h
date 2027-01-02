//=============================================================================//
//
// Purpose: Client-side per-region fog volume controller for converted Apex maps.
//
//=============================================================================//
#ifndef GAME_CLIENT_R2LOOK_FOG_VOLUMES_H
#define GAME_CLIENT_R2LOOK_FOG_VOLUMES_H

// Resets cached per-map fog volume presets and active blend state.
void R2LookFogVolumes_OnLevelChanged(const char* pszMapName, bool bConverted);

#endif // GAME_CLIENT_R2LOOK_FOG_VOLUMES_H
