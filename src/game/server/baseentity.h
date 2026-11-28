//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef BASEENTITY_H
#define BASEENTITY_H
#ifdef _WIN32
#pragma once
#endif

#define TEAMNUM_NUM_BITS	6

#include "tier0/platform.h"
#include "mathlib/vector.h"
#include "iserverentity.h"
#include "edict.h"
#include "tier1/iconvar.h"
#include "const.h"
#include "game/shared/shareddefs.h"
#include "game/shared/ehandle.h"
#include "mathlib/mathlib.h"
#include "tier0/basetypes.h"
#include "SoundEmitterSystem/isoundemittersystembase.h"
#include "tier0/dbg.h"
#include <float.h>
#include "networkvar.h"
#include "datamap.h"
FORWARD_DECLARE_HANDLE(HSCRIPT);
struct ScriptVariant_t;

class CCollisionProperty;
class CServerNetworkProperty;
class CBaseEntityOutput;
class IRecipientFilter;
struct StepSimulationData;
struct groundlink_t;
struct touchlink_t;
struct model_t;
struct inputdata_t;
class CGameTrace;
typedef CGameTrace trace_t;
class Vector;
class QAngle;
class CGameTrace;
struct Ray_t;
struct datamap_t;
struct ScriptClassDesc_t;
class ServerClass;
struct CCheckTransmitInfo;
struct ServerVariant_t;
struct FireBulletsInfo_t;
struct gamevcollisionevent_t;
struct notify_system_event_params_t;
class ISave;
class IRestore;
class IEntitySaveUtils;
class IPhysicsObject;
class ITraceFilter;
class CTraceFilterSimpleList;
class CBaseAnimating;
class CBaseAnimatingOverlay;
class CBaseCombatCharacter;
class CBaseCombatWeapon;
class CBasePlayer;
class CAI_BaseNPC;
class CRopeKeyframe;
class CSkyCamera;
class CTurret;
class CTitanSoul;
class INextBot;
class IServerVehicle;
class CTakeDamageInfo;
class AI_CriteriaSet;

class CDamageModifier;
class CDmgAccumulator;

struct CSoundParameters;

class AI_CriteriaSet;
class IResponseSystem;
class IEntitySaveUtils;
class CRecipientFilter;
class CStudioHdr;

template<typename T, typename U>
struct IsSame
{
    static const bool Value = false;
};

template<typename T>
struct IsSame<T, T>
{
    static const bool Value = true;
};


// Matching the high level concept is significantly better than other criteria
// FIXME:  Could do this in the script file by making it required and bumping up weighting there instead...
#define CONCEPT_WEIGHT 5.0f



// saverestore.h declarations
class CSaveRestoreData;
struct typedescription_t;
class ISave;
class IRestore;
class CBaseEntity;
class CEntityMapData;
class CBaseCombatWeapon;
class IPhysicsObject;
class IPhysicsShadowController;
class CBaseCombatCharacter;
class CTeam;
class Vector;
struct gamevcollisionevent_t;
class CBaseAnimating;
class CBasePlayer;
class IServerVehicle;
struct solid_t;
struct notify_system_event_params_t;
class CAI_BaseNPC;
class CAI_Senses;
class CSquadNPC;
class variant_t;
class CEventAction;
typedef struct KeyValueData_s KeyValueData;
class CUserCmd;
class CSkyCamera;
class CEntityMapData;
class INextBot;
class IHasAttributes;



//-----------------------------------------------------------------------------
// Entity events... targetted to a particular entity
// Each event has a well defined structure to use for parameters
//-----------------------------------------------------------------------------
enum EntityEvent_t
{
	ENTITY_EVENT_WATER_TOUCH = 0,		// No data needed
	ENTITY_EVENT_WATER_UNTOUCH,			// No data needed
	ENTITY_EVENT_PARENT_CHANGED,		// No data needed
};


//-----------------------------------------------------------------------------


// Things that toggle (buttons/triggers/doors) need this
enum TOGGLE_STATE
{
	TS_AT_TOP,
	TS_AT_BOTTOM,
	TS_GOING_UP,
	TS_GOING_DOWN
};


// Debug overlay bits
enum DebugOverlayBits_t
{
	OVERLAY_TEXT_BIT			=	0x00000001,		// show text debug overlay for this entity
	OVERLAY_NAME_BIT			=	0x00000002,		// show name debug overlay for this entity
	OVERLAY_BBOX_BIT			=	0x00000004,		// show bounding box overlay for this entity
	OVERLAY_PIVOT_BIT			=	0x00000008,		// show pivot for this entity
	OVERLAY_MESSAGE_BIT			=	0x00000010,		// show messages for this entity
	OVERLAY_ABSBOX_BIT			=	0x00000020,		// show abs bounding box overlay
	OVERLAY_RBOX_BIT			=   0x00000040,     // show the rbox overlay
	OVERLAY_SHOW_BLOCKSLOS		=	0x00000080,		// show entities that block NPC LOS
	OVERLAY_ATTACHMENTS_BIT		=	0x00000100,		// show attachment points
	OVERLAY_AUTOAIM_BIT			=	0x00000200,		// Display autoaim radius

	OVERLAY_NPC_SELECTED_BIT	=	0x00001000,		// the npc is current selected
	OVERLAY_NPC_NEAREST_BIT		=	0x00002000,		// show the nearest node of this npc
	OVERLAY_NPC_ROUTE_BIT		=	0x00004000,		// draw the route for this npc
	OVERLAY_NPC_TRIANGULATE_BIT =	0x00008000,		// draw the triangulation for this npc
	OVERLAY_NPC_ZAP_BIT			=	0x00010000,		// destroy the NPC
	OVERLAY_NPC_ENEMIES_BIT		=	0x00020000,		// show npc's enemies
	OVERLAY_NPC_CONDITIONS_BIT	=	0x00040000,		// show NPC's current conditions
	OVERLAY_NPC_SQUAD_BIT		=	0x00080000,		// show npc squads
	OVERLAY_NPC_TASK_BIT		=	0x00100000,		// show npc task details
	OVERLAY_NPC_FOCUS_BIT		=	0x00200000,		// show line to npc's enemy and target
	OVERLAY_NPC_VIEWCONE_BIT	=	0x00400000,		// show npc's viewcone
	OVERLAY_NPC_KILL_BIT		=	0x00800000,		// kill the NPC, running all appropriate AI.

	OVERLAY_WC_CHANGE_ENTITY	=	0x01000000,		// object changed during WC edit
	OVERLAY_BUDDHA_MODE			=	0x02000000,		// take damage but don't die

	OVERLAY_NPC_STEERING_REGULATIONS	=	0x04000000,	// Show the steering regulations associated with the NPC

	OVERLAY_TASK_TEXT_BIT		=	0x08000000,		// show task and schedule names when they start

	OVERLAY_PROP_DEBUG			=	0x10000000,

	OVERLAY_NPC_RELATION_BIT	=	0x20000000,		// show relationships between target and all children

	OVERLAY_VIEWOFFSET			=	0x40000000,		// show view offset
};

struct TimedOverlay_t;

/* =========  CBaseEntity  ======== 

  All objects in the game are derived from this.

a list of all CBaseEntitys is kept in gEntList
================================ */


struct EmitSound_t;
struct rotatingpushmove_t;


//
// Base Entity.  All entity types derive from this
//
class CBaseEntity : public IServerEntity
{
public:
	DECLARE_CLASS_NOBASE( CBaseEntity );
	CBaseEntity() = delete;
	CBaseEntity(const CBaseEntity&) = delete;
	CBaseEntity& operator=(const CBaseEntity&) = delete;
	using EHANDLE = CHandle<CBaseEntity>;
	using BASEPTR = void (CBaseEntity::*)();
	using ENTITYFUNCPTR = void (CBaseEntity::*)(CBaseEntity*);
	using USEPTR = void (CBaseEntity::*)(CBaseEntity*, CBaseEntity*, USE_TYPE, float);

	bool KeyValueFromString( const char *szKeyName, const char *szValue )		{ return KeyValue( szKeyName, szValue ); }
	bool KeyValueFromFloat( const char *szKeyName, float flValue )				{ return KeyValue( szKeyName, flValue ); }
	bool KeyValueFromInt( const char *szKeyName, int nValue )					{ return KeyValue( szKeyName, nValue ); }
	bool KeyValueFromVector( const char *szKeyName, const Vector &vecValue )	{ return KeyValue( szKeyName, vecValue ); }
	bool			IsCombatCharacter() { return MyCombatCharacterPointer() == NULL ? false : true; }
	inline Vector ScriptEyePosition() { return EyePosition(); }

	const Vector &ScriptGetForward( void ) { static Vector vecForward; this->GetVectors( &vecForward, NULL, NULL ); return vecForward; }
	const Vector &ScriptGetRight( void ) { static Vector vecRight; this->GetVectors( NULL, &vecRight, NULL ); return vecRight; }
	const Vector &ScriptGetUp( void ) { static Vector vecUp; this->GetVectors( NULL, NULL, &vecUp ); return vecUp; }

	// For debugging shared code
	static bool						IsServer( void )
	{
		return true;
	}

	static bool						IsClient( void )
	{
		return false;
	}

	static char const				*GetDLLType( void )
	{
		return "server";
	}

	void SetRefEHandle(const CBaseHandle& handle) override; // 1
	const CBaseHandle& GetRefEHandle() const override; // 2
	// IServerUnknown overrides
	ICollideable* GetCollideable() override; // 3
	IServerNetworkable* GetNetworkable() override; // 4
	CBaseEntity* GetBaseEntity() override; // 5
	int GetModelIndex() const override; // 6
	string_t GetModelName() const override; // 7
	void SetModelIndex(int index) override; // 8
	virtual ServerClass* GetServerClass(); // 9
	virtual int YouForgotToImplementOrDeclareServerClass(); // 10
	DECLARE_DATADESC();
	virtual ScriptClassDesc_t* GetScriptDesc(); // 12
	virtual string_t GetAIAddOn() const; // 13
	// virtual methods for derived classes to override
	virtual bool TestCollision(const Ray_t& ray, unsigned int mask, CGameTrace& trace); // 14
	virtual bool TestHitboxes(const Ray_t& ray, unsigned int mask, CGameTrace& trace); // 15
	virtual void ComputeWorldSpaceSurroundingBox(Vector* mins, Vector* maxs); // 16
	// [INFERENCE] Name: grenade/player implementations append linked entities to the filter list.
	virtual void PopulateTraceIgnoreList(CTraceFilterSimpleList* filter); // 17
	virtual bool ShouldCollideByVelocity(const Vector& velocity); // 18
	// Called by physics to see if we should avoid a collision test....
	virtual bool ShouldCollide(const CBaseEntity* other, int collisionGroup, int contentsMask); // 19
	virtual void SetOwnerEntity(CBaseEntity* owner); // 20
	virtual CBaseEntity* GetOwnerEntity() const; // 21
	virtual void SetScriptOwnerEntity(void* owner); // 22
	// Only CBaseEntity implements these. CheckTransmit calls the virtual ShouldTransmit to see if the
	// entity wants to be sent. If so, it calls SetTransmit, which will mark any dependents for transmission too.
	virtual int ShouldTransmit(const CCheckTransmitInfo* info); // 23
	// Do NOT call this directly. Use DispatchUpdateTransmitState.
	virtual int UpdateTransmitState(); // 24
	// This marks the entity for transmission and passes the SetTransmit call to any dependents.
	virtual void SetTransmit(CCheckTransmitInfo* info, bool always); // 25
	virtual const char* GetTracerType(); // 26
	// initialization
	virtual void Spawn(); // 27
	virtual void Precache(); // 28
	virtual void SetModel(const char* model); // 29
	virtual void InitSharedVars(); // 30
	virtual void PostConstructor(const char* classname); // 31
	virtual void PostClientActive(); // 32
	// MSVC emits overload groups in reverse declaration order: 33 Vector, 34 int, 35 float, 36 string.
	virtual bool KeyValue(const char* key, const char* value);
	virtual bool KeyValue(const char* key, float value);
	virtual bool KeyValue(const char* key, int value);
	virtual bool KeyValue(const char* key, const Vector& value);
	virtual bool GetKeyValue(const char* key, char* value, int maxLength); // 37
	// Activate - called for each entity after each load game and level load
	virtual void Activate(); // 38
	virtual int GetSpawnCounter(); // 39 [INFERENCE] name: zero-return counter accessor; matching client API
	// Set the movement parent. Your local origin and angles will become relative to this parent.
	// If iAttachment is a valid attachment on the parent, then your local origin and angles 
	// are relative to the attachment on this entity. If iAttachment == -1, it'll preserve the
	// current m_iParentAttachment.
	virtual void SetParent(CBaseEntity* parent, int attachment); // 40
	// capabilities
	virtual int ObjectCaps(); // 41
	// handles an input (usually caused by outputs)
	// returns true if the the value in the pass in should be set, false if the input is to be ignored
	virtual bool AcceptInput(const char* input, CBaseEntity* activator, CBaseEntity* caller, ServerVariant_t value, int outputId); // 42
	virtual const char* GetPlayerName() const; // 43
	virtual void DrawDebugGeometryOverlays(); // 44
	virtual int DrawDebugTextOverlays(); // 45
	// save/restore
	// only overload these if you have special data to serialize
	virtual int Save(ISave& save); // 46
	virtual int Restore(IRestore& restore); // 47
	virtual bool ShouldSavePhysics(); // 48
	// handler to reset stuff before you are restored
	// NOTE: Always chain to base class when implementing this!
	virtual void OnSave(IEntitySaveUtils* saveUtils); // 49
	// handler to reset stuff after you are restored
	// called after all entities have been loaded from all affected levels
	// called before activate
	// NOTE: Always chain to base class when implementing this!
	virtual void OnRestore(); // 50
	// returns the edict index the entity requires when used in save/restore (eg players, world)
	// -1 means it doesn't require any special index
	virtual int RequiredEdictIndex(); // 51
	virtual void MoveDone(); // 52
	virtual void Think(); // 53
	virtual void NetworkStateChanged_m_nNextThinkTick(); // 55 (MSVC reverses overload groups)
	virtual void NetworkStateChanged_m_nNextThinkTick(void* variable); // 54
	// Returns a CBaseAnimating if the entity is derived from CBaseAnimating.
	virtual CBaseAnimating* GetBaseAnimating(); // 56
	virtual CBaseAnimatingOverlay* GetBaseAnimatingOverlay(); // 57
	virtual CRopeKeyframe* GetRopeKeyframe(); // 58
	virtual CSkyCamera* GetAsSkyCamera(); // 59
	virtual int LookupAttachment(const char* name); // 60
	// Classify - returns the type of group (i.e, "houndeye", or "human military" so that NPCs with different classnames
	// still realize that they are teammates. (overridden for NPCs that form groups)
	virtual int Classify(); // 61
	// NPC maker children use this to tell the NPC maker that they have died.
	virtual void DeathNotice(CBaseEntity* victim); // 62
	virtual ITraceFilter* GetBeamTraceFilter(); // 63
	virtual bool PassesDamageFilter(const CTakeDamageInfo& info); // 64
	virtual void TraceAttack(const CTakeDamageInfo& info, const Vector& direction, CGameTrace* trace); // 65
	virtual bool CanBeHitByMeleeAttack(CBaseEntity* attacker); // 66
	// returns the amount of damage inflicted
	virtual int OnTakeDamage(const CTakeDamageInfo& info); // 67
	virtual int TakeHealth(float health, int damageType); // 68
	virtual bool IsAlive() const; // 69
	// Entity killed (only fired once)
	virtual void Event_Killed(const CTakeDamageInfo& info); // 70
	// Notifier that I've killed some other entity. (called from Victim's Event_Killed).
	virtual void Event_KilledOther(CBaseEntity* victim, const CTakeDamageInfo& info); // 71
	// UNDONE: Make this data?
	virtual int BloodColor(); // 72
	virtual bool IsTriggered(CBaseEntity* activator); // 73
	virtual bool IsNPC() const; // 74
	virtual CAI_BaseNPC* MyNPCPointer(); // 75
	virtual CBaseCombatCharacter* MyCombatCharacterPointer(); // 77 (overload group)
	virtual const CBaseCombatCharacter* MyCombatCharacterPointer() const; // 76
	virtual INextBot* MyNextBotPointer(); // 78
	virtual float GetDelay(); // 79
	virtual bool IsMoving(); // 80
	virtual const char* DamageDecal(int damageType, int material); // 81
	virtual void DecalTrace(CGameTrace* trace, const char* decal); // 82
	virtual void DispatchImpactEffects(CBaseEntity* hitEntity, const Vector& start, const Vector& end,
		short surfaceProp, int staticProp, int damageType, int impactEffectTable, CBaseEntity* other, int flags); // 83
	virtual bool OnControls(CBaseEntity* controls); // 84
	virtual bool HasTarget(string_t targetname); // 85
	virtual bool IsPlayer() const; // 86
	virtual bool IsTitan() const; // 87
	virtual bool IsHuman() const; // 88
	virtual bool IsZipline() const; // 89
	virtual bool IsBreakableGlass() const; // 90
	virtual bool IsNetClient() const; // 91
	virtual bool IsTemplate(); // 92
	virtual bool IsBaseObject() const; // 93
	virtual bool IsBaseTrain() const; // 94
	virtual bool IsGrenade() const; // 95
	virtual bool IsBaseCombatWeapon() const; // 96
	virtual CBaseCombatWeapon* MyCombatWeaponPointer(); // 97
	// If this is a vehicle, returns the vehicle interface
	virtual IServerVehicle* GetServerVehicle(); // 98
	virtual CTurret* MyTurretPointer(); // 99
	// UNDONE: Make this data instead of procedural?
	// is this something that would be looked at (model, sprite, etc.)?
	virtual bool IsViewable(); // 100
	// Assign this entity to a team.
	virtual bool ChangeTeam(int team); // 101
	// Entity events... these are events targetted to a particular entity
	virtual void OnEntityEvent(int event, int eventData); // 102: target passes scalar flags, not Source's void*
	// UNDONE: Do these three functions actually need to be virtual???
	virtual bool CanStandOn(CBaseEntity* surface) const; // 103
	virtual CBaseEntity* GetEnemy(); // 105 (overload group)
	virtual CBaseEntity* GetEnemy() const; // 104
	virtual void UpdatePaintPowersFromContacts(); // 106 [INFERENCE] Source's retained Portal callback
	virtual void Use(CBaseEntity* activator, CBaseEntity* caller, int useType, unsigned int useFlags, float value); // 107
	virtual void StartTouch(CBaseEntity* other); // 108
	virtual void Touch(CBaseEntity* other); // 109
	virtual void EndTouch(CBaseEntity* other); // 110
	virtual void StartBlocked(CBaseEntity* other); // 111
	virtual void Blocked(CBaseEntity* other); // 112
	virtual void EndBlocked(); // 113
	// Physics simulation
	virtual void PhysicsSimulate(); // 114
	// [INFERENCE] Names: NPC overrides test the tick/time deadline and dispatch NPC thinking.
	virtual bool ShouldRunParallelThink(); // 115
	virtual void RunParallelThink(); // 116
	virtual void PhysicsLandedOnGround(float fallingSpeed); // 117
	virtual void UpdateOnRemove(); // 118
	virtual void StopLoopingSounds(); // 119
	virtual bool SUB_AllowedToFade(); // 120
	// change position, velocity, orientation instantly
	// passing NULL means no change
	virtual void Teleport(const Vector* position, const QAngle* angles, const Vector* velocity,
		bool useSlowHighAccuracyContacts, bool noInterpolation); // 121
	// notify that another entity (that you were watching) was teleported
	virtual void NotifySystemEvent(CBaseEntity* notify, int event, const notify_system_event_params_t& params); // 122
	// UNDONE: Move these virtuals to CBaseCombatCharacter?
	virtual void MakeTracer(const Vector& source, const CGameTrace& trace, int tracerType); // 123
	virtual int GetTracerAttachment(); // 124
	virtual CBaseEntity* GetTracerEntity(); // 125
	virtual void FireBullets(const FireBulletsInfo_t& info); // 126
	virtual CBaseEntity* Respawn(); // 127
	virtual bool IsLockedByMaster(); // 128
	// Health accessors.
	virtual int GetMaxHealth() const; // 129
	virtual void SetHealth(int health); // 130
	virtual int GetArmorType() const; // 131
	virtual CTitanSoul* GetTitanSoul() const; // 132
	virtual CBaseCombatCharacter* TitanSoul_GetTitan() const; // 133
	// Damage accessors
	virtual int GetDamageType() const; // 134
	virtual float GetDamage(); // 135
	virtual void SetDamage(float damage); // 136
	// position of eyes
	virtual Vector EyePosition(); // 137
	// Direction of eyes in world space
	virtual QAngle EyeAngles() const; // 138: target returns aggregate, not Source reference
	// Direction of eyes
	virtual QAngle LocalEyeAngles(); // 139: target returns aggregate
	// position of ears
	virtual Vector EarPosition(); // 140
	// position to shoot at
	virtual Vector BodyTarget(const Vector& source, bool noisy); // 141
	virtual Vector HeadTarget(const Vector& source); // 142
	virtual void GetVectors(Vector* forward, Vector* right, Vector* up) const; // 143
	virtual const Vector& GetViewOffset() const; // 144
	virtual void SetViewOffset(const Vector& offset); // 145
	virtual Vector GetSmoothedVelocity(); // 146
	// FIXME: Figure out what to do about this
	virtual void GetVelocity(Vector* velocity, Vector* angularVelocity); // 147
	virtual float GetFriction() const; // 148
	virtual bool FVisible(const Vector& source, const Vector& target, unsigned int traceMask, CBaseEntity** blocker); // 151 (MSVC reverses overload groups)
	virtual bool FVisible(CBaseEntity* entity, unsigned int traceMask, CBaseEntity** blocker); // 150
	virtual bool FVisible(const Vector& target, unsigned int traceMask, CBaseEntity** blocker); // 149
	// allows entities to be 'invisible' to NPC senses.
	virtual bool CanBeSeenBy(CAI_BaseNPC* npc); // 152
	virtual void OnGroundChanged(CBaseEntity* oldGround, CBaseEntity* newGround); // 153
	// Gets the velocity we impart to a player standing on us
	virtual void GetGroundVelocityToApply(Vector& velocity); // 154
	virtual bool PhysicsSplash(const Vector& center, const Vector& normal, float rawSpeed, float scaledSpeed); // 155
	// NOTE: The world space center *may* move when the entity rotates.
	virtual const Vector& WorldSpaceCenter() const; // 156
	// Used by the PAS filters to ask the entity where in world space the sounds it emits come from.
	// This is used right now because if you have something sitting on an incline, using our axis-aligned 
	// bounding boxes can return a position in solid space, so you won't hear sounds emitted by the object.
	// For now, we're hacking around it by moving the sound emission origin up on certain objects like vehicles.
	//
	// When OBBs get in, this can probably go away.
	virtual Vector GetSoundEmissionOrigin() const; // 157
	virtual void NetworkStateChanged_m_networkedFlags(); // 159
	virtual void NetworkStateChanged_m_networkedFlags(void* variable); // 158
	// VPHYSICS Integration -----------------------------------------------
	//
	// --------------------------------------------------------------------
	// UNDONE: Move to IEntityVPhysics? or VPhysicsProp() ?
	// Called after spawn, and in the case of self-managing objects, after load
	virtual bool CreateVPhysics(); // 160
	// Force a non-solid (ie. solid_trigger) physics object to collide with other entities.
	virtual bool ForceVPhysicsCollide(CBaseEntity* entity); // 161
	virtual bool ForceVPhysicsCollideWithEntity(CBaseEntity* entity, CBaseEntity* other); // 162 [INFERENCE] name: grenade collision exemption
	// destroy and remove the physics object for this entity
	virtual void VPhysicsDestroyObject(); // 163
	virtual void VPhysicsSetObject(IPhysicsObject* object); // 164
	virtual void VPhysicsUpdate(IPhysicsObject* object); // 165
	// react physically to damage (called from CBaseEntity::OnTakeDamage() by default)
	virtual int VPhysicsTakeDamage(const CTakeDamageInfo& info); // 166
	virtual void VPhysicsShadowCollision(int index, gamevcollisionevent_t* event); // 167
	virtual void VPhysicsShadowUpdate(IPhysicsObject* object); // 168
	virtual void VPhysicsCollision(int index, gamevcollisionevent_t* event); // 169
	virtual void VPhysicsFriction(int index, const gamevcollisionevent_t& event); // 170
	// update the shadow so it will coincide with the current AI position at some time
	// in the future (or 0 for now)
	virtual void UpdatePhysicsShadowToCurrentPosition(float deltaTime); // 171
	virtual int VPhysicsGetObjectList(IPhysicsObject** list, int maxCount); // 172
	virtual bool VPhysicsIsFlesh(); // 173
	virtual bool CanPushEntity(CBaseEntity* other) const; // 174
	// Callbacks for the physgun/cannon picking up an entity
	virtual CBasePlayer* HasPhysicsAttacker(float deltaTime); // 175
	// UNDONE: Make this data?
	virtual unsigned int PhysicsSolidMaskForEntity() const; // 176
	virtual void PhysicsTouchTriggers(const Vector* previousOrigin); // 177
	virtual float GetIKHeightOffset() const; // 178
	virtual bool HasIKContext() const; // 179 [INFERENCE] name: checks local/parent IK availability
	virtual void ResolveFlyCollisionCustom(CGameTrace& trace, Vector& velocity); // 180
	// Implement this if you use MOVETYPE_CUSTOM
	virtual void PerformCustomPhysics(Vector* position, Vector* velocity, QAngle* angles, QAngle* angularVelocity); // 181
	virtual void OnBulletHit(const CGameTrace& trace); // 182 [INFERENCE] name: NPC counts hit/enemy-hit traces
	// origin and angles to use in step calculations
	virtual Vector GetStepOrigin() const; // 183
	virtual QAngle GetStepAngles() const; // 184
	virtual bool ShouldDrawWaterImpacts(); // 185
	virtual void NetworkStateChanged_m_nameVisibilityFlags(); // 187
	virtual void NetworkStateChanged_m_nameVisibilityFlags(void* variable); // 186
	virtual bool CanReceivePhysicsImpacts() const; // 188 [INFERENCE] name: breakable-surface override rejects impacts
	virtual void NetworkStateChanged_m_cloakEndTime(); // 190
	virtual void NetworkStateChanged_m_cloakEndTime(void* variable); // 189
	virtual void NetworkStateChanged_m_cloakFadeInEndTime(); // 192
	virtual void NetworkStateChanged_m_cloakFadeInEndTime(void* variable); // 191
	virtual void NetworkStateChanged_m_cloakFadeOutStartTime(); // 194
	virtual void NetworkStateChanged_m_cloakFadeOutStartTime(void* variable); // 193
	virtual void NetworkStateChanged_m_cloakFadeInDuration(); // 196
	virtual void NetworkStateChanged_m_cloakFadeInDuration(void* variable); // 195
	virtual void NetworkStateChanged_m_cloakFlickerAmount(); // 198
	virtual void NetworkStateChanged_m_cloakFlickerAmount(void* variable); // 197
	virtual void NetworkStateChanged_m_cloakFlickerEndTime(); // 200
	virtual void NetworkStateChanged_m_cloakFlickerEndTime(void* variable); // 199
	virtual bool IsCloaked(bool ignoreParent) const; // 201
	virtual void NetworkStateChanged_m_fFlags(); // 203
	virtual void NetworkStateChanged_m_fFlags(void* variable); // 202
	virtual void NetworkStateChanged_m_nWaterLevel(); // 205
	virtual void NetworkStateChanged_m_nWaterLevel(void* variable); // 204
	virtual void NetworkStateChanged_m_hGroundEntity(); // 207
	virtual void NetworkStateChanged_m_hGroundEntity(void* variable); // 206
	virtual void NetworkStateChanged_m_vecBaseVelocity(); // 209
	virtual void NetworkStateChanged_m_vecBaseVelocity(void* variable); // 208
	virtual void NetworkStateChanged_m_flFriction(); // 211
	virtual void NetworkStateChanged_m_flFriction(void* variable); // 210
	virtual void NetworkStateChanged_m_vecVelocity(); // 213
	virtual void NetworkStateChanged_m_vecVelocity(void* variable); // 212
	virtual void NetworkStateChanged_m_iMaxHealth(); // 215
	virtual void NetworkStateChanged_m_iMaxHealth(void* variable); // 214
	virtual void NetworkStateChanged_m_iHealth(); // 217
	virtual void NetworkStateChanged_m_iHealth(void* variable); // 216
	virtual void NetworkStateChanged_m_bClientSideRagdoll(); // 219
	virtual void NetworkStateChanged_m_bClientSideRagdoll(void* variable); // 218
	virtual void NetworkStateChanged_m_lifeState(); // 221
	virtual void NetworkStateChanged_m_lifeState(void* variable); // 220
	virtual void NetworkStateChanged_m_takedamage(); // 223
	virtual void NetworkStateChanged_m_takedamage(void* variable); // 222
	virtual void NetworkStateChanged_m_passDamageToParent(); // 225
	virtual void NetworkStateChanged_m_passDamageToParent(void* variable); // 224
	virtual void NetworkStateChanged_m_deathVelocity(); // 227
	virtual void NetworkStateChanged_m_deathVelocity(void* variable); // 226
	virtual void NetworkStateChanged_m_flMaxspeed(); // 229
	virtual void NetworkStateChanged_m_flMaxspeed(void* variable); // 228
	virtual void NetworkStateChanged_m_vecViewOffset(); // 231
	virtual void NetworkStateChanged_m_vecViewOffset(void* variable); // 230
	virtual void RunVScripts(); // 232
	virtual void SetTitleForUI(const char* title); // 233
	virtual void SetShortTitleForUI(const char* title); // 234
	virtual const char* GetTitleForUI() const; // 235
	virtual const char* GetShortTitleForUI() const; // 236
	virtual void NetworkStateChanged_m_usable(); // 238 [INFERENCE] field: byte +0x56C
	virtual void NetworkStateChanged_m_usable(void* variable); // 237
	Vector	EyePosition( void ) const;			// position of eyes
	Vector	EarPosition( void ) const;			// position of ears

public:
	//----------------------------------------
	// Class vars and functions
	//----------------------------------------
	static inline void Debug_Pause(bool bPause);
	static inline bool Debug_IsPaused(void);
	static inline void Debug_SetSteps(int nSteps);
	static inline bool Debug_ShouldStep(void);
	static inline bool Debug_Step(void);
	static bool				m_bInDebugSelect;
	static int				m_nDebugPlayer;

protected:
	static bool				m_bDebugPause;
	static int				m_nDebugSteps;
	static bool				sm_bDisableTouchFuncs;

public:
	static bool				sm_bAccurateTriggerBboxChecks;

public:
	// Class factory
	static CBaseEntity				*CreatePredictedEntityByName( const char *classname, const char *module, int line, bool persist = false );

public:

public:
	const char				*ScriptGetModelName( void ) const;
	void					ClearModelIndexOverrides( void );

public:

public:
	// An inline version the game code can use
	CCollisionProperty		*CollisionProp();
	const CCollisionProperty*CollisionProp() const;
	CServerNetworkProperty *NetworkProp();
	const CServerNetworkProperty *NetworkProp() const;
	bool					IsCurrentlyTouching( void ) const;
	const Vector&			GetAbsOrigin( void ) const;
	const QAngle&			GetAbsAngles( void ) const;
	SolidType_t				GetSolid() const;
	int			 			GetSolidFlags( void ) const;
	int						GetEFlags() const;
	void					SetEFlags( int iEFlags );
	void					AddEFlags( int nEFlagMask );
	void					RemoveEFlags( int nEFlagMask );
	bool					IsEFlagSet( int nEFlagMask ) const;
	// Quick way to ask if we have a player entity as a child anywhere in our hierarchy.
	void					RecalcHasPlayerChildBit();
	bool					DoesHavePlayerChild();
	bool					IsTransparent() const;
	void					SetNavIgnore( float duration = FLT_MAX );
	void					ClearNavIgnore();
	bool					IsNavIgnored() const;
	// Is the entity floating?
	bool					IsFloating();
	// Move type / move collide
	MoveType_t				GetMoveType() const;
	MoveCollide_t			GetMoveCollide() const;
	void					SetMoveType( MoveType_t val, MoveCollide_t moveCollide = MOVECOLLIDE_DEFAULT );
	void					SetMoveCollide( MoveCollide_t val );
	// Returns the entity-to-world transform
	matrix3x4_t				&EntityToWorldTransform();
	const matrix3x4_t		&EntityToWorldTransform() const;
	// Some helper methods that transform a point from entity space to world space + back
	void					EntityToWorldSpace( const Vector &in, Vector *pOut ) const;
	void					WorldToEntitySpace( const Vector &in, Vector *pOut ) const;
	// This function gets your parent's transform. If you're parented to an attachment,
	// this calculates the attachment's transform and gives you that.
	//
	// You must pass in tempMatrix for scratch space - it may need to fill that in and return it instead of 
	// pointing you right at a variable in your parent.
	matrix3x4_t&			GetParentToWorldTransform( matrix3x4_t &tempMatrix );
	// Externalized data objects ( see sharreddefs.h for DataObjectType_t )
	bool					HasDataObjectType( int type ) const;
	void					AddDataObjectType( int type );
	void					RemoveDataObjectType( int type );
	void					*GetDataObject( int type );
	void					*CreateDataObject( int type );
	void					DestroyDataObject( int type );
	void					DestroyAllDataObjects( void );

public:
	void SetScaledPhysics( IPhysicsObject *pNewObject );

public:
	void					SetEffectEntity( CBaseEntity *pEffectEnt );
	CBaseEntity				*GetEffectEntity() const;
	HSCRIPT					GetScriptOwnerEntity();
	// update the global transmit state if a transmission rule changed
		    int				SetTransmitState( int nFlag);
			int				GetTransmitState( void );
	int						DispatchUpdateTransmitState();
	// Entities (like ropes) use this to own the transmit state of another entity
	// by forcing it to not call UpdateTransmitState.
	void					IncrementTransmitStateOwnedCounter();
	void					DecrementTransmitStateOwnedCounter();
	// This function finds out if the entity is in the 3D skybox. If so, it sets the EFL_IN_SKYBOX
	// flag so the entity gets transmitted to all the clients.
	// Entities usually call this during their Activate().
	// Returns true if the entity is in the skybox (and EFL_IN_SKYBOX was set).
	bool					DetectInSkybox();
	// Returns which skybox the entity is in
	CSkyCamera				*GetEntitySkybox();
	bool					IsSimulatedEveryTick() const;
	bool					IsAnimatedEveryTick() const;
	void					SetSimulatedEveryTick( bool sim );
	void					SetAnimatedEveryTick( bool anim );

public:
	// returns a pointer to the entities edict, if it has one.  should be removed!
	inline edict_t* edict()
	{
		return *reinterpret_cast<edict_t**>(reinterpret_cast<byte*>(this) + 0x40);
	}
	inline const edict_t* edict() const
	{
		return *reinterpret_cast<edict_t* const*>(reinterpret_cast<const byte*>(this) + 0x40);
	}
	int						entindex() const;
	inline int				GetSoundSourceIndex() const		{ return entindex(); }
	// These methods encapsulate MOVETYPE_FOLLOW, which became obsolete
	void FollowEntity( CBaseEntity *pBaseEntity, bool bBoneMerge = true );
	void StopFollowingEntity( );
	bool IsFollowingEntity();
	CBaseEntity *GetFollowedEntity();

protected:

public:
	void ValidateEntityConnections();
	void FireNamedOutput( const char *pszOutput, variant_t variant, CBaseEntity *pActivator, CBaseEntity *pCaller, float flDelay = 0.0f );
	CBaseEntityOutput *FindNamedOutput( const char *pszOutput );
	// Hierarchy traversal
	CBaseEntity *GetMoveParent( void );
	CBaseEntity *GetRootMoveParent();
	CBaseEntity *FirstMoveChild( void );
	CBaseEntity *NextMovePeer( void );
	void		SetName( string_t newTarget );
	void		SetParent( string_t newParent, CBaseEntity *pActivator, int iAttachment = -1 );
	CBaseEntity* GetParent();
	int			GetParentAttachment();
	string_t	GetEntityName();
	const char *GetEntityNameAsCStr();
	const char *GetPreTemplateName();
	bool		NameMatches( const char *pszNameOrWildcard );
	bool		ClassMatches( const char *pszClassOrWildcard );
	bool		NameMatches( string_t nameStr );
	bool		ClassMatches( string_t nameStr );

private:
	bool		NameMatchesComplex( const char *pszNameOrWildcard );
	bool		ClassMatchesComplex( const char *pszClassOrWildcard );
	void		TransformStepData_WorldToParent( CBaseEntity *pParent );
	void		TransformStepData_ParentToParent( CBaseEntity *pOldParent, CBaseEntity *pNewParent );
	void		TransformStepData_ParentToWorld( CBaseEntity *pParent );

public:
	void		MarkNeedsNamePurge();
	EHANDLE		ScriptGetEHandle( void );
	int			GetSpawnFlags( void ) const;
	void		AddSpawnFlags( int nFlags );
	void		RemoveSpawnFlags( int nFlags );
	void		ClearSpawnFlags( void );
	bool		HasSpawnFlags( int nFlags ) const;
	int			GetEffects( void ) const;
	void		AddEffects( int nEffects );
	void		RemoveEffects( int nEffects );
	void		ClearEffects( void );
	void		SetEffects( int nEffects );
	bool		IsEffectActive( int nEffects ) const;
	// makes the entity inactive
	void		MakeDormant( void );
	int			IsDormant( void );
	void		RemoveDeferred( void );
	// checks to see if the entity is marked for deletion
	bool		IsMarkedForDeletion( void );

	// Verifies that the data description is valid in debug builds.
	#ifdef _DEBUG
	void ValidateDataDescription(void);
#endif
	//
	// Input handlers.
	//
	void InputAlternativeSorting( inputdata_t &inputdata );
	void InputAlpha( inputdata_t &inputdata );
	void InputColor( inputdata_t &inputdata );
	void InputSetParent( inputdata_t &inputdata );
	void SetParentAttachment( const char *szInputName, const char *szAttachment, bool bMaintainOffset );
	void InputSetParentAttachment( inputdata_t &inputdata );
	void InputSetParentAttachmentMaintainOffset( inputdata_t &inputdata );
	void InputClearParent( inputdata_t &inputdata );
	void InputSetTeam( inputdata_t &inputdata );
	void InputUse( inputdata_t &inputdata );
	void InputKill( inputdata_t &inputdata );
	void InputKillHierarchy( inputdata_t &inputdata );
	void InputSetDamageFilter( inputdata_t &inputdata );
	void InputDispatchEffect( inputdata_t &inputdata );
	void InputEnableDamageForces( inputdata_t &inputdata );
	void InputDisableDamageForces( inputdata_t &inputdata );
	void InputAddContext( inputdata_t &inputdata );
	void InputRemoveContext( inputdata_t &inputdata );
	void InputClearContext( inputdata_t &inputdata );
	void InputDispatchResponse( inputdata_t& inputdata );
	void InputDisableShadow( inputdata_t &inputdata );
	void InputEnableShadow( inputdata_t &inputdata );
	void InputAddOutput( inputdata_t &inputdata );
	void InputFireUser1( inputdata_t &inputdata );
	void InputFireUser2( inputdata_t &inputdata );
	void InputFireUser3( inputdata_t &inputdata );
	void InputFireUser4( inputdata_t &inputdata );
	void InputRunScript( inputdata_t &inputdata );
	void RunScriptCodeInput( inputdata_t &inputdata, const char *pszCode );
	void InputRunScriptFile( inputdata_t &inputdata );
	void InputCallScriptFunction( inputdata_t &inputdata );
	void TerminateScriptScope();
	void InputTerminateScriptScope( inputdata_t &inputdata );
	inline void ScriptDisableDraw()
	{
		AddEffects( EF_NODRAW );
	}
	inline void ScriptEnableDraw()
	{
		RemoveEffects( EF_NODRAW );
	}
	inline void ScriptSetDrawEnabled( bool bEnable )
	{
		if ( bEnable )
			ScriptEnableDraw();
		else
			ScriptDisableDraw();
	}
	inline void ScriptDispatchSpawn();
	bool RunScriptFile( const char *pScriptFile, bool bUseRootScope = false );
	bool RunScript( const char *pScriptText, const char *pDebugFilename = "CBaseEntity::RunScript" );
	void ScriptInputKill( void );
	// tries to read a field from the entities data description - result is placed in variant_t
	bool ReadKeyField( const char *varName, variant_t *var );
	// classname access
	void		SetClassname( const char *className );
	const char* GetClassname();
	// Debug Overlays
	void		 EntityText( int text_offset, const char *text, float flDuration, int r = 255, int g = 255, int b = 255, int a = 255 );
	const char	*GetDebugName(void);
	void		 DrawTimedOverlays( void );
	void		 DrawBBoxOverlay( float flDuration = 0.0f );
	void		 DrawAbsBoxOverlay();
	void		 DrawRBoxOverlay();
	void		 DrawInputOverlay(const char *szInputName, CBaseEntity *pCaller, variant_t Value);
	void		 DrawOutputOverlay(CEventAction *ev);
	void		 SendDebugPivotOverlay( void );
	void		 AddTimedOverlay( const char *msg, int endTime );
	void		SetSolid( SolidType_t val );
	int			 GetTextureFrameIndex( void );
	void		 SetTextureFrameIndex( int iIndex );
	// Entities block Line-Of-Sight for NPCs by default.
	// Set this to false if you want to change this behavior.
	void		 SetBlocksLOS( bool bBlocksLOS );
	bool		 BlocksLOS( void );
	void		 SetAIWalkable( bool bBlocksLOS );
	bool		 IsAIWalkable( void );

private:
	int SaveDataDescBlock( ISave &save, datamap_t *dmap );
	int RestoreDataDescBlock( IRestore &restore, datamap_t *dmap );

public:
	// Networking related methods
	void	NetworkStateChanged();
	void	NetworkStateChanged( void *pVar );

public:
 	void CalcAbsolutePosition();
	bool IsAliveForTargeting() const;
	// Why do we have two separate static Instance functions?
	static CBaseEntity *Instance( const CBaseHandle &hEnt );
	static CBaseEntity *Instance( const edict_t *pent );
	static CBaseEntity *Instance( edict_t *pent );
	static CBaseEntity* Instance( int iEnt );
	// Think functions with contexts
	int		RegisterThinkContext( const char *szContext );
	BASEPTR	ThinkSet( BASEPTR func, float flNextThinkTime = 0, const char *szContext = NULL );
	void	SetNextThink( float nextThinkTime, const char *szContext = NULL );
	float	GetNextThink( const char *szContext = NULL );
	float	GetLastThink( const char *szContext = NULL );
	int		GetNextThinkTick( const char *szContext = NULL );
	int		GetLastThinkTick( const char *szContext = NULL );
	float				GetAnimTime() const;
	void				SetAnimTime( float at );
	float				GetSimulationTime() const;
	void				SetSimulationTime( float st );
	void				SetRenderMode( RenderMode_t nRenderMode );
	RenderMode_t		GetRenderMode() const;

private:

public:

public:
	const color32 GetRenderColor() const;
	void SetRenderColor( byte r, byte g, byte b );
	void SetRenderColor( byte r, byte g, byte b, byte a );
	void SetRenderColorR( byte r );
	void SetRenderColorG( byte g );
	void SetRenderColorB( byte b );
	void SetRenderColorA( byte a );
	void IncrementInterpolationFrame();

protected:
	// think function handling
	enum thinkmethods_t
	{
		THINK_FIRE_ALL_FUNCTIONS,
		THINK_FIRE_BASE_ONLY,
		THINK_FIRE_ALL_BUT_BASE,
	};
	int		GetIndexForThinkContext( const char *pszContext );
	void RemoveExpiredConcepts( void );
	int	GetContextCount() const;
	const char *GetContextName( int index ) const;
	const char *GetContextValue( int index ) const;
	bool ContextExpired( int index ) const;
	int FindContextByName( const char *name ) const;

public:
	void	AddContext( const char *nameandvalue );

protected:

private:

public:
	// Call this to do a TraceAttack on an entity, performs filtering. Don't call TraceAttack() directly except when chaining up to base class
	void			DispatchTraceAttack( const CTakeDamageInfo &info, const Vector &vecDir, trace_t *ptr, CDmgAccumulator *pAccumulator = NULL );

protected:

public:
	// This is what you should call to apply damage to an entity.
	int TakeDamage( const CTakeDamageInfo &info );
	void ScriptTakeDamage( float flDamage, int nDamageType, HSCRIPT hAttacker );
	void ScriptTakeDamageEx( HSCRIPT hInflictor, HSCRIPT hAttacker, HSCRIPT hWeapon, const Vector damageForce, const Vector damagePosition, float flDamage, int ndamageType );
	void ScriptTakeDamageCustom( HSCRIPT hInflictor, HSCRIPT hAttacker, HSCRIPT hWeapon, const Vector damageForce, const Vector damagePosition, float flDamage, int ndamageType, int nCustomDamageType );
	Vector GetPhysVelocity() const;
	void SetPhysVelocity( const Vector &velocity );
	Vector GetPhysAngularVelocity() const;
	void SetPhysAngularVelocity( const Vector &angularImpulse );
	void SendOnKilledGameEvent( const CTakeDamageInfo &info );
	void					TraceBleed( float flDamage, const Vector &vecDir, trace_t *ptr, int bitsDamageType );
	bool					IsWorld() { return entindex() == 0; }
	void			AddPoints( int score, bool bAllowNegativeScore );
	void			AddPointsToTeam( int score, bool bAllowNegativeScore );
	void			RemoveAllDecals( void );
	bool			IsBSPModel() const;
	bool			IsInWorld( void ) const;
	// Team Handling
	CTeam			*GetTeam( void ) const;
	bool			IsInTeam( CTeam *pTeam ) const;
	bool			InSameTeam( const CBaseEntity *pEntity ) const;
	bool			IsInAnyTeam( void ) const;
	const char		*TeamID( void ) const;
	// can stand on this entity?
	bool IsStandable() const;
	void	ViewPunch( const QAngle &angleOffset );
	void	VelocityPunch( const Vector &vecForce );
	CBaseEntity *GetNextTarget( void );

public:
	// HACKHACK:Get the trace_t from the last physics touch call (replaces the even-hackier global trace vars)
	static const trace_t &	GetTouchTrace( void );
	// FIXME: Should be private, but I can't make em private just yet
	void					PhysicsImpact( CBaseEntity *other, trace_t &trace );
 	void					PhysicsMarkEntitiesAsTouching( CBaseEntity *other, trace_t &trace );
	void					PhysicsMarkEntitiesAsTouchingEventDriven( CBaseEntity *other, trace_t &trace );
	// Physics helper
	static void				PhysicsRemoveTouchedList( CBaseEntity *ent );
	static void				PhysicsNotifyOtherOfUntouch( CBaseEntity *ent, CBaseEntity *other );
	static void				PhysicsRemoveToucher( CBaseEntity *other, touchlink_t *link );
	groundlink_t			*AddEntityToGroundList( CBaseEntity *other );
	void					PhysicsStartGroundContact( CBaseEntity *pentOther );
	static void				PhysicsNotifyOtherOfGroundRemoval( CBaseEntity *ent, CBaseEntity *other );
	static void				PhysicsRemoveGround( CBaseEntity *other, groundlink_t *link );
	static void				PhysicsRemoveGroundList( CBaseEntity *ent );
	void					StartGroundContact( CBaseEntity *ground );
	void					EndGroundContact( CBaseEntity *ground );
	void					SetGroundChangeTime( float flTime );
	float					GetGroundChangeTime( void );
	// Remove this as ground entity for all object resting on this object
	void					WakeRestingObjects();
	bool					HasNPCsOnIt();
	// common member functions
	void					SUB_Remove( void );
	void					SUB_DoNothing( void );
	void					SUB_StartFadeOut( float delay = 10.0f, bool bNotSolid = true );
	void					SUB_StartFadeOutInstant();
	void					SUB_FadeOut ( void );
	void					SUB_Vanish( void );
	void					SUB_CallUseToggle( void );
	void					SUB_PerformFadeOut( void );
	int						ShouldToggle( USE_TYPE useType, int currentState );
	// OLD VERSION! Use the struct version
	void FireBullets( int cShots, const Vector &vecSrc, const Vector &vecDirShooting, 
		const Vector &vecSpread, float flDistance, int iAmmoType, int iTracerFreq = 4, 
		int firingEntID = -1, int attachmentID = -1, int iDamage = 0, 
		CBaseEntity *pAttacker = NULL, bool bFirstShotAccurate = false, bool bPrimaryAttack = true );
	// Method used to deal with attacks passing through triggers
	void TraceAttackToTriggers( const CTakeDamageInfo &info, const Vector& start, const Vector& end, const Vector& dir );
	// Do the bounding boxes of these two intersect?
	bool	Intersects( CBaseEntity *pOther );
	void	SetMaxHealth( int amt );
	int		GetHealth() const;
	float HealthFraction() const;

	// Ugly code to lookup all functions to make sure they are in the table when set.
#ifdef _DEBUG
	void FunctionCheck( void *pFunction, const char *name );
	ENTITYFUNCPTR TouchSet( ENTITYFUNCPTR func, char *name );
	USEPTR	UseSet( USEPTR func, char *name );
	ENTITYFUNCPTR	BlockedSet( ENTITYFUNCPTR func, char *name );
	template <typename T>
	void			SetMoveDone( T func );
#endif
	void			AppendContextToCriteria( AI_CriteriaSet& set, const char *prefix = "" );
	void			DumpResponseCriteria( void );
	// Return the IHasAttributes interface for this base entity. Removes the need for:
	//	dynamic_cast< IHasAttributes * >( pEntity );
	// Which is remarkably slow.
	// GetAttribInterface( CBaseEntity *pEntity ) in attribute_manager.h uses
	//  this function, tests for NULL, and Asserts m_pAttributes == dynamic_cast.
	inline IHasAttributes *GetHasAttributesInterfacePtr() const;

protected:

private:

public:
	// VSCRIPT
	HSCRIPT GetScriptInstance();
	bool ValidateScriptScope();
	bool CallScriptFunction( const char *pFunctionName, ScriptVariant_t *pFunctionReturn, bool bNoDelegation = false );
	void ConnectOutputToScript( const char *pszOutput, const char *pszScriptFunc );
	void DisconnectOutputFromScript( const char *pszOutput, const char *pszScriptFunc );
	void ScriptThink( );
	const char *GetScriptId();
	const char *GetScriptThinkFunc();
	HSCRIPT GetScriptScope();
	void RunPrecacheScripts( void );
	void RunOnPostSpawnScripts( void );
	HSCRIPT ScriptGetMoveParent( void );
	HSCRIPT ScriptGetRootMoveParent();
	HSCRIPT ScriptFirstMoveChild( void );
	HSCRIPT ScriptNextMovePeer( void );
	void ScriptSetSize( const Vector &mins, const Vector &maxs );
	void ScriptUtilRemove( void );
	void ScriptSetOwner( HSCRIPT hEntity );
	void ScriptSetOrigin( const Vector &v );
	void ScriptSetForward( const Vector &v );
	const Vector &ScriptGetLeft( void )
	{
		DevMsg("Using legacy GetLeftVector, which actually returns the RIGHT vector for compatibility. Do not use me! Move to GetRightVector please!\n");
		return this->ScriptGetRight();
	}
	void ScriptSetAngles( float fPitch, float fYaw, float fRoll );
    const Vector &ScriptGetAngles( void )
	{
		DevMsg("Using legacy GetAngles.\nDo not use me! Do not use me! Move to GetAbsAngles or GetLocalAngles please!\n");
		static Vector vec; QAngle qa = this->GetAbsAngles(); vec.x = qa.x; vec.y = qa.y; vec.z = qa.z; return vec;
	}
	void ScriptSetVelocity( const Vector &vecAbsVelocity )
	{
		DevMsg("Using legacy SetVelocity.\nDo not use me! Move to SetAbsVelocity please!\n");
		this->SetAbsVelocity( vecAbsVelocity );
	}
    const Vector &ScriptGetVelocity( void )
	{
		DevMsg("Using legacy GetVelocity.\nDo not use me! Do not use me! Move to GetAbsVelocity please!\n");
		return this->GetAbsVelocity();
	}
	const QAngle &ScriptEyeAngles( void );
	const QAngle &ScriptLocalEyeAngles( void );
	void ScriptTeleport( bool bSetPosition, const Vector &newPosition, bool bSetAngle, const QAngle &newAngle, bool bSetVelocity, const Vector &newVelocity );
	int ScriptGetMoveType( void )
	{
		return (int)GetMoveType();
	}
	void ScriptSetMoveType( int nMoveType, int nMoveCollide )
	{
		SetMoveType( (MoveType_t) nMoveType, (MoveCollide_t) nMoveCollide );
	}
	void ScriptSetSolid( int nSolidType )
	{
		SetSolid( (SolidType_t) nSolidType );
	}
	int ScriptGetSolid( void )
	{
		return (int)GetSolid();
	}
	HSCRIPT ScriptGetModelKeyValues( void );
	void ScriptPrecacheModel( const char *name );
	void ScriptPrecacheScriptSound( const char *name );
	bool ScriptAcceptInput( const char *pInputName, const char *pValue, HSCRIPT hActivator, HSCRIPT hCaller );
	// virtual functions used by a few classes
	// creates an entity of a specified class, by name
	static CBaseEntity *Create( const char *szName, const Vector &vecOrigin, const QAngle &vecAngles, CBaseEntity *pOwner = NULL );
	static CBaseEntity *CreateNoSpawn( const char *szName, const Vector &vecOrigin, const QAngle &vecAngles, CBaseEntity *pOwner = NULL );
	// Collision group accessors
	int				GetCollisionGroup() const;
	void			SetCollisionGroup( int collisionGroup );
	void			CollisionRulesChanged();
	const QAngle &LocalEyeAngles( void ) const;
	// NOTE: Setting the abs velocity in either space will cause a recomputation
	// in the other space, so setting the abs velocity will also set the local vel
	void			SetLocalVelocity( const Vector &vecVelocity );
	void			ApplyLocalVelocityImpulse( const Vector &vecImpulse );
	void			SetAbsVelocity( const Vector &vecVelocity );
	void			ApplyAbsVelocityImpulse( const Vector &vecImpulse );
	void			ApplyLocalAngularVelocityImpulse( const AngularImpulse &angImpulse );
	const Vector&	ScriptGetLocalAngularVelocity( void );
	void			ScriptSetLocalAngularVelocity( float pitchVel, float yawVel, float rollVel );
	const Vector&	GetLocalVelocity( ) const;
	const Vector&	GetAbsVelocity( ) const;
	// NOTE: Setting the abs velocity in either space will cause a recomputation
	// in the other space, so setting the abs velocity will also set the local vel
	void			SetLocalAngularVelocity( const QAngle &vecAngVelocity );
	const QAngle&	GetLocalAngularVelocity( ) const;
	// FIXME: While we're using (dPitch, dYaw, dRoll) as our local angular velocity
	// representation, we can't actually solve this problem
//	void			SetAbsAngularVelocity( const QAngle &vecAngVelocity );
//	const QAngle&	GetAbsAngularVelocity( ) const;
	const Vector&	GetBaseVelocity() const;
	void			SetBaseVelocity( const Vector& v );
	float			GetGravity( void ) const;
	void			SetGravity( float gravity );
	void			SetFriction( float flFriction );
 	void					SetCheckUntouch( bool check );
	bool					GetCheckUntouch() const;
	void					SetGroundEntity( CBaseEntity *ground );
	CBaseEntity				*GetGroundEntity( void );
	CBaseEntity				*GetGroundEntity( void ) const { return const_cast<CBaseEntity *>(this)->GetGroundEntity(); }
	int						GetWaterLevel() const;
	void					SetWaterLevel( int nLevel );
	int						GetWaterType() const;
	void					SetWaterType( int nType );
	void					ClearSolidFlags( void );
	void					RemoveSolidFlags( int flags );
	void					AddSolidFlags( int flags );
	bool					IsSolidFlagSet( int flagMask ) const;
	void				 	SetSolidFlags( int flags );
	bool					IsSolid() const;
	void					SetModelName( string_t name );
	model_t					*GetModel( void );
	// These methods return a *world-aligned* box relative to the absorigin of the entity.
	// This is used for collision purposes and is *not* guaranteed
	// to surround the entire entity's visual representation
	// NOTE: It is illegal to ask for the world-aligned bounds for
	// SOLID_BSP objects
	const Vector&			WorldAlignMins( ) const;
	const Vector&			WorldAlignMaxs( ) const;
	// This defines collision bounds in OBB space
	void					SetCollisionBounds( const Vector& mins, const Vector &maxs );
	Vector					ScriptGetBoundingMins( void );
	Vector					ScriptGetBoundingMaxs( void );
	Vector					ScriptGetBoundingMinsOriented( void );
	Vector					ScriptGetBoundingMaxsOriented( void );
 	const Vector&			WorldAlignSize( ) const;
	// Returns a radius of a sphere 
	// *centered at the world space center* bounding the collision representation 
	// of the entity. NOTE: The world space center *may* move when the entity rotates.
	float					BoundingRadius() const;
	bool					IsPointSized() const;
	// NOTE: Setting the abs origin or angles will cause the local origin + angles to be set also
	void					SetAbsOrigin( const Vector& origin );
	void					SetAbsAngles( const QAngle& angles );
	// Origin and angles in local space ( relative to parent )
	// NOTE: Setting the local origin or angles will cause the abs origin + angles to be set also
	void					SetLocalOrigin( const Vector& origin );
	const Vector&			GetLocalOrigin( void ) const;
	void					SetLocalAngles( const QAngle& angles );
	const QAngle&			GetLocalAngles( void ) const;
	void					SetElasticity( float flElasticity );
	float					GetElasticity( void ) const;
	void					SetShadowCastDistance( float flDistance );
	float					GetShadowCastDistance( void ) const;
	void					SetShadowCastDistance( float flDesiredDistance, float flDelay );
	float					GetLocalTime( void ) const;
	void					IncrementLocalTime( float flTimeDelta );
	float					GetMoveDoneTime( ) const;
	void					SetMoveDoneTime( float flTime );
	void					AddFlag( int flags );
	void					RemoveFlag( int flagsToRemove );
	void					ToggleFlag( int flagToToggle );
	int						GetFlags( void ) const;
	void					ClearFlags( void );
	// Sets the local position from a transform
	void					SetLocalTransform( const matrix3x4_t &localTransform );
	// See CSoundEmitterSystem
	void					EmitSound( const char *soundname, float soundtime = 0.0f, float *duration = NULL );
	void					EmitSound( const char *soundname, HSOUNDSCRIPTHANDLE& handle, float soundtime = 0.0f, float *duration = NULL );
	void					ScriptEmitSound( const char *soundname );
	void					ScriptStopSound( const char *soundname );
	float					ScriptSoundDuration( const char *soundname, const char *actormodel );
	void					StopSound( const char *soundname );
	void					StopSound( const char *soundname, HSOUNDSCRIPTHANDLE& handle );
	void					GenderExpandString( char const *in, char *out, int maxlen );
	static float GetSoundDuration( const char *soundname, char const *actormodel );
	static bool	GetParametersForSound( const char *soundname, CSoundParameters &params, char const *actormodel );
	static bool	GetParametersForSound( const char *soundname, HSOUNDSCRIPTHANDLE& handle, CSoundParameters &params, char const *actormodel );
	static void EmitSound( IRecipientFilter& filter, int iEntIndex, const char *soundname, const Vector *pOrigin = NULL, float soundtime = 0.0f, float *duration = NULL );
	static void EmitSound( IRecipientFilter& filter, int iEntIndex, const char *soundname, HSOUNDSCRIPTHANDLE& handle, const Vector *pOrigin = NULL, float soundtime = 0.0f, float *duration = NULL );
	static void StopSound( int iEntIndex, const char *soundname );
	static soundlevel_t LookupSoundLevel( const char *soundname );
	static soundlevel_t LookupSoundLevel( const char *soundname, HSOUNDSCRIPTHANDLE& handle );
	static void EmitSound( IRecipientFilter& filter, int iEntIndex, const EmitSound_t & params );
	static void EmitSound( IRecipientFilter& filter, int iEntIndex, const EmitSound_t & params, HSOUNDSCRIPTHANDLE& handle );
	static void StopSound( int iEntIndex, int iChannel, const char *pSample );
	static void EmitAmbientSound( int entindex, const Vector& origin, const char *soundname, int flags = 0, float soundtime = 0.0f, float *duration = NULL );
	// These files need to be listed in scripts/game_sounds_manifest.txt
	static HSOUNDSCRIPTHANDLE PrecacheScriptSound( const char *soundname );
	static void PrefetchScriptSound( const char *soundname );
	void VScriptPrecacheScriptSound( const char *soundname );
	// For each client who appears to be a valid recipient, checks the client has disabled CC and if so, removes them from 
	//  the recipient list.
	static void RemoveRecipientsIfNotCloseCaptioning( CRecipientFilter& filter );
	static void EmitCloseCaption( IRecipientFilter& filter, int entindex, char const *token, CUtlVector< Vector >& soundorigins, float duration, bool warnifmissing = false );
	static void	EmitSentenceByIndex( IRecipientFilter& filter, int iEntIndex, int iChannel, int iSentenceIndex, 
		float flVolume, soundlevel_t iSoundlevel, int iFlags = 0, int iPitch = PITCH_NORM,
		const Vector *pOrigin = NULL, const Vector *pDirection = NULL, bool bUpdatePositions = true, float soundtime = 0.0f );
	static bool IsPrecacheAllowed();
	static void SetAllowPrecache( bool allow );
	static bool m_bAllowPrecache;
	static bool IsSimulatingOnAlternateTicks();

public:
	// Convenience routines to init the vphysics simulation for this object.
	// This creates a static object.  Something that behaves like world geometry - solid, but never moves
	IPhysicsObject *VPhysicsInitStatic( void );
	// This creates a normal vphysics simulated object - physics determines where it goes (gravity, friction, etc)
	// and the entity receives updates from vphysics.  SetAbsOrigin(), etc do not affect the object!
	IPhysicsObject *VPhysicsInitNormal( SolidType_t solidType, int nSolidFlags, bool createAsleep, solid_t *pSolid = NULL );
	// This creates a vphysics object with a shadow controller that follows the AI
	// Move the object to where it should be and call UpdatePhysicsShadowToCurrentPosition()
	IPhysicsObject *VPhysicsInitShadow( bool allowPhysicsMovement, bool allowPhysicsRotation, solid_t *pSolid = NULL );

private:
	// called by all vphysics inits
	bool			VPhysicsInitSetup();

public:
	void			VPhysicsSwapObject( IPhysicsObject *pSwap );
	inline IPhysicsObject *VPhysicsGetObject( void ) const;
	void			VPhysicsUpdatePusher( IPhysicsObject *pPhysics );

public:

#if !defined( NO_ENTITY_PREDICTION )
	// The player drives simulation of this entity
	void					SetPlayerSimulated( CBasePlayer *pOwner );
	void					UnsetPlayerSimulated( void );
	bool					IsPlayerSimulated( void ) const;
	CBasePlayer				*GetSimulatingPlayer( void );
#endif
	// FIXME: Make these private!
	void					PhysicsCheckForEntityUntouch( void );
 	bool					PhysicsRunThink( thinkmethods_t thinkMethod = THINK_FIRE_ALL_FUNCTIONS );
	bool					PhysicsRunSpecificThink( int nContextIndex, BASEPTR thinkFunc );
	bool					PhysicsTestEntityPosition( CBaseEntity **ppEntity = NULL );
	void					PhysicsPushEntity( const Vector& push, trace_t *pTrace );
	bool					PhysicsCheckWater( void );
	void					PhysicsCheckWaterTransition( void );
	void					PhysicsStepRecheckGround();
	// Computes the water level + type
	void					UpdateWaterState();
	bool					IsEdictFree() const;
	// Computes the abs position of a point specified in local space
	void					ComputeAbsPosition( const Vector &vecLocalPosition, Vector *pAbsPosition );
	// Computes the abs position of a direction specified in local space
	void					ComputeAbsDirection( const Vector &vecLocalDirection, Vector *pAbsDirection );
	void					SetPredictionEligible( bool canpredict );

protected:
	// Invalidates the abs state of all children
	void					InvalidatePhysicsRecursive( int nChangeFlags );
	int						PhysicsClipVelocity (const Vector& in, const Vector& normal, Vector& out, float overbounce );
	void					PhysicsRelinkChildren( float dt );
	// Performs the collision resolution for fliers.
	void					PerformFlyCollisionResolution( trace_t &trace, Vector &move );
	void					ResolveFlyCollisionBounce( trace_t &trace, Vector &vecVelocity, float flMinTotalElasticity = 0.0f );
	void					ResolveFlyCollisionSlide( trace_t &trace, Vector &vecVelocity );

private:
	// Physics-related private methods
	void					PhysicsStep( void );
	void					PhysicsPusher( void );
	void					PhysicsNone( void );
	void					PhysicsNoclip( void );
	void					PhysicsStepRunTimestep( float timestep );
	void					PhysicsToss( void );
	void					PhysicsCustom( void );
	void					PerformPush( float movetime );
	// Simulation in local space of rigid children
	void					PhysicsRigidChild( void );
	// Computes the base velocity
	void					UpdateBaseVelocity( void );
	void					PhysicsDispatchThink( BASEPTR thinkFunc );
	touchlink_t				*PhysicsMarkEntityAsTouched( CBaseEntity *other );
	void					PhysicsTouch( CBaseEntity *pentOther );
	void					PhysicsStartTouch( CBaseEntity *pentOther );
	CBaseEntity				*PhysicsPushMove( float movetime );
	CBaseEntity				*PhysicsPushRotate( float movetime );
	CBaseEntity				*PhysicsCheckRotateMove( rotatingpushmove_t &rotPushmove, CBaseEntity **pPusherList, int pusherListCount );
	CBaseEntity				*PhysicsCheckPushMove( const Vector& move, CBaseEntity **pPusherList, int pusherListCount );
	int						PhysicsTryMove( float flTime, trace_t *steptrace );
	void					PhysicsCheckVelocity( void );
	void					PhysicsAddHalfGravity( float timestep );
	void					PhysicsAddGravityMove( Vector &move );
	void					CalcAbsoluteVelocity();
	void					CalcAbsoluteAngularVelocity();
	// Checks a sweep without actually performing the move
	void					PhysicsCheckSweep( const Vector& vecAbsStart, const Vector &vecAbsDelta, trace_t *pTrace );
	// Computes new angles based on the angular velocity
	void					SimulateAngles( float flFrameTime );
	void					CheckStepSimulationChanged();
	// Run regular think and latch off angle/origin changes so we can interpolate them on the server to fake simulation
	void					StepSimulationThink( float dt );

private:
	void					ComputeStepSimulationNetwork( StepSimulationData *step );

public:
	bool					UseStepSimulationNetworkOrigin( const Vector **out_v );
	bool					UseStepSimulationNetworkAngles( const QAngle **out_a );

public:
	// Add a discontinuity to a step
	bool					AddStepDiscontinuity( float flTime, const Vector &vecOrigin, const QAngle &vecAngles );
	int						GetFirstThinkTick();

private:
	// These set entity flags (EFL_*) to help optimize queries
	void					CheckHasThinkFunction( bool isThinkingHint = false );
	void					CheckHasGamePhysicsSimulation();
	bool					WillThink();
	bool					WillSimulateGamePhysics();
	// Sets/Gets the next think based on context index
	void SetNextThink( int nContextIndex, float thinkTime );
	void SetLastThink( int nContextIndex, float thinkTime );
	float GetNextThink( int nContextIndex ) const;
	int	GetNextThinkTick( int nContextIndex ) const;
	// Shot statistics
	void UpdateShotStatistics( const trace_t &tr );
	// Handle shot entering water
	bool HandleShotImpactingWater( const FireBulletsInfo_t &info, const Vector &vecEnd, ITraceFilter *pTraceFilter, Vector *pVecTracerDest );
	// Handle shot entering water
	void HandleShotImpactingGlass( const FireBulletsInfo_t &info, const trace_t &tr, const Vector &vecDir, ITraceFilter *pTraceFilter );
	// Should we draw bubbles underwater?
	bool ShouldDrawUnderwaterBulletBubbles();
	// Computes the tracer start position
	void ComputeTracerStartPosition( const Vector &vecShotSrc, Vector *pVecTracerStart );
	// Computes the tracer start position
	void CreateBubbleTrailTracer( const Vector &vecShotSrc, const Vector &vecShotEnd, const Vector &vecShotDir );
	// Changes shadow cast distance over time
	void ShadowCastDistThink( );
	// Precache model sounds + particles
	static void PrecacheModelComponents( int nModelIndex );
	static void PrecacheSoundHelper( const char *pName );

protected:

private:

private:
	void OnModelLoadComplete( const model_t* model );

protected:
	void EnableDynamicModels();

public:
	bool IsDynamicModelLoading() const;
	void SetCollisionBoundsFromModel();

public:
	void							SetSize( const Vector &vecMin, const Vector &vecMax );
	static int						PrecacheModel( const char *name );
	static bool						PrecacheSound( const char *name );
	static void						PrefetchSound( const char *name );
	void							Remove( );

private:
	// This is a random seed used by the networking code to allow client - side prediction code
	//  randon number generators to spit out the same random numbers on both sides for a particular
	//  usercmd input.
	static int						m_nPredictionRandomSeed;
	static int						m_nPredictionRandomSeedServer;
	static CBasePlayer				*m_pPredictionPlayer;

public:
	// Accessors for above
	static int						GetPredictionRandomSeed( bool bUseUnSyncedServerPlatTime = false );
	static void						SetPredictionRandomSeed( const CUserCmd *cmd );
	static CBasePlayer				*GetPredictionPlayer( void );
	static void						SetPredictionPlayer( CBasePlayer *player );
	static bool s_bAbsQueriesValid;
	// Call this when hierarchy is not completely set up (such as during Restore) to throw asserts
	// when people call GetAbsAnything. 
	static inline void SetAbsQueriesValid( bool bValid )
	{
		s_bAbsQueriesValid = bValid;
	}
	static inline bool IsAbsQueriesValid()
	{
		return s_bAbsQueriesValid;
	}
	void 			SetTruceValidForEnt( bool bTruceValidForEnt );

private:
protected:
	~CBaseEntity() override; // 0: native scalar-deleting destructor
};

class CCommand;

// Native RTTI: ICommandCallback +0, ICommandCompletionCallback +8; one slot each,
// no virtual destructor. The replacement is static to avoid a dispatch thunk.
class CEntFireAutoCompletionFunctor : public ICommandCallback, public ICommandCompletionCallback
{
public:
	CEntFireAutoCompletionFunctor() = delete;
	CEntFireAutoCompletionFunctor(const CEntFireAutoCompletionFunctor&) = delete;
	CEntFireAutoCompletionFunctor& operator=(const CEntFireAutoCompletionFunctor&) = delete;
	void CommandCallback(const CCommand& args) override;
	int CommandCompletionCallback(const char* partial, CUtlVector<CUtlString>& commands) override;
	static void CommandCallback(CEntFireAutoCompletionFunctor* thisptr, const CCommand& args);
private:
	~CEntFireAutoCompletionFunctor() = delete;
};


/* ==== ENT_FIRE (server_local.dll) ===================================================================================================================================== */
// The ent_fire command callback (ICommandCallback::CommandCallback of the
// ent_fire ConCommand). Returns without doing anything when no player issued
// the command, i.e. from the server console, a cfg file or RCON.
inline void(*v_CEntFireAutoCompletionFunctor__CommandCallback)(CEntFireAutoCompletionFunctor* thisptr, const CCommand& args);


// string_t AllocPooledString(CStringPool* pPool, const char* pszString)
inline const char*(*v_AllocPooledString)(void* pPool, const char* pszString);


inline void* g_pServerStringPool = nullptr;

inline CBaseCombatCharacter *ToBaseCombatCharacter( CBaseEntity *pEntity )
{
	if ( !pEntity )
		return NULL;

	return pEntity->MyCombatCharacterPointer();
}

inline Vector CBaseEntity::EyePosition( void ) const
{
	return const_cast<CBaseEntity*>(this)->EyePosition();
}

inline Vector	CBaseEntity::EarPosition( void ) const			// position of ears
{
	return const_cast<CBaseEntity*>(this)->EarPosition();
}




#endif // BASEENTITY_H
