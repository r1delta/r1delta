//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Defines the client-side representation of CBaseCombatCharacter.
//
// $NoKeywords: $
//=============================================================================//

#ifndef C_BASECOMBATCHARACTER_H
#define C_BASECOMBATCHARACTER_H

#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "c_baseflex.h"

class C_BaseCombatWeapon;
class C_WeaponCombatShield;

#define BCC_DEFAULT_LOOK_TOWARDS_TOLERANCE 0.9f

class C_BaseCombatCharacter : public C_BaseFlex
{
public:
	C_BaseCombatCharacter() = delete;
	C_BaseCombatCharacter(const C_BaseCombatCharacter&) = delete;
	C_BaseCombatCharacter& operator=(const C_BaseCombatCharacter&) = delete;

	static constexpr size_t PrimaryVirtualCount = 282;

	virtual const C_BaseCombatCharacter* MyCombatCharacterPointer() const; // 254

	// -----------------------
	// Vision
	// -----------------------

	virtual bool IsLookingTowardsVector( const Vector &target, float cosTolerance = BCC_DEFAULT_LOOK_TOWARDS_TOLERANCE ) const;	// return true if our view direction is pointing at the given target, within the cosine of the angular tolerance. LINE OF SIGHT IS NOT CHECKED.
	virtual bool IsLookingTowardsEntity( const C_BaseEntity *target, float cosTolerance = BCC_DEFAULT_LOOK_TOWARDS_TOLERANCE ) const;	// return true if our view direction is pointing at the given target, within the cosine of the angular tolerance. LINE OF SIGHT IS NOT CHECKED.

	virtual bool IsInFieldOfViewVector( const Vector &pos ) const;
	virtual bool IsInFieldOfViewEntity( C_BaseEntity *entity ) const;	// Calls IsLookingAt with the current field of view.

	enum LineOfSightCheckType
	{
		IGNORE_NOTHING,
		IGNORE_ACTORS
	};
	virtual bool IsLineOfSightClearVector( const Vector &pos, LineOfSightCheckType checkType = IGNORE_NOTHING, C_BaseEntity *entityToIgnore = NULL ) const;
	virtual bool IsLineOfSightClearEntity( C_BaseEntity *entity, LineOfSightCheckType checkType = IGNORE_NOTHING ) const;// strictly LOS check with no other considerations


	// -----------------------
	// Ammo
	// -----------------------
	virtual int Weapon_GetSlot(C_BaseCombatWeapon* weapon); // 261
	virtual int Weapon_GetSlotByClassname(const char* classname); // 262
	virtual void Weapon_DisableWithSlowHolster_Script(); // 263
	virtual void Weapon_EnableWithSlowDeploy_Script(); // 264
	virtual void Weapon_Disable_Script(); // 265
	virtual void Weapon_Enable_Script(); // 266
	virtual bool Weapon_Switch(C_BaseCombatWeapon* weapon); // 267
	virtual bool Weapon_CanSwitchTo(C_BaseCombatWeapon* weapon, bool checkAmmo); // 268
	virtual bool Weapon_IsUsingOffhand(); // 269
	virtual bool Weapon_HasMatchingClass(C_BaseCombatWeapon* weapon); // 270
	virtual const char* GetWeaponClass() const; // 271
	virtual void OnChangeActiveWeapon(C_BaseCombatWeapon* oldWeapon, C_BaseCombatWeapon* newWeapon); // 272

	virtual C_BaseCombatWeapon	*GetActiveWeapon( void ) const;
	virtual float GetHullWidth() const; // 274
	virtual float GetHullHeight() const; // 275
	virtual IClientVehicle* GetVehicle(); // 276
	virtual void PlayerMelee_ExecutionStartAttacker(float expectedEndTime); // 277
	virtual void PlayerMelee_ExecutionStartTarget(C_BaseEntity* attacker); // 278
	virtual void PlayerMelee_ExecutionEndAttacker(); // 279
	virtual void PlayerMelee_ExecutionEndTarget(); // 280
	virtual void PrintInventory() const; // 281

protected:
	~C_BaseCombatCharacter() override;
};

inline C_BaseCombatCharacter *ToBaseCombatCharacter( C_BaseEntity *pEntity )
{
	if ( !pEntity || !pEntity->IsBaseCombatCharacter() )
		return NULL;

#if _DEBUG
	return dynamic_cast<C_BaseCombatCharacter *>( pEntity );
#else
	return static_cast<C_BaseCombatCharacter *>( pEntity );
#endif
}


#endif // C_BASECOMBATCHARACTER_H
