//===========================================================================//
//
// Purpose: Floating damage numbers (delta_damage_numbers) and the client
//          script native AddDamageNumber.
//
//===========================================================================//
#ifndef DAMAGENUMBERS_H
#define DAMAGENUMBERS_H


// Preserve expiration/capacity checks before script argument decoding without
// exposing the renderer's queue or clock.
bool DamageNumbers_PrepareHit(double& flNow);
void DamageNumbers_Add(float flDamage, const float* pvecPos,
	bool bCritical, bool bKillShot, int nSourceID, double flNow);


#endif // DAMAGENUMBERS_H
