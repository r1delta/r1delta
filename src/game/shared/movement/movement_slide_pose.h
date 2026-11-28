//=============================================================================//
//
// Purpose: Runtime third-person pilot slide body pose retargeting for client
//          and server. Retargets models/anim/pilot_slide_source.mdl onto stock
//          TFO pilot skeletons by bone name at the pre-gesture pose boundary so
//          upper-body weapon gestures compose naturally on top.
//
//=============================================================================//
#ifndef MOVEMENT_SLIDE_POSE_H
#define MOVEMENT_SLIDE_POSE_H
#include "tier0/platform.h"
#include "game/shared/movement/movement_types.h"

// Updates or clears a player's third-person slide pose state.
// Session 0 clears any active slide pose record for the entity.
bool MovementSlidePose_SetActivity(MovementDomain_t domain, uintp player, int nSession, bool bActive);

// Clears all slide pose records for the given domain (disconnect / level change).
void MovementSlidePose_Reset(MovementDomain_t domain);

// Clears slide pose records belonging to one movement session.
void MovementSlidePose_ResetSession(MovementDomain_t domain, uint32 nSession);

#endif // MOVEMENT_SLIDE_POSE_H
