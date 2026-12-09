//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Client-side CBasePlayer.
//
//			- Manages the player's flashlight effect.
//
//=============================================================================//

#ifndef C_BASEPLAYER_H
#define C_BASEPLAYER_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "c_basecombatcharacter.h"

class C_BaseCombatWeapon;
class C_BaseViewModel;
class C_FuncLadder;
class CFlashlightEffect;
class C_EconWearable;
class CSteamID;
class CUserCmd;
struct fogparams_t;
struct surfacedata_t;
enum PLAYER_ANIM : int;
enum PlayerAnimEvent_e : int;
enum PlayerRenderMode_t : int;
enum stepsoundtimes_t : int;


class C_PredictionError
{
public:
	float	time;
	Vector	error;
};

#define CHASE_CAM_DISTANCE_MIN	16.0f
#define CHASE_CAM_DISTANCE_MAX	96.0f
#define WALL_OFFSET				6.0f



//-----------------------------------------------------------------------------
// Purpose: Base Player class
//-----------------------------------------------------------------------------
class C_BasePlayer : public C_BaseCombatCharacter
{
public:
	C_BasePlayer() = delete;
	C_BasePlayer(const C_BasePlayer&) = delete;
	C_BasePlayer& operator=(const C_BasePlayer&) = delete;

	static constexpr size_t PrimaryVirtualCount = 349;

	unsigned int PhysicsSolidMaskForEntity() const override;

	virtual bool	GetSteamID( CSteamID *pID );
	virtual void OnRodeoStart();
	virtual void CreateCockpitIfNecessary();
	virtual bool IsStanding() const;
	virtual bool IsCrouched() const;
	virtual float GetFlashlightPowerDrainScale();
	virtual void CalcView(Vector& origin, QAngle& angles, float& fov);
	virtual void		CalcViewModelView( const Vector& eyeOrigin, const QAngle& eyeAngles);
	virtual C_BaseCombatCharacter* ActivePlayerCombatCharacter();
	virtual bool CreateMove(float inputSampleTime, CUserCmd* command, bool firstTimePredicted);
	virtual void	PlayerUse( void );
	virtual bool CanPickupObject(C_BaseEntity* object, float massLimit, float sizeLimit);
	virtual float GetHeldObjectMass(IPhysicsObject* physics);
	virtual void ForceDropOfCarriedPhysObjects();
	virtual IRagdoll* GetRepresentativeRagdoll() const;
	virtual void	TeamChange( int iNewTeam );
	virtual const char* GetFlashlightTextureName() const;
	virtual float GetFlashlightFOV() const;
	virtual float GetFlashlightFarZ() const;
	virtual float GetFlashlightLinearAtten() const;
	virtual bool CastsFlashlightShadows() const;
	virtual C_BaseCombatWeapon	*GetActiveWeaponForSelection( void );
	virtual bool				IsOverridingViewmodel( void );
	virtual int DrawOverriddenViewmodel(C_BaseViewModel* viewModel, const RenderViewSetup* view, int flags, const RenderableInstance_t& instance);
	virtual float				GetDefaultAnimSpeed( void );
	virtual bool PlayerShouldReceiveProjectedTextures(int flags);
	virtual void				ThirdPersonSwitch( bool bThirdperson );
	virtual const Vector& GetStandHullMin() const;
	virtual const Vector& GetStandHullMax() const;
	virtual const Vector& GetDuckHullMin() const;
	virtual const Vector& GetDuckHullMax() const;
	virtual bool				CanSetSoundMixer( void );
	virtual C_BaseEntity* GetSoundscapeListener();
	virtual bool IsFollowingPhysics();
	virtual bool ShouldCollideWithPhysicsObject(C_BaseEntity* entity);
	virtual void				PreThink( void );
	virtual void				PostThink( void );
	virtual void				ItemPreFrame( void );
	virtual void				ItemPostFrame( void );
	virtual Vector			GetAutoaimVector( float flScale );
	virtual void SelectItem(const char* classname);
	virtual void				UpdateClientData( void );
	virtual void PreUpdateClientSideAnimation();
	virtual void PostUpdateClientSideAnimation();
	virtual float				GetFOV( void );
	virtual int GetDefaultFOV();
	virtual int GetMinFOV();
	virtual const Vector& GetPlayerMins() const;
	virtual const Vector& GetPlayerMaxs() const;
	virtual void UpdateCollisionBounds();
	virtual C_BaseEntity* GetPlayerViewEntity();
	virtual void			SetAnimation( PLAYER_ANIM playerAnim );
	virtual void DoAnimationEvent(PlayerAnimEvent_e event, int data);
	virtual void PlayPlayerJingle();
	virtual void UpdateStepSound( surfacedata_t *psurface, const Vector &vecOrigin, const Vector &vecVelocity  );
	virtual void PlayStepSound(surfacedata_t* surface, float volume);
	virtual void SetStepSoundTime(stepsoundtimes_t stepSound, const Vector& velocity);
	virtual void ExitLadder();
	virtual void OnZiplineStart();
	virtual void OnZiplineEnd();
	virtual fogparams_t* GetFogParams();
	virtual fogparams_t* GetSkyboxFogParams();
	virtual PlayerRenderMode_t GetPlayerRenderMode(int slot);
	virtual void SetLocalViewAngles( const QAngle &viewAngles );
	virtual void OnVehicleStart();
	virtual void OnVehicleEnd();
	virtual float GetFallVelocity( void );

	static C_BasePlayer* GetLocalPlayer(int nSplitScreenSlot = -1);
	// Explicit command slot: distinct from the view/local-player table.
	static C_BasePlayer* GetCommandPlayer(int nSplitScreenSlot);
	bool IsWallRunning() const;
	bool IsZiplining() const;
	bool UsingStandardWeaponsInVehicle();
	int GetTraversalActivity() const { return *reinterpret_cast<const int*>(reinterpret_cast<const byte*>(this) + 0x2DFC); }
	int GetPlayerSettingsIndex() const
	{
		const byte* const player = reinterpret_cast<const byte*>(this);
		const int index = *reinterpret_cast<const int*>(player + 0x2B10);
		return index >= 0 ? index : *reinterpret_cast<const int*>(player + 0x2B00);
	}
	C_BaseViewModel* GetViewModel(int index);

	// OnDataChanged receives the native IClientNetworkable subobject (+16).
	static void OnDataChanged(IClientNetworkable* networkable, DataUpdateType_t type);

	// Explicit receivers preserve the native entries without virtual dispatch thunks.
	static bool CreateMove(C_BasePlayer* player, float inputSampleTime, CUserCmd* command, bool firstTimePredicted);
	static void CalcVehicleView(C_BasePlayer* player, void* unused, Vector* origin, QAngle* angles, float* fov);
	static void CalcPlayerView(C_BasePlayer* player, Vector* origin, QAngle* angles, float* fov);

	CUserCmd*& GetMovementCurrentCommand() { return *reinterpret_cast<CUserCmd**>(reinterpret_cast<byte*>(this) + 0x3278); }
	int& GetMovementJumpCount() { return *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x26EC); }
	float& GetMovementJumpPower() { return *reinterpret_cast<float*>(reinterpret_cast<byte*>(this) + 0x26F4); }
	uint32& GetMovementWeaponPermission() { return *reinterpret_cast<uint32*>(reinterpret_cast<byte*>(this) + 0x2428); }
	int& GetMovementDuckState() { return *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x2DAC); }
	int& GetMovementDuckTimer() { return *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x26E4); }
	byte& GetMovementCrouchToggle() { return *reinterpret_cast<byte*>(reinterpret_cast<byte*>(this) + 0x2748); }
	int& GetMovementStance() { return *reinterpret_cast<int*>(reinterpret_cast<byte*>(this) + 0x2744); }
	Vector& GetMovementGravityUp() { return *reinterpret_cast<Vector*>(reinterpret_cast<byte*>(this) + 0x2DB4); }
	float& GetMovementSurfaceFriction() { return *reinterpret_cast<float*>(reinterpret_cast<byte*>(this) + 0x3998); }
	Vector& GetMovementWallNormal() { return *reinterpret_cast<Vector*>(reinterpret_cast<byte*>(this) + 0x359C); }
	float& GetMovementWaterJump() { return *reinterpret_cast<float*>(reinterpret_cast<byte*>(this) + 0x2D2C); }
	void SetMovementJumpCount(int count) { GetMovementJumpCount() = count; }
	void SetMovementJumpPower(float power) { GetMovementJumpPower() = power; }

protected:
	~C_BasePlayer() override;
};

// C_BasePlayer fields behind the RecvProps of DT_BasePlayer (RecvTable setup
// at client.dll 0x101200) that carry them.
constexpr ptrdiff_t CLIENT_PLAYER_RANK_OFFSET = 0x2EC4;            // "m_iBonusProgress", the rank SetRank sets
constexpr ptrdiff_t CLIENT_PLAYER_BURN_CARD_INDEX_OFFSET = 0x2D24; // "m_ladderSurfaceProps"
constexpr ptrdiff_t CLIENT_PLAYER_GENERATION_OFFSET = 0x3654;      // "m_generation", int
constexpr ptrdiff_t CLIENT_PLAYER_PLAYING_RANKED_OFFSET = 0x365C;  // "m_isPlayingRanked", bool


//-----------------------------------------------------------------------------
// Inline methods
//-----------------------------------------------------------------------------
inline C_BasePlayer *ToBasePlayer( C_BaseEntity *pEntity )
{
	if ( !pEntity || !pEntity->IsPlayer() )
		return NULL;

#if _DEBUG
	Assert( dynamic_cast<C_BasePlayer *>( pEntity ) != NULL );
#endif

	return static_cast<C_BasePlayer *>( pEntity );
}


#endif // C_BASEPLAYER_H
