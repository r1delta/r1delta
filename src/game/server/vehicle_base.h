//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef VEHICLE_BASE_H
#define VEHICLE_BASE_H
#ifdef _WIN32
#pragma once
#endif

#include "baseanimating.h"
#include "fourwheelvehiclephysics.h"

class CNPC_VehicleDriver;
class CFourWheelVehiclePhysics;
class CPropVehicleDriveable;
class CSoundPatch;
class CFourWheelServerVehicle;
struct vehicle_operatingparams_t;

// the tires are considered to be skidding if they have sliding velocity of 10 in/s or more
const float DEFAULT_SKID_THRESHOLD = 10.0f;

//-----------------------------------------------------------------------------
// Purpose: Four wheel physics vehicle server vehicle
//-----------------------------------------------------------------------------

class CUserCmd;
class IMoveHelper;
class CMoveData;
struct WeaponInventory;
enum PhysGunPickup_t : int;
enum PhysGunDrop_t : int;
enum PhysGunForce_t : int;
enum PlayerAnimEvent_e : int;

// Complete target slots/layout: local://server-vehicle-tail-declarations.json.
// The secondary interfaces have no virtual destructor.
class IPlayerPickupVPhysics
{
public:
    virtual bool OnAttemptPhysGunPickup(CBasePlayer* player, PhysGunPickup_t reason) = 0;
    virtual CBaseEntity* OnFailedPhysGunPickup(Vector physgunPosition) = 0;
    virtual void OnPhysGunPickup(CBasePlayer* player, PhysGunPickup_t reason) = 0;
    virtual void OnPhysGunDrop(CBasePlayer* player, PhysGunDrop_t reason) = 0;
    virtual bool HasPreferredCarryAnglesForPlayer(CBasePlayer* player) = 0;
    virtual QAngle PreferredCarryAngles() = 0;
    virtual bool ForcePhysgunOpen(CBasePlayer* player) = 0;
    virtual Vector PhysGunLaunchVector() = 0;
    virtual bool ShouldPuntUseLaunchForces(PhysGunForce_t reason) = 0;
    virtual Vector PhysGunLaunchVelocity(const Vector& forward, float mass) = 0;
protected:
    IPlayerPickupVPhysics() = delete;
    ~IPlayerPickupVPhysics() = default;
};

class IDrivableVehicle
{
public:
    virtual CBaseEntity* GetDriver() = 0;
    virtual void ItemPostFrame(CBasePlayer* player) = 0;
    // [INFERENCE] ItemPreFrame is a best-neighborhood semantic name, not a recovered symbol. BEHAVIORAL CALLABLE SUBSET ONLY, approved by Main through ServerGameVirtuals: all four native slot2 implementations are argument-insensitive, lifetime-free C2 00 00 return-only bodies. The original parameter list and return type are unrecoverable. This void/noarg callable subset intentionally discards incidental return-register bits; it does NOT claim an original void return or original zero parameter count. Sole bridge5CD550 tailforwards IDrivable+16 preserving arbitrary argument registers. No identified native callsite constrains original arguments.
    virtual void ItemPreFrame() = 0;
    virtual void SetupMove(CBasePlayer* player, CUserCmd* userCommand, IMoveHelper* moveHelper, CMoveData* move) = 0;
    virtual void ProcessMovement(CBasePlayer* player, CMoveData* move) = 0;
    virtual void FinishMove(CBasePlayer* player, CUserCmd* userCommand, CMoveData* move) = 0;
    virtual bool CanEnterVehicle(CBaseEntity* entity) = 0;
    virtual bool CanExitVehicle(CBaseEntity* entity) = 0;
    virtual void SetVehicleEntryAnim(bool on) = 0;
    virtual void SetVehicleExitAnim(bool on, Vector eyeExitEndpoint) = 0;
    virtual void EnterVehicle(CBaseCombatCharacter* passenger) = 0;
    virtual void PreExitVehicle(CBaseCombatCharacter* passenger, int role) = 0;
    // [INFERENCE] semantic name; native ABI proven separately.
    virtual void OnVehicleEntryFinished(CBasePlayer* player) = 0;
    virtual void ExitVehicle(int role) = 0;
    virtual bool AllowBlockedExit(CBaseCombatCharacter* passenger, int role) = 0;
    virtual bool AllowMidairExit(CBaseCombatCharacter* passenger, int role) = 0;
    virtual string_t GetVehicleScriptName() = 0;
    virtual bool PassengerShouldReceiveDamage(CTakeDamageInfo& damageInfo) = 0;
    virtual void DoAnimationEvent(PlayerAnimEvent_e event, int data) = 0;
    // [INFERENCE] semantic name; native ABI proven separately.
    virtual void UpdateAnimation(float eyeYaw, float eyePitch) = 0;
    virtual const WeaponInventory* GetWeaponInventory() const = 0;
protected:
    IDrivableVehicle() = delete;
    ~IDrivableVehicle() = default;
};
class CDefaultPlayerPickupVPhysics : public IPlayerPickupVPhysics
{
public:
    bool OnAttemptPhysGunPickup(CBasePlayer* player, PhysGunPickup_t reason) override;
    CBaseEntity* OnFailedPhysGunPickup(Vector physgunPosition) override;
    void OnPhysGunPickup(CBasePlayer* player, PhysGunPickup_t reason) override;
    void OnPhysGunDrop(CBasePlayer* player, PhysGunDrop_t reason) override;
    bool HasPreferredCarryAnglesForPlayer(CBasePlayer* player) override;
    QAngle PreferredCarryAngles() override;
    bool ForcePhysgunOpen(CBasePlayer* player) override;
    Vector PhysGunLaunchVector() override;
    bool ShouldPuntUseLaunchForces(PhysGunForce_t reason) override;
    Vector PhysGunLaunchVelocity(const Vector& forward, float mass) override;
protected:
    ~CDefaultPlayerPickupVPhysics() = default;
};

class CBaseProp : public CBaseAnimating
{
public:
    virtual bool OverridePropdata(); // primary278
    // [INFERENCE] semantic name only; native279 propdata/model spawn portion.
    virtual void SpawnPerModel(); // primary279
protected:
    ~CBaseProp() override;
private:
    // Unrepresented native entity/animation state. RTTI proves the pickup
    // interface begins at +2672; these are bytes of object state, not vptrs.
    byte m_nativeEntityState[2672 - sizeof(CBaseAnimating)];
};
static_assert(sizeof(CBaseProp) == 2672);
//-----------------------------------------------------------------------------
// Purpose: Base class for four wheel physics vehicles
//-----------------------------------------------------------------------------
class CPropVehicle : public CBaseProp, public CDefaultPlayerPickupVPhysics
{
public:
	CPropVehicle() = delete;
	CPropVehicle(const CPropVehicle&) = delete;
	CPropVehicle& operator=(const CPropVehicle&) = delete;

	void SetVehicleType( uint32 nVehicleType )			{ m_nVehicleType = nVehicleType; }
	uint32 GetVehicleType( void )							{ return m_nVehicleType; }

	CFourWheelVehiclePhysics *GetPhysics( void ) { return &m_VehiclePhysics; }
	CBasePlayer		*HasPhysicsAttacker( float dt );

	Vector GetSmoothedVelocity( void );	//Save and update our smoothed velocity for prediction

    virtual void DampenEyePosition(Vector& vehicleEyePosition, QAngle& vehicleEyeAngles); // primary280
	// Upright strength of the controller (angular limit)
    virtual float GetUprightStrength(); // primary281
    virtual float GetUprightTime(); // primary282
    void OnPhysGunPickup(CBasePlayer* player, PhysGunPickup_t reason) override; // pickup2
	static void Spawn(CPropVehicle* pVehicle);

	// Inputs
	void InputThrottle( inputdata_t &inputdata );
	void InputSteering( inputdata_t &inputdata );
	void InputAction( inputdata_t &inputdata );
	void InputHandBrakeOn( inputdata_t &inputdata );
	void InputHandBrakeOff( inputdata_t &inputdata );

		
protected:
	// engine sounds
	void SoundInit();
	void SoundShutdown();
	void SoundUpdate( const vehicle_operatingparams_t &params, const vehicleparams_t &vehicle );
	void CalcWheelData( vehicleparams_t &vehicle );
	void ResetControls();
	

protected:
	CFourWheelVehiclePhysics		m_VehiclePhysics;
	uint32							m_nVehicleType;
	string_t						m_vehicleScript;


private:
	Vector							m_vecSmoothedVelocity;

	CBaseHandle						m_hPhysicsAttacker;

	float							m_flLastPhysicsInfluenceTime;
protected:
	~CPropVehicle() override;
};
static_assert(sizeof(CPropVehicle) == 3064);

//=============================================================================
// NPC Passenger Carrier interface

class INPCPassengerCarrier
{
public:
	virtual bool	NPC_CanEnterVehicle( CAI_BaseNPC *pPassenger, bool bCompanion ) = 0;
	virtual bool	NPC_CanExitVehicle( CAI_BaseNPC *pPassenger, bool bCompanion ) = 0;
	virtual bool	NPC_AddPassenger( CAI_BaseNPC *pPassenger, string_t strRoleName, int nSeatID ) = 0;
	virtual bool	NPC_RemovePassenger( CAI_BaseNPC *pPassenger ) = 0;
	virtual void	NPC_FinishedEnterVehicle( CAI_BaseNPC *pPassenger, bool bCompanion ) = 0;
	virtual void	NPC_FinishedExitVehicle( CAI_BaseNPC *pPassenger, bool bCompanion ) = 0;
};

//-----------------------------------------------------------------------------
// Purpose: Drivable four wheel physics vehicles
//-----------------------------------------------------------------------------
class CPropVehicleDriveable : public CPropVehicle, public IDrivableVehicle, public INPCPassengerCarrier
{
public:
    virtual void CreateServerVehicle(); // primary283
    virtual void VehicleAngleVectors(const QAngle& angles, Vector* forward, Vector* right, Vector* up); // primary284
	// Driving Button handling
    virtual void DriveVehicle(float frameTime, CUserCmd* userCommand, int buttonsDown, int buttonsReleased); // primary285
    virtual bool IsOverturned(); // primary286
    virtual bool IsVehicleBodyInWater(); // primary287
    virtual bool ShouldThink(); // primary288
    CBaseEntity* GetDriver() override;
    void ItemPostFrame(CBasePlayer* player) override;
    // [INFERENCE] ItemPreFrame is a best-neighborhood semantic name, not a recovered symbol. BEHAVIORAL CALLABLE SUBSET ONLY, approved by Main through ServerGameVirtuals: all four native slot2 implementations are argument-insensitive, lifetime-free C2 00 00 return-only bodies. The original parameter list and return type are unrecoverable. This void/noarg callable subset intentionally discards incidental return-register bits; it does NOT claim an original void return or original zero parameter count. Sole bridge5CD550 tailforwards IDrivable+16 preserving arbitrary argument registers. No identified native callsite constrains original arguments.
    void ItemPreFrame() override;
    void SetupMove(CBasePlayer* player, CUserCmd* userCommand, IMoveHelper* moveHelper, CMoveData* move) override;
    void ProcessMovement(CBasePlayer* player, CMoveData* move) override;
    void FinishMove(CBasePlayer* player, CUserCmd* userCommand, CMoveData* move) override;
    bool CanEnterVehicle(CBaseEntity* entity) override;
    bool CanExitVehicle(CBaseEntity* entity) override;
    void SetVehicleEntryAnim(bool on) override;
    void SetVehicleExitAnim(bool on, Vector eyeExitEndpoint) override;
    void EnterVehicle(CBaseCombatCharacter* passenger) override;
    void PreExitVehicle(CBaseCombatCharacter* passenger, int role) override;
    // [INFERENCE] semantic name, target ABI separately proven.
    void OnVehicleEntryFinished(CBasePlayer* player) override;
    void ExitVehicle(int role) override;
    bool AllowBlockedExit(CBaseCombatCharacter* passenger, int role) override;
    bool AllowMidairExit(CBaseCombatCharacter* passenger, int role) override;
    string_t GetVehicleScriptName() override;
    bool PassengerShouldReceiveDamage(CTakeDamageInfo& damageInfo) override;
    void DoAnimationEvent(PlayerAnimEvent_e event, int data) override;
    // [INFERENCE] semantic name, target ABI separately proven.
    void UpdateAnimation(float eyeYaw, float eyePitch) override;
    const WeaponInventory* GetWeaponInventory() const override;
    bool NPC_CanEnterVehicle(CAI_BaseNPC* passenger, bool companion) override;
    bool NPC_CanExitVehicle(CAI_BaseNPC* passenger, bool companion) override;
    bool NPC_AddPassenger(CAI_BaseNPC* passenger, string_t roleName, int seatId) override;
    bool NPC_RemovePassenger(CAI_BaseNPC* passenger) override;
    void NPC_FinishedEnterVehicle(CAI_BaseNPC* passenger, bool companion) override;
    void NPC_FinishedExitVehicle(CAI_BaseNPC* passenger, bool companion) override;
	static void Think(CPropVehicleDriveable* pVehicle);
	static bool ExitPassenger(CBaseEntity* pVehicle, CBaseCombatCharacter* pPassenger,
		const Vector* pExitPoint, const QAngle* pExitAngles);
	static bool IsFourWheelVehicle(const IServerVehicle* pVehicle);
	void FinishEntryExitAnim();
	// Inputs
	void	InputLock( inputdata_t &inputdata );
	void	InputUnlock( inputdata_t &inputdata );
	void	InputTurnOn( inputdata_t &inputdata );
	void	InputTurnOff( inputdata_t &inputdata );

	// Locals
	void	ResetUseKey( CBasePlayer *pPlayer );

	// Driving
	void	DriveVehicle( CBasePlayer *pPlayer, CUserCmd *ucmd );	// Player driving entrypoint
	// Engine handling
	void	StartEngine( void );
	static void TurnOn(CPropVehicleDriveable* pVehicle);
	void	StopEngine( void );
	bool	IsEngineOn( void );
protected:
    ~CPropVehicleDriveable() override;
	bool HasGun();
	void DestroyServerVehicle();
public:
	bool IsEnterAnimOn( void );
	bool IsExitAnimOn( void );
	const Vector &GetEyeExitEndpoint( void );
private:
    CFourWheelServerVehicle* m_pServerVehicle; // +3080
    // Native outputs/player/engine state +3088..3367; exact datamap field
    // offsets/types are recorded in the evidence, including forcedExit +3360.
    byte m_nativeDriveableState[280];
};
static_assert(sizeof(CPropVehicleDriveable) == 3368);




#endif // VEHICLE_BASE_H
