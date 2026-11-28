//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: A base class for the client-side representation of entities.
//
//			This class encompasses both entities that are created on the server
//			and networked to the client AND entities that are created on the
//			client.
//
// $NoKeywords: $
//===========================================================================//

#ifndef C_BASEENTITY_H
#define C_BASEENTITY_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "mathlib/vector.h"
#include "icliententity.h"
#include "iclientrenderable.h"
#include "tier1/utlvector.h"
#include "string_t.h"
#include <string.h>

class C_Team;
class IPhysicsObject;
class IClientVehicle;
class CPredictionCopy;
class C_BasePlayer;
struct studiohdr_t;
class CStudioHdr;
class CDamageModifier;
class IRecipientFilter;
class CUserCmd;
struct solid_t;
class ISave;
class IRestore;
class C_BaseAnimating;
class C_AI_BaseNPC;
struct EmitSound_t;
class C_RecipientFilter;
class CTakeDamageInfo;
class C_BaseCombatCharacter;
class CEntityMapData;
class ConVar;
class CDmgAccumulator;
class IHasAttributes;
class CNewParticleEffect;

struct CSoundParameters;

class C_BaseAnimatingOverlay;
class C_BaseCombatWeapon;
class C_RopeKeyframe;
class C_TitanSoul;
class C_Turret;
class ITraceFilter;
class IInterpolatedVar;
struct datamap_t;
struct ScriptClassDesc_t;
struct FireBulletsInfo_t;
struct RenderViewSetup;
struct RenderableInstance_t;

typedef unsigned int			AimEntsListHandle_t;

#define		INVALID_AIMENTS_LIST_HANDLE		(AimEntsListHandle_t)~0


enum CollideType_t
{
	ENTITY_SHOULD_NOT_COLLIDE = 0,
	ENTITY_SHOULD_COLLIDE,
	ENTITY_SHOULD_RESPOND
};

class VarMapEntry_t
{
	

public:
	unsigned short		type;
	unsigned short		m_bNeedsToInterpolate;	// Set to false when this var doesn't
												// need Interpolate() called on it anymore.
	void				*data;
	IInterpolatedVar	*watcher;
};

struct VarMapping_t
{
	VarMapping_t()
	{
		m_nInterpolatedEntries = 0;
	}

	CUtlVector< VarMapEntry_t >	m_Entries;
	int							m_nInterpolatedEntries;
	float						m_lastInterpolationTime;
};

																	



struct serialentity_t;


typedef void (C_BaseEntity::*BASEPTR)(void);
typedef void (C_BaseEntity::*ENTITYFUNCPTR)(C_BaseEntity *pOther );

// For entity creation on the client
typedef C_BaseEntity* (*DISPATCHFUNCTION)( void );


//-----------------------------------------------------------------------------
// Purpose: think contexts
//-----------------------------------------------------------------------------
struct thinkfunc_t
{
	BASEPTR		m_pfnThink;
	string_t	m_iszContext;
	int			m_nNextThinkTick;
	int			m_nLastThinkTick;
};




// Entity flags that only exist on the client.
#define ENTCLIENTFLAG_GETTINGSHADOWRENDERBOUNDS	0x0001		// Tells us if we're getting the real ent render bounds or the shadow render bounds.
#define ENTCLIENTFLAG_DONTUSEIK					0x0002		// Don't use IK on this entity even if its model has IK.
#define ENTCLIENTFLAG_ALWAYS_INTERPOLATE		0x0004		// Used by view models.

//-----------------------------------------------------------------------------
// Purpose: Base client side entity object
//-----------------------------------------------------------------------------
class C_BaseEntity : public IClientEntity, public IClientModelRenderable
{
public:
	C_BaseEntity() = delete;
	C_BaseEntity(const C_BaseEntity&) = delete;
	C_BaseEntity& operator=(const C_BaseEntity&) = delete;

	static constexpr size_t NativeSize = 0x1B20;
	static constexpr size_t NativeInterfacePrefixSize = 40;
	static constexpr size_t PrimaryVirtualCount = 208;

	virtual datamap_t* GetDataDescMap();
	virtual int YouForgotToImplementOrDeclareClientClass();
	virtual datamap_t* GetPredDescMap();
	virtual const datamap_t* GetPredDescMapConst() const;
	virtual ScriptClassDesc_t* GetScriptDesc();
	virtual void					FireBullets( const FireBulletsInfo_t &info );
	virtual bool					ShouldDrawWaterImpacts( void );
	virtual bool					HandleShotImpactingWater( const FireBulletsInfo_t &info, 
		const Vector &vecEnd, ITraceFilter *pTraceFilter, Vector *pVecTracerDest );
	virtual ITraceFilter*			GetBeamTraceFilter( void );
	virtual void DispatchTraceAttack(const CTakeDamageInfo& info, const Vector& direction, trace_t* trace);
	virtual void TraceAttack(const CTakeDamageInfo& info, const Vector& direction, trace_t* trace);
	virtual void MakeTracer(const Vector& tracerSource, const trace_t& trace, C_BaseEntity* hitEntity);
	virtual int						GetTracerAttachment( void );
	virtual C_BaseEntity* GetTracerEntity();
	virtual int						BloodColor();
	virtual const char*				GetTracerType();
	virtual void TakeDamage(const CTakeDamageInfo& info);
	virtual void					Spawn( void );
	virtual void					SpawnClientEntity( void );
	virtual void					Precache( void );
	virtual void					Activate();
	virtual void OnEntityEvent(int event, void* eventData);
	virtual void OnParseMapDataFinished();
	virtual bool KeyValueVector(const char* key, const Vector& value);
	virtual bool KeyValueInt(const char* key, int value);
	virtual bool KeyValueFloat(const char* key, float value);
	virtual bool					KeyValue( const char *szKeyName, const char *szValue );
	virtual bool					GetKeyValue( const char *szKeyName, char *szValue, int iMaxLen );
	virtual int GetSpawnCounter();
	virtual void OnEntityInitialized();
	virtual bool Entity_Init(int entityIndex, int serialNumber);
	virtual const C_BaseAnimating* GetBaseAnimatingConst() const;
	virtual C_BaseAnimating*		GetBaseAnimating();
	virtual C_BaseAnimatingOverlay* GetBaseAnimatingOverlay();
	virtual C_RopeKeyframe* GetRopeKeyframe();
	virtual void					SetClassname( const char *className );
	virtual float GetIKHeightOffset() const;
	virtual int Classify() const;
	virtual void					ReleaseEntity();
	virtual void CalcRenderOriginAndAngles(Vector& origin, QAngle& angles) const;
	virtual bool					IsEntityTransparent( void );
	virtual int DrawModel(const RenderViewSetup* view, int flags, const RenderableInstance_t& instance, bool renderThread);
	virtual bool					TestCollision( const Ray_t &ray, unsigned int fContentsMask, trace_t& tr );
	virtual bool					TestHitboxes( const Ray_t &ray, unsigned int fContentsMask, trace_t& tr );
	virtual C_BaseEntity* GetOwnerEntity() const;
	virtual C_BaseEntity* GetViewModelOwner() const;
	virtual float					GetAttackDamageScale( void );
	virtual void MoveFieldsIntoLerpingStruct(float time);
	virtual void PostDataUpdateThreaded();
	virtual void					SetDormant( bool bDormant );
	virtual unsigned long long GetEFlags() const;
	virtual void SetEFlags(unsigned int flags);
	virtual bool					ShouldSavePhysics();
	virtual void					OnSave();
	virtual void					OnRestore();
	virtual int						ObjectCaps( void );
	virtual int						Save( ISave &save );
	virtual int						Restore( IRestore &restore );
	virtual bool	CreateVPhysics();
	virtual bool ForceVPhysicsCollide(C_BaseEntity* other);
	virtual bool PhysicsIgnoreEntity(C_BaseEntity* other);
	virtual void	VPhysicsDestroyObject( void );
	virtual void					VPhysicsUpdate( IPhysicsObject *pPhysics );
	virtual void VPhysicsShadowUpdate(IPhysicsObject* physics);
	virtual int						VPhysicsGetObjectList( IPhysicsObject **pList, int listMax );
	virtual bool					VPhysicsIsFlesh( void );
	virtual void VPhysicsUpdateFromPrediction(const void* previousState);
	virtual bool SetupBones_MayUseFootIk();
	virtual const Vector&			GetPrevLocalOrigin() const;
	virtual const QAngle&			GetPrevLocalAngles() const;
	virtual const Vector& GetPrevAbsOrigin() const;
	virtual void Teleport(const Vector* position, const QAngle* angles, const Vector* velocity);
	virtual const Vector&			WorldAlignMins( ) const;
	virtual const Vector&			WorldAlignMaxs( ) const;
	virtual const Vector&			WorldSpaceCenter( ) const;
	virtual void					ComputeWorldSpaceSurroundingBox( Vector *pVecWorldMins, Vector *pVecWorldMaxs );
	virtual void GetVectors(Vector* forward, Vector* right, Vector* up) const;
	virtual int GetSolid() const;
	virtual int			 			GetSolidFlags( void ) const;
	virtual bool GetAttachment_IndexOrigin(int attachment, Vector& origin);
	virtual bool					GetAttachmentVelocity( int number, Vector &originVel, Quaternion &angleVel );
	virtual bool GetHitboxAttachmentVelocity(int hitbox, Vector& velocity, Quaternion& angularVelocity);
	virtual bool GetHitboxAttachment(int hitbox, Vector& origin, QAngle& angles);
	virtual void InvalidateAttachments();
	virtual C_Team					*GetTeam( void ) const;
	virtual int						GetTeamNumber( void ) const;
	virtual void					ChangeTeam( int iTeamNum );
	virtual bool					InSameTeam( const C_BaseEntity *pEntity ) const;
	virtual bool					InLocalTeam( void );
	virtual bool					IsValidIDTarget( void );
	virtual const char				*GetIDString( void );
	virtual void ModifyEmitSoundParams( EmitSound_t &params );
	virtual bool CastsShadows();
	virtual void UpdatePartitionListEntry();
	virtual bool InitializeAsClientEntity(const char* modelName, bool renderWithViewModels);
	virtual bool Simulate();
	virtual bool CanStandOn(C_BaseEntity* other) const;
	virtual IClientVehicle*			GetClientVehicle();
	virtual C_Turret* MyTurretPointer();
	virtual void					GetAimEntOrigin( IClientEntity *pAttachedTo, Vector *pAbsOrigin, QAngle *pAbsAngles );
	virtual const Vector&			GetOldOrigin();
	virtual bool					IsSelfAnimating();
	virtual int ComputeTranslucencyType();
	virtual bool ComputeSortPriority();
	virtual int GetCollideType();
	virtual void					UpdateVisibility();
	virtual bool ShouldSuppressForSplitScreenPlayer(int slot);
	virtual bool IsImmuneToPhaseShiftInvisibility(C_BasePlayer* player) const;
	virtual void OnLatchInterpolatedVariables();
	virtual CStudioHdr				*OnNewModel();
	virtual void					OnNewParticleEffect( const char *pszParticleName, CNewParticleEffect *pNewParticleEffect );
	virtual void OnParticleEffectDeleted(CNewParticleEffect* effect);
	virtual void ResetIK();
	virtual int InterpolateFieldsInternal(float time);
	virtual bool DidEntityTeleport();
	virtual bool					IsSubModel( void );
	virtual bool CreateLightEffects();
	virtual void					Clear( void );
	virtual int DrawBrushModel(const RenderViewSetup* view, int flags);
	virtual float					GetTextureAnimationStartTime();
	virtual void					TextureAnimationWrapped();
	virtual void					SetNextClientThink( float nextThinkTime );
	virtual void					SetHealth(int iHealth);
	virtual int						GetHealth() const;
	virtual int						GetMaxHealth() const;
	virtual C_TitanSoul* GetTitanSoul() const;
	virtual C_BaseCombatCharacter* TitanSoul_GetTitan() const;
	virtual void AddDecal(const Vector& rayStart, const Vector& rayEnd, const Vector& decalCenter, int hitbox, int decalIndex, bool doTrace, trace_t& trace, int* decalHandle, int maxLOD, const Vector* normal, const void* decalAxes);
	virtual bool					IsClientCreated( void ) const;
	virtual void					UpdateOnRemove( void );
	virtual void					SUB_Remove( void );
	virtual C_BasePlayer* GetPredictionOwner();
	virtual void InitPredictable(C_BasePlayer* owner);
	virtual void					SetPredictable( bool state );
	virtual void OnPostRestoreData();
	virtual bool					PredictionErrorShouldResetLatchedForAllPredictables( void );
	virtual bool PredictionIsPhysicallySimulated();
	virtual void FindNonWorldTimeEntities();
	virtual const char* DamageDecal(int damageType, int gameMaterial);
	virtual void DecalTrace(trace_t* trace, const char* decalName);
	virtual void DispatchImpactEffects(C_BaseEntity* hitEntity, const Vector& start, const Vector& end, short surfaceProp, int staticProp, int damageType, int impactEffectTable, C_BaseEntity* otherEntity, int flags);
	virtual bool					ShouldPredict( void );
	virtual void					Think( void );
	virtual bool PreRender(int flags);
	virtual const char* GetClassname() const;
	virtual const char* GetPlayerName() const;
	virtual bool			IsCurrentlyTouching( void ) const;
	virtual void			StartTouch( C_BaseEntity *pOther );
	virtual void			Touch( C_BaseEntity *pOther );
	virtual void			EndTouch( C_BaseEntity *pOther );
	virtual unsigned int	PhysicsSolidMaskForEntity( void ) const;
	virtual void ResolveFlyCollisionCustom(trace_t& trace, Vector& velocity);
	virtual void					PhysicsSimulate( void );
	virtual bool					IsAlive( void );
	virtual bool IsMoving();
	virtual bool ShouldRegenerateOriginFromCellBits() const;
	virtual bool					IsPlayer( void ) const;
	virtual bool IsTitan() const;
	virtual bool IsTitanSoul() const;
	virtual bool IsZipline() const;
	virtual bool IsBreakableGlass() const;
	virtual bool IsBaseCombatCharacter() const;
	virtual C_BaseCombatCharacter	*MyCombatCharacterPointer( void );
	virtual C_BasePlayer* MyPlayerPointer();
	virtual bool IsNPC() const;
	virtual bool IsSprite() const;
	virtual bool IsProp() const;
	virtual bool IsWeaponX() const;
	virtual bool					IsBaseCombatWeapon( void ) const;
	virtual C_BaseCombatWeapon* MyCombatWeaponPointer();
	virtual bool					IsBaseTrain( void ) const;
	virtual bool IsProjectile() const;
	virtual Vector			EyePosition( void );
	virtual QAngle EyeAngles() const;
	virtual QAngle LocalEyeAngles();
	virtual Vector		EarPosition( void );
	virtual bool ShouldCollideByVelocity(const Vector& velocity);
	virtual bool ShouldCollide(const C_BaseEntity* other, int collisionGroup, int contentsMask);
	virtual const Vector &GetViewOffset() const;
	virtual void		  SetViewOffset( const Vector& v );
	virtual void GetGroundVelocityToApply(Vector& velocity);
	virtual bool ShouldInterpolate();
	virtual void ExpandBoundsForMovement(Vector* mins, Vector* maxs, const Vector* previousOrigin, const Vector* nextOrigin);
	virtual bool IsCloaked() const;
	virtual const char* GetTitleForUI() const;
	virtual const char* GetShortTitleForUI() const;
	virtual bool DoesInheritParentCloak() const;
	virtual bool					OnPredictedEntityRemove( bool isbeingremoved, C_BaseEntity *predicted );
	virtual void OnPositionChanged();
	virtual bool IsAimAssistTarget() const;
	virtual bool IsIgnoredByAimAssist() const;
	virtual bool					AddRagdollToFadeQueue( void );
	virtual int						GetStudioBody( void );
	virtual void PerformCustomPhysics( Vector *pNewPosition, Vector *pNewVelocity, QAngle *pNewAngles, QAngle *pNewAngVelocity );
	virtual bool CollisionExplodesMissiles();

	bool IsAliveForTargeting() const;
	C_BasePlayer* GetBossPlayer() const;

	static int RestoreData(C_BaseEntity* entity, uintp unused, int slot, int type);
	int& GetFlags() { return *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x1EC); }
	uint8& GetMoveType() { return *reinterpret_cast<uint8*>(reinterpret_cast<byte*>(this) + 0x252); }
	void*& GetScriptInstance() { return *reinterpret_cast<void**>(reinterpret_cast<byte*>(this) + 0x58); }
	uint32 GetMoveParentHandle() const { return *reinterpret_cast<const uint32*>(reinterpret_cast<const byte*>(this) + 0x234); }
	// [INFERENCE] Semantic name for the native visibility byte used by rope anchors.
	uint8 GetVisibilityFlags() const { return *reinterpret_cast<const uint8*>(reinterpret_cast<const byte*>(this) + 0x1CC); }

	static C_BaseEntity *Instance( IClientEntity *ent );
	static bool IsServer( void );
	static bool IsClient( void );
	static char const *GetDLLType( void );
	Vector EyePosition( void ) const;
	Vector EarPosition( void ) const;

protected:
	~C_BaseEntity() override;

private:
	byte m_NativeEntityState[NativeSize - NativeInterfacePrefixSize];
};
static_assert(sizeof(IClientEntity) + sizeof(IClientModelRenderable) == C_BaseEntity::NativeInterfacePrefixSize);
static_assert(sizeof(C_BaseEntity) == C_BaseEntity::NativeSize);



inline bool FClassnameIs( C_BaseEntity *pEntity, const char *szClassname )
{ 
	Assert( pEntity );
	if ( pEntity == NULL )
		return false;

	return !strcmp( pEntity->GetClassname(), szClassname ) ? true : false; 
}

inline C_BaseEntity	*C_BaseEntity::Instance( IClientEntity *ent )
{
	return ent ? ent->GetBaseEntity() : NULL;
}

// For debugging shared code
inline bool	C_BaseEntity::IsServer( void )
{
	return false;
}

inline bool	C_BaseEntity::IsClient( void )
{
	return true;
}

inline const char *C_BaseEntity::GetDLLType( void )
{
	return "client";
}
//-----------------------------------------------------------------------------
// Methods to cast away const
//-----------------------------------------------------------------------------
inline Vector C_BaseEntity::EyePosition( void ) const
{
	return const_cast<C_BaseEntity*>(this)->EyePosition();
}

inline Vector	C_BaseEntity::EarPosition( void ) const			// position of ears
{
	return const_cast<C_BaseEntity*>(this)->EarPosition();
}


#endif // C_BASEENTITY_H
