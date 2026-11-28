//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Base combat character with no AI
//
// $NoKeywords: $
//=============================================================================//

#ifndef BASECOMBATCHARACTER_H
#define BASECOMBATCHARACTER_H

#include <limits.h>

#ifdef _WIN32
#pragma once
#endif

#ifdef INVASION_DLL
#include "tf_shareddefs.h"

#define POWERUP_THINK_CONTEXT	"PowerupThink"
#endif

#include "baseflex.h"
#include "game/shared/weapon_proficiency.h"
struct Relationship_t;
struct vphysics_objectstress_t;
enum Hull_t : int;
enum Activity : int;
enum Class_T : int;

class CNavArea;
class CScriptedTarget;

// -------------------------------------
//  Capability Bits
// -------------------------------------

enum Capability_t 
{
	bits_CAP_MOVE_GROUND			= 0x00000001, // walk/run
	bits_CAP_MOVE_JUMP				= 0x00000002, // jump/leap
	bits_CAP_MOVE_FLY				= 0x00000004, // can fly, move all around
	bits_CAP_MOVE_CLIMB				= 0x00000008, // climb ladders
	bits_CAP_MOVE_SWIM				= 0x00000010, // navigate in water			// UNDONE - not yet implemented
	bits_CAP_MOVE_CRAWL				= 0x00000020, // crawl						// UNDONE - not yet implemented
	bits_CAP_MOVE_SHOOT				= 0x00000040, // tries to shoot weapon while moving
	bits_CAP_SKIP_NAV_GROUND_CHECK	= 0x00000080, // optimization - skips ground tests while computing navigation
	bits_CAP_USE					= 0x00000100, // open doors/push buttons/pull levers
	//bits_CAP_HEAR					= 0x00000200, // can hear forced sounds
	bits_CAP_AUTO_DOORS				= 0x00000400, // can trigger auto doors
	bits_CAP_OPEN_DOORS				= 0x00000800, // can open manual doors
	bits_CAP_TURN_HEAD				= 0x00001000, // can turn head, always bone controller 0
	bits_CAP_WEAPON_RANGE_ATTACK1	= 0x00002000, // can do a weapon range attack 1
	bits_CAP_WEAPON_RANGE_ATTACK2	= 0x00004000, // can do a weapon range attack 2
	bits_CAP_WEAPON_MELEE_ATTACK1	= 0x00008000, // can do a weapon melee attack 1
	bits_CAP_WEAPON_MELEE_ATTACK2	= 0x00010000, // can do a weapon melee attack 2
	bits_CAP_INNATE_RANGE_ATTACK1	= 0x00020000, // can do a innate range attack 1
	bits_CAP_INNATE_RANGE_ATTACK2	= 0x00040000, // can do a innate range attack 1
	bits_CAP_INNATE_MELEE_ATTACK1	= 0x00080000, // can do a innate melee attack 1
	bits_CAP_INNATE_MELEE_ATTACK2	= 0x00100000, // can do a innate melee attack 1
	bits_CAP_USE_WEAPONS			= 0x00200000, // can use weapons (non-innate attacks)
	//bits_CAP_STRAFE					= 0x00400000, // strafe ( walk/run sideways)
	bits_CAP_ANIMATEDFACE			= 0x00800000, // has animated eyes/face
	bits_CAP_USE_SHOT_REGULATOR		= 0x01000000, // Uses the shot regulator for range attack1
	bits_CAP_FRIENDLY_DMG_IMMUNE	= 0x02000000, // don't take damage from npc's that are D_LI
	bits_CAP_SQUAD					= 0x04000000, // can form squads
	bits_CAP_DUCK					= 0x08000000, // cover and reload ducking
	bits_CAP_NO_HIT_PLAYER			= 0x10000000, // don't hit players
	bits_CAP_AIM_GUN				= 0x20000000, // Use arms to aim gun, not just body
	bits_CAP_NO_HIT_SQUADMATES		= 0x40000000, // none
	bits_CAP_SIMPLE_RADIUS_DAMAGE	= 0x80000000, // Do not use robust radius damage model on this character.
};

#define bits_CAP_DOORS_GROUP    (bits_CAP_AUTO_DOORS | bits_CAP_OPEN_DOORS)
#define bits_CAP_RANGE_ATTACK_GROUP	(bits_CAP_WEAPON_RANGE_ATTACK1 | bits_CAP_WEAPON_RANGE_ATTACK2)
#define bits_CAP_MELEE_ATTACK_GROUP	(bits_CAP_WEAPON_MELEE_ATTACK1 | bits_CAP_WEAPON_MELEE_ATTACK2)


class CBaseCombatWeapon;

#define BCC_DEFAULT_LOOK_TOWARDS_TOLERANCE 0.9f

enum Disposition_t : int
{
	D_ER,		// Undefined - error
	D_HT,		// Hate
	D_FR,		// Fear
	D_LI,		// Like
	D_NU		// Neutral
};

const int DEF_RELATIONSHIP_PRIORITY = INT_MIN;


//-----------------------------------------------------------------------------
// Purpose: This should contain all of the combat entry points / functionality 
// that are common between NPCs and players
//-----------------------------------------------------------------------------
struct fogparams_t;
struct impactdamagetable_t;
struct WeaponInventory;

class CBaseCombatCharacter : public CBaseFlex
{
	DECLARE_CLASS( CBaseCombatCharacter, CBaseFlex );
public:
	DECLARE_DATADESC();
	enum LineOfSightCheckType : int { IGNORE_NOTHING, IGNORE_ACTORS };

	// Do not call HandleInteraction directly, use DispatchInteraction
	bool				DispatchInteraction( int interactionType, void *data, CBaseCombatCharacter* sourceEnt )	{ return ( interactionType > 0 ) ? HandleInteraction( interactionType, data, sourceEnt ) : false; }
	void ClearActiveWeapon() { SetActiveWeapon( NULL ); }

	// Physical slot order is target-authoritative. Suffixed overload names avoid
	// MSVC overload-group reordering; provenance is in the per-slot evidence.
	virtual const impactdamagetable_t& GetPhysicsImpactDamageTable(); // 279
	virtual bool FInViewCone_Vector(const Vector& spot); // 280
	virtual bool FInViewCone_Entity(CBaseEntity* entity); // 281
	virtual bool FInAimCone_Vector(const Vector& spot); // 282
	virtual bool FInAimCone_Entity(CBaseEntity* entity); // 283
	virtual bool ShouldShootMissTarget(CBaseCombatCharacter* attacker); // 284
	virtual CBaseEntity* FindMissTarget(); // 285
	virtual bool HandleInteraction(int interactionType, void* data, CBaseCombatCharacter* source); // 286
	virtual QAngle BodyAngles(); // 287
	virtual Vector BodyDirection2D(); // 288
	virtual Vector BodyDirection3D(); // 289
	virtual Vector HeadDirection2D(); // 290
	virtual Vector HeadDirection3D(); // 291
	virtual Vector EyeDirection2D(); // 292
	virtual Vector EyeDirection3D(); // 293
	// -----------------------
	// Fog
	// -----------------------
	///< return true if given distance is too far to see through the fog
	virtual bool IsHiddenByFog_Range(float range) const; // 294
	///< return true if given target cant be seen because of fog
	virtual bool IsHiddenByFog_Entity(CBaseEntity* target) const; // 295
	///< return true if given target cant be seen because of fog
	virtual bool IsHiddenByFog_Vector(const Vector& target) const; // 296
	///< return 0-1 ratio where zero is not obscured, and 1 is completely obscured
	virtual float GetFogObscuredRatio_Range(float range) const; // 297
	///< return 0-1 ratio where zero is not obscured, and 1 is completely obscured
	virtual float GetFogObscuredRatio_Entity(CBaseEntity* target) const; // 298
	///< return 0-1 ratio where zero is not obscured, and 1 is completely obscured
	virtual float GetFogObscuredRatio_Vector(const Vector& target) const; // 299
	virtual bool GetFogParams(fogparams_t* fog) const; // 300
	// return true if our view direction is pointing at the given target, within the cosine of the angular tolerance. LINE OF SIGHT IS NOT CHECKED.
	virtual bool IsLookingTowards_Vector(const Vector& target, float cosineTolerance) const; // 301
	// return true if our view direction is pointing at the given target, within the cosine of the angular tolerance. LINE OF SIGHT IS NOT CHECKED.
	virtual bool IsLookingTowards_Entity(const CBaseEntity* target, float cosineTolerance) const; // 302
	// Calls IsLookingTowards with the current field of view.
	virtual bool IsInFieldOfView_Vector(const Vector& position) const; // 303
	// Calls IsLookingTowards with the current field of view.
	virtual bool IsInFieldOfView_Entity(CBaseEntity* entity) const; // 304
	// strictly LOS check with no other considerations
	virtual bool IsLineOfSightClear_Vector(const Vector& position, LineOfSightCheckType checkType, CBaseEntity* entityToIgnore) const; // 305
	// strictly LOS check with no other considerations
	virtual bool IsLineOfSightClear_Entity(CBaseEntity* entity, LineOfSightCheckType checkType) const; // 306
	virtual Activity NPC_TranslateActivity(Activity activity); // 307
	virtual Activity Weapon_TranslateActivity(Activity activity, bool* required); // 308
	virtual void Weapon_FrameUpdate(); // 309
	virtual void Weapon_HandleAnimEvent(animevent_t* event); // 310
	virtual int Weapon_GetSlot(CBaseCombatWeapon* weapon); // 311
	virtual int Weapon_GetSlotByClassname(const char* classname); // 312 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual void Weapon_DisableWithSlowHolster_Script(); // 313
	virtual void Weapon_EnableWithSlowDeploy_Script(); // 314
	virtual void Weapon_Disable_Script(); // 315
	virtual void Weapon_Enable_Script(); // 316
	// True is allowed to use this class of weapon
	virtual bool Weapon_CanUse(CBaseCombatWeapon* weapon); // 317
	// Adds weapon to player
	virtual void Weapon_Equip(WeaponInventory* inventory, CBaseCombatWeapon* weapon, bool force); // 318
	virtual void Weapon_Remove(WeaponInventory* inventory, CBaseCombatWeapon* weapon); // 319 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual void Weapon_Drop(CBaseCombatWeapon* weapon, const Vector* target, const Vector* velocity, const Vector* angularVelocity, const Vector* origin); // 320
	virtual void Weapon_DropFromAnimation(CBaseCombatWeapon* weapon); // 321 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual bool Weapon_Detach(CBaseCombatWeapon* weapon); // 322
	// Switch to given weapon if has ammo (false if failed)
	virtual bool Weapon_Switch(CBaseCombatWeapon* weapon); // 323
	virtual bool Weapon_CanSwitchTo(CBaseCombatWeapon* weapon, bool ignoreAmmo); // 324
	virtual bool Weapon_IsUsingOffhand(); // 325
	// gun position at current position/orientation
	virtual Vector Weapon_ShootPosition(); // 326
	virtual const char* GetWeaponClass() const; // 327
	virtual void SetActiveWeapon(CBaseCombatWeapon* weapon); // 328
	virtual void OnChangeActiveWeapon(CBaseCombatWeapon* oldWeapon, CBaseCombatWeapon* newWeapon); // 329
	virtual CBaseCombatWeapon* GetActiveWeapon() const; // 330
	virtual float GetAttackSpread(CBaseCombatWeapon* weapon, CBaseEntity* target); // 331
	virtual float GetSpreadBias(CBaseCombatWeapon* weapon, CBaseEntity* target); // 332
	virtual void DoMuzzleFlash(); // 333
	virtual bool AddPlayerItem(CBaseCombatWeapon* weapon); // 334
	virtual bool RemovePlayerItem(CBaseCombatWeapon* weapon); // 335
	virtual void PrintInventory() const; // 336
	virtual bool CanBecomeServerRagdoll(); // 337
	// Override these to control how your character takes damage in different states
	virtual int OnTakeDamage_Alive(const CTakeDamageInfo& info); // 338
	virtual int OnTakeDamage_Dying(const CTakeDamageInfo& info); // 339
	virtual int OnTakeDamage_Dead(const CTakeDamageInfo& info); // 340
	virtual void OnFriendDamaged(CBaseCombatCharacter* squadmate, CBaseEntity* attacker); // 341
	virtual void NotifyFriendsOfDamage(CBaseEntity* attacker); // 342
	virtual void OnPlayerKilledOther(CBaseEntity* victim, const CTakeDamageInfo& info); // 343
	virtual Vector CalcDeathForceVector(const CTakeDamageInfo& info); // 344
	virtual Activity GetDeathActivity(); // 345
	virtual bool IsRunning(); // 346 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual bool IsCrouching(); // 347 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual bool CorpseGib(const CTakeDamageInfo& info); // 348
	// Called instead of GibNPC() when gibs are disabled
	virtual void CorpseFade(); // 349
	virtual bool HasHumanGibs(); // 350
	virtual bool HasAlienGibs(); // 351
	virtual bool ShouldGib(const CTakeDamageInfo& info); // 352
	virtual bool ShouldDropActiveWeaponWhenKilled(); // 353
	virtual void OnKilledNPC(CBaseCombatCharacter* killed); // 354
	// Exactly one of these happens immediately after killed (gibbed may happen later when the corpse gibs)
	// Character gibbed or faded out (violence controls) (only fired once)
	// returns true if gibs were spawned
	virtual bool Event_Gibbed(const CTakeDamageInfo& info); // 355
	// Character entered the dying state without being gibbed (only fired once)
	virtual void Event_Dying(); // 356
	virtual bool ShouldBecomeRagdoll(const Vector& force); // 357 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual void FixupBurningServerRagdoll(CBaseEntity* ragdoll); // 358
	virtual void SetRagdollEntity(CBaseEntity* ragdoll); // 359 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual bool BecomeRagdollBoogie(CBaseEntity* killer, const Vector& force, float duration, int flags); // 360
	virtual CBaseEntity* CheckTraceHullAttack_Points(const Vector& start, const Vector& end, const Vector& mins, const Vector& maxs, float damage, int damageType, float forceScale, bool damageAnyNPC); // 361
	virtual CBaseEntity* CheckTraceHullAttack_Distance(float distance, const Vector& mins, const Vector& maxs, float damage, int damageType, float forceScale, bool damageAnyNPC); // 362
	virtual Disposition_t IRelationType(CBaseEntity* target); // 363
	virtual int IRelationPriority(CBaseEntity* target); // 364
	// Vehicle queries
	virtual bool IsInAVehicle() const; // 365
	virtual IServerVehicle* GetVehicle(); // 366
	virtual CBaseEntity* GetVehicleEntity(); // 367
	virtual bool ExitVehicle(); // 368
	virtual void AddEntityRelationship(CBaseEntity* entity, Disposition_t disposition, int priority); // 369
	virtual bool RemoveEntityRelationship(CBaseEntity* entity); // 370
	virtual void AddClassRelationship(Class_T classification, Disposition_t disposition, int priority); // 371
	virtual void AddFactionRelationship(int faction, Disposition_t disposition, int priority); // 372 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual void ChangeFaction(int faction); // 373 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual float GetHullWidth() const; // 374
	virtual float GetHullHeight() const; // 375
	// [INFERENCE] Behavioral callable subset for an argument-insensitive no-op.
	// Original explicit arguments and return type are erased/unrecoverable;
	// void discards incidental return bits. This is not an original-signature claim.
	virtual void UpdateWeaponPoseParameterValues(); // 376
	virtual void NetworkStateChanged_m_selectedOffhand_Field(void* changedField); // 377
	virtual void NetworkStateChanged_m_selectedOffhand(); // 378
	virtual void NetworkStateChanged_m_selectedOffhandPendingHybridAttack_Field(void* changedField); // 379
	virtual void NetworkStateChanged_m_selectedOffhandPendingHybridAttack(); // 380
	virtual void NetworkStateChanged_m_offhandDisabled_Field(void* changedField); // 381
	virtual void NetworkStateChanged_m_offhandDisabled(); // 382
	virtual void NetworkStateChanged_m_titanSoul_Field(void* changedField); // 383
	virtual void NetworkStateChanged_m_titanSoul(); // 384
	virtual void PlayerMelee_ExecutionStartAttacker(float expectedEndTime); // 385
	virtual void PlayerMelee_ExecutionStartTarget(CBaseEntity* attacker); // 386
	virtual void PlayerMelee_ExecutionEndAttacker(); // 387
	virtual void PlayerMelee_ExecutionEndTarget(); // 388
	virtual void Event_MeleeKilled(); // 389 [INFERENCE] Semantic name; native behavior/ABI recorded in evidence.
	virtual void Event_LeechStart(); // 390
	virtual void Event_LeechEnd(); // 391
public:

public:
	void				CauseDeath( const CTakeDamageInfo &info );
	static void			ResetVisibilityCache( CBaseCombatCharacter *pBCC = NULL );
	// -----------------------
	// Vision
	// -----------------------
	enum FieldOfViewCheckType { USE_FOV, DISREGARD_FOV };
	// Visible starts with line of sight, and adds all the extra game checks like fog, smoke, camo...
	bool IsAbleToSee( const CBaseEntity *entity, FieldOfViewCheckType checkFOV );
	bool IsAbleToSee( CBaseCombatCharacter *pBCC, FieldOfViewCheckType checkFOV );
	int					GiveAmmo( int iCount, const char *szName, bool bSuppressSound = false );
	void				RemoveAllAmmo( );
	int					GetAmmoCount( char *szName ) const;
	// -----------------------
	// Weapons
	// -----------------------
	CBaseCombatWeapon*	Weapon_Create( const char *pWeaponName );
	void				Weapon_SetActivity( Activity newActivity, float duration );
	CBaseCombatWeapon*	Weapon_OwnsThisType( const char *pszWeapon, int iSubType = 0 ) const;
	bool				Weapon_IsOnGround( CBaseCombatWeapon *pWeapon );
	CBaseEntity*		Weapon_FindUsable( const Vector &range );
	CBaseCombatWeapon	*Weapon_GetWpnForAmmo( int iAmmoIndex );
	// For weapon strip
	void				Weapon_DropAll( bool bDisallowWeaponPickup = false );
		// utility function to calc damage force
	Vector					CalcDamageForceVector( const CTakeDamageInfo &info );
	float GetDamageAccumulator();
	int	  GetDamageCount( void );
	// Killed a character
	void InputKilledNPC( inputdata_t &inputdata );
	CBaseEntity				*FindHealthItem( const Vector &vecPosition, const Vector &range );
	float					CalculatePhysicsStressDamage( vphysics_objectstress_t *pStressOut, IPhysicsObject *pPhysics );
	void					ApplyStressDamage( IPhysicsObject *pPhysics, bool bRequireLargeObject );
	void SetImpactEnergyScale( float fScale );

protected:
	Relationship_t			*FindEntityRelationship( CBaseEntity *pTarget );

public:
	// Blood color (see BLOOD_COLOR_* macros in baseentity.h)
	void SetBloodColor( int nBloodColor );
	int					WeaponCount() const;
	CBaseCombatWeapon*	GetWeapon( int i ) const;
	bool				RemoveWeapon( CBaseCombatWeapon *pWeapon );
	WeaponProficiency_t GetCurrentWeaponProficiency();
	void				SetCurrentWeaponProficiency( WeaponProficiency_t iProficiency );
	// Interactions
	static void			InitInteractionSystem();
	// Relationships
	static void			AllocateDefaultRelationships( );
	static void			SetDefaultRelationship( Class_T nClass, Class_T nClassTarget,  Disposition_t nDisposition, int nPriority );
	Disposition_t		GetDefaultRelationshipDisposition( Class_T nClassTarget );
	// Nav hull type
	Hull_t	GetHullType() const;
	void	SetHullType( Hull_t hullType );
	// FIXME: The following 3 methods are backdoor hack methods
	// This is a sort of hack back-door only used by physgun!
	void SetAmmoCount( int iCount, int iAmmoIndex );
	// I can't use my current weapon anymore. Switch me to the next best weapon.
	bool SwitchToNextBestWeapon(CBaseCombatWeapon *pCurrent);
	// This is a hack to copy the relationship strings used by monstermaker
	void SetRelationshipString( string_t theString );
	float				GetNextAttack() const;
	void				SetNextAttack( float flWait );
	// Pickup prevention
	bool				IsAllowedToPickupWeapons( void );
	void				SetPreventWeaponPickup( bool bPrevent );
	HSCRIPT ScriptGetLastKnownArea( void ) const;

#ifdef GLOWS_ENABLE
	// Glows
	void				AddGlowEffect( void );
	void				RemoveGlowEffect( void );
	bool				IsGlowEffectActive( void );
#endif

#ifdef INVASION_DLL
public:
	bool				HasPowerup( int iPowerup );
	void				SetPowerup( int iPowerup, bool bState, float flTime = 0, float flAmount = 0, CBaseEntity *pAttacker = NULL, CDamageModifier *pDamageModifier = NULL );
	void				PowerupThink( void );

public:
#endif

public:
	// returns the last body region that took damage
	int	LastHitGroup() const;

protected:
	void SetLastHitGroup( int nHitGroup );

public:

#ifdef GLOWS_ENABLE
protected:
#endif

private:
	void				UpdateGlowEffect( void );
	void				DestroyGlowEffect( void );

protected:

public:
	static int					GetInteractionID();

protected:
	// Visibility-related stuff
	bool ComputeLOS( const Vector &vecEyePosition, const Vector &vecTarget ) const;

private:
	// For weapon strip
	void ThrowDirForWeaponStrip( CBaseCombatWeapon *pWeapon, const Vector &vecForward, Vector *pVecThrowDir );
	void DropWeaponForWeaponStrip( CBaseCombatWeapon *pWeapon, const Vector &vecForward, const QAngle &vecAngles, float flDiameter );
	static int					m_lastInteraction;
	static Relationship_t**		m_DefaultRelationship;

protected:
	// we do this because MAX_TEAMS is 32, which is wasteful for most games
	enum { MAX_DAMAGE_TEAMS = 4 };
	struct DamageHistory;
protected:
	~CBaseCombatCharacter() override;
};



#endif // BASECOMBATCHARACTER_H
