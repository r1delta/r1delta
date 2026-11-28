//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//===========================================================================//

#ifndef PLAYER_H
#define PLAYER_H
#ifdef _WIN32
#pragma once
#endif

#include "basecombatcharacter.h"
#include "tier0/platform.h"


// Info about last 20 or so updates to the
class CPlayerCmdInfo
{
public:
	CPlayerCmdInfo() : 
	  m_flTime( 0.0f ), m_nNumCmds( 0 ), m_nDroppedPackets( 0 )
	{
	}

	// realtime of sample
	float		m_flTime;
	// # of CUserCmds in this update
	int			m_nNumCmds;
	// # of dropped packets on the link
	int			m_nDroppedPackets;
};

class CPlayerSimInfo
{
public:
	CPlayerSimInfo() : 
	  m_flTime( 0.0f ), m_nNumCmds( 0 ), m_nTicksCorrected( 0 ), m_flFinalSimulationTime( 0.0f ), m_flGameSimulationTime( 0.0f ), m_flServerFrameTime( 0.0f ), m_vecAbsOrigin( 0, 0, 0 )
	{
	}

	// realtime of sample
	float		m_flTime;
	// # of CUserCmds in this update
	int			m_nNumCmds;
	// If clock needed correction, # of ticks added/removed
	int			m_nTicksCorrected; // +ve or -ve
	// player's m_flSimulationTime at end of frame
	float		m_flFinalSimulationTime;
	float		m_flGameSimulationTime;
	// estimate of server perf
	float		m_flServerFrameTime;  
	Vector		m_vecAbsOrigin;
};
//-----------------------------------------------------------------------------
// Forward declarations: 
//-----------------------------------------------------------------------------
class CBaseCombatWeapon;
class CBaseViewModel;
class CTeam;
class IPhysicsPlayerController;
class IServerVehicle;
class CUserCmd;
class CFuncLadder;
class CNavArea;
class CHintSystem;
class CAI_Expresser;
class CVoteController;

#if defined USES_ECON_ITEMS
class CEconWearable;
#endif // USES_ECON_ITEMS

// for step sounds
struct surfacedata_t;

// !!!set this bit on guns and stuff that should never respawn.
#define	SF_NORESPAWN	( 1 << 30 )

//
// Player PHYSICS FLAGS bits
//
enum PlayerPhysFlag_e
{
	PFLAG_DIROVERRIDE	= ( 1<<0 ),		// override the player's directional control (trains, physics gun, etc.)
	PFLAG_DUCKING		= ( 1<<1 ),		// In the process of ducking, but totally squatted yet
	PFLAG_USING			= ( 1<<2 ),		// Using a continuous entity
	PFLAG_OBSERVER		= ( 1<<3 ),		// player is locked in stationary cam mode. Spectators can move, observers can't.
	PFLAG_VPHYSICS_MOTIONCONTROLLER = ( 1<<4 ),	// player is physically attached to a motion controller
	PFLAG_GAMEPHYSICS_ROTPUSH = (1<<5), // game physics did a rotating push that we may want to override with vphysics

	// If you add another flag here check that you aren't 
	// overwriting phys flags in the HL2 of TF2 player classes
};

//
// generic player
//
//-----------------------------------------------------
//This is Half-Life player entity
//-----------------------------------------------------
#define CSUITPLAYLIST	4		// max of 4 suit sentences queued up at any time
#define	SUIT_REPEAT_OK		0

#define SUIT_NEXT_IN_30SEC	30
#define SUIT_NEXT_IN_1MIN	60
#define SUIT_NEXT_IN_5MIN	300
#define SUIT_NEXT_IN_10MIN	600
#define SUIT_NEXT_IN_30MIN	1800
#define SUIT_NEXT_IN_1HOUR	3600

#define CSUITNOREPEAT		32

#define TEAM_NAME_LENGTH	16

// constant items
#define ITEM_HEALTHKIT		1
#define ITEM_BATTERY		4

#define AUTOAIM_2DEGREES  0.0348994967025
#define AUTOAIM_5DEGREES  0.08715574274766
#define AUTOAIM_8DEGREES  0.1391731009601
#define AUTOAIM_10DEGREES 0.1736481776669
#define AUTOAIM_20DEGREES 0.3490658503989

// useful cosines
#define DOT_1DEGREE   0.9998476951564
#define DOT_2DEGREE   0.9993908270191
#define DOT_3DEGREE   0.9986295347546
#define DOT_4DEGREE   0.9975640502598
#define DOT_5DEGREE   0.9961946980917
#define DOT_6DEGREE   0.9945218953683
#define DOT_7DEGREE   0.9925461516413
#define DOT_8DEGREE   0.9902680687416
#define DOT_9DEGREE   0.9876883405951
#define DOT_10DEGREE  0.9848077530122
#define DOT_15DEGREE  0.9659258262891
#define DOT_20DEGREE  0.9396926207859
#define DOT_25DEGREE  0.9063077870367
#define DOT_30DEGREE  0.866025403784
#define DOT_45DEGREE  0.707106781187
enum
{
	VPHYS_WALK = 0,
	VPHYS_CROUCH,
	VPHYS_NOCLIP,
};


enum PlayerConnectedState
{
	PlayerConnected,
	PlayerDisconnecting,
	PlayerDisconnected,
};


class CBasePlayer;


class KeyValues;
class CFogController;
class CUserCmd;
class IMoveHelper;
struct CAI_Node;
class CAI_Link;
struct surfacedata_t;
enum stepsoundtimes_t : int;
enum PLAYER_ANIM : int;
enum PlayerAnimEvent_e : int;
enum NodeType_e : int;
class CPlayerState;
class IPlayerInfo;
class IBotController;
class CCommandContext;
class CPhysCollide;
class CSteamID;
class CEconWearable;
struct audioparams_t;
struct autoaim_params_t;

// [INFERENCE] Semantic names (effective ABI is target-derived): 400 flashlight
// drain scale; 403 physics post-think; 435 respawn; 450/451/452 suit-power
// damage/kill notifications; 467/468/469/470 standing/duck hull bounds; 473 FOV
// minimum; 476/477 ammo notifications; 478 initial armor value.
// Complete per-slot provenance: local://server-player-tail-declarations.json.
class CBasePlayer : public CBaseCombatCharacter
{
public:
	DECLARE_CLASS( CBasePlayer, CBaseCombatCharacter );
	DECLARE_DATADESC();
	CBasePlayer() = delete;
	CBasePlayer(const CBasePlayer&) = delete;
	CBasePlayer& operator=(const CBasePlayer&) = delete;

	virtual void CreateViewModel(int viewmodelIndex); // 392
	virtual void DestroyViewModels(); // 393
	// Shared between client and server.
	virtual void SharedSpawn(); // 394
	virtual void ForceRespawn(); // 395
	virtual void InitialSpawn(); // 396
	virtual void ShowViewPortPanel(const char* name, bool show, KeyValues* data); // 397
	virtual void PlayerDeathThink(); // 398
	virtual void Duck(); // 399
	virtual float GetFlashlightPowerDrainScale(); // 400
	virtual void PreThink(); // 401
	virtual void PostThink(); // 402
	virtual void PostThinkVPhysics(const Vector& oldOrigin); // 403
	virtual void DamageEffect(float damage, int damageType); // 404
	virtual void OnDamagedByExplosion(const CTakeDamageInfo& info); // 405
	virtual bool ShouldFadeOnDeath(); // 406
	virtual bool IsFakeClient() const; // 407
	virtual const char* GetCharacterDisplayName(); // 408
	// uses local player
	virtual const Vector& GetPlayerMins() const; // 409
	// uses local player
	virtual const Vector& GetPlayerMaxs() const; // 410
	virtual void UpdateCollisionBounds(); // 411
	virtual void NoClipStateChanged(); // 412
	virtual void PackDeadPlayerItems(); // 413
	virtual void RemoveAllItems(bool removeSuit); // 414
	virtual CBaseCombatCharacter* ActivePlayerCombatCharacter(); // 415
	virtual void SelectItem(const char* className); // 416
	virtual bool HasUnlockableWeapons(int unlockableIndex); // 417
	// JOHN:  sends custom messages if player HUD data has changed  (eg health, ammo)
	virtual void UpdateClientData(); // 418
	virtual void UpdateBattery(); // 419
	virtual void RumbleEffect(unsigned char index, unsigned char rumbleData, unsigned char rumbleFlags); // 420
	virtual void ExitLadder(); // 421
	virtual surfacedata_t* GetLadderSurface(const Vector& origin); // 422
	virtual bool IsIlluminatedByFlashlight(CBaseEntity* entity, float* returnDot); // 423
	virtual void SetStepSoundTime(stepsoundtimes_t stepSoundTime, const Vector& velocity); // 424
	virtual void DeathSound(const CTakeDamageInfo& info); // 425
	virtual void SetFogController(CFogController* controller); // 426
	virtual CBaseEntity* GetSoundscapeListener(); // 427
	virtual void SetAnimation(PLAYER_ANIM playerAnim); // 428
	virtual void OnMainActivityComplete(Activity newActivity, Activity oldActivity); // 429
	virtual void OnMainActivityInterrupted(Activity newActivity, Activity oldActivity); // 430
	virtual void DoAnimationEvent(PlayerAnimEvent_e event, int data); // 431
	// custom player functions
	virtual void ImpulseCommands(); // 432
	virtual void CheatImpulseCommands(int impulse); // 433
	virtual bool ClientCommand(const CCommand& args); // 434
	virtual void RespawnPlayer(); // 435
	virtual void CreateCorpse(); // 436
	virtual CBaseEntity* EntSelectSpawnPoint(); // 437
	virtual bool GetInVehicle(IServerVehicle* vehicle, int role); // 438
	virtual void LeaveVehicle(const Vector& exitPoint, const QAngle& exitAngles); // 439
	// override these for 
	virtual void OnVehicleStart(); // 440
	virtual void OnVehicleEnd(Vector& playerDestination); // 441
	virtual void ItemPostFrame(); // 442
	virtual void CheckTrainUpdate(); // 443
	virtual void PlayerUse(); // 444
	virtual void PlayUseDenySound(); // 445
	virtual CBaseEntity* FindUseEntity(bool useAlternate); // 446
	virtual void PickupObject(CBaseEntity* object, bool limitMassAndSize); // 447
	virtual void ForceDropOfCarriedPhysObjects(CBaseEntity* onlyIfHoldingThis); // 448
	virtual float GetHeldObjectMass(IPhysicsObject* heldObject); // 449
	virtual void SuitPower_OnTakeDamage(float damage); // 450
	virtual void SuitPower_OnGiveDamage(float damage); // 451
	virtual void SuitPower_OnKill(); // 452
	// Forces all client .dll specific data to be resent to client.
	virtual void ForceClientDllUpdate(); // 453
	virtual void ProcessUsercmds(CUserCmd* commands, int numCommands, int totalCommands, int droppedPackets, bool paused); // 454
	// Run a user command. The default implementation calls ::PlayerRunCommand. In TF, this controls a vehicle if
	// the player is in one.
	virtual void PlayerRunCommand(CUserCmd* command, IMoveHelper* moveHelper); // 455
	// Team Handling
	virtual bool ChangeTeam(int team, bool autoTeam, bool silent); // 456
	virtual bool EnsureSplitScreenTeam(); // 457
	virtual void ForceChangeTeam(int team); // 458
	virtual bool IsFollowingPhysics(); // 459
	virtual void InitVCollision(const Vector& absOrigin, const Vector& absVelocity); // 460
	virtual void UpdatePhysicsShadowToCurrentPosition(); // 461
	virtual bool IsRideablePhysics(CBaseEntity* groundEntity); // 462
	// Round gamerules
	virtual bool IsReadyToPlay(); // 463
	virtual bool IsReadyToSpawn(); // 464
	virtual bool ShouldGainInstantSpawn(); // 465
	virtual void ResetPerRoundStats(); // 466
	virtual const Vector& GetStandHullMin() const; // 467
	virtual const Vector& GetStandHullMax() const; // 468
	virtual const Vector& GetDuckHullMin() const; // 469
	virtual const Vector& GetDuckHullMax() const; // 470
	virtual CBaseEntity* GetUseEntity(); // 471
	virtual void CommitSuicideWithForce(const Vector& force, bool explode, bool forceSuicide); // 472
	virtual int GetMinFOV(); // 473
	virtual void EquipSuit(bool playEffects); // 474
	virtual void RemoveSuit(); // 475
	virtual void NetworkStateChanged_m_iAmmo_Value(void* changedValue); // 476 [INFERENCE] Ammo notification identity.
	virtual void NetworkStateChanged_m_iAmmo_All(); // 477 [INFERENCE] Ammo notification identity.
	virtual int GetSpawnArmorValue(); // 478 [INFERENCE] Initial armor value provider.
	virtual void UpdateTonemapController(); // 479
	virtual void NetworkStateChanged_m_ArmorValue_Value(void* changedValue); // 480
	virtual void NetworkStateChanged_m_ArmorValue_All(); // 481
	virtual CBaseEntity* FindEntityClassForward(const char* className); // 482
	virtual CBaseEntity* FindEntityForward(); // 483
	virtual CBaseEntity* FindPickerEntityClass(const char* className); // 484
	virtual CBaseEntity* FindPickerEntity(int entityType); // 485
	virtual CAI_Node* FindPickerAINode(NodeType_e nodeType); // 486
	virtual CAI_Link* FindPickerAILink(); // 487

	using CBaseCombatCharacter::ChangeTeam;
	using CBaseCombatCharacter::PhysicsSimulate;
	using CBaseCombatCharacter::UpdatePhysicsShadowToCurrentPosition;

	CBaseEntity* FindInitialObserverTarget(bool bReverse);
	// returns next/prev player to follow or NULL
	CBaseEntity* FindNextObserverTarget(bool bReverse, bool* pbWrapped);
	unsigned int DetermineSimulationTicks(void* pCommandContext);
	// Physics simulation (player executes it's usercmd's here)
	static void PhysicsSimulate(CBasePlayer* thisptr);
	int GetRank();
	void SetRank(int nRank);
	int GetLevel();
	void AddXP(int nXP);
	void SetGeneration(int nGen);
	void SetIsPlayingRanked(bool bRanked);
	void SetActiveBurnCardIndex(int nIndex);
	int GetActiveBurnCardIndex();
	unsigned long long GetPlatformUserId();
	void Script_XPChanged();
	void Script_GenChanged();
	CBaseEntity* GetPartyLeader();
public:

protected:
	static edict_t *s_PlayerEdict;

public:
	// IPlayerInfo passthrough (because we can't do multiple inheritance)
	IPlayerInfo *GetPlayerInfo();
	IBotController *GetBotController();
	void					SetBodyPitch( float flPitch );
	static CBasePlayer		*CreatePlayer( const char *className, edict_t *ed );
	CBaseViewModel			*GetViewModel( int viewmodelindex = 0, bool bObserverOK = true );
	void					HideViewModels( void );
	CPlayerState			*PlayerData( void );
	void					LockPlayerInPlace( void );
	void					UnlockPlayer( void );
	void					DoImpactEffect( trace_t &tr, int nDamageType );

#if !defined( NO_ENTITY_PREDICTION )
	void					AddToPlayerSimulationList( CBaseEntity *other );
	void					RemoveFromPlayerSimulationList( CBaseEntity *other );
	void					SimulatePlayerSimulatedEntities( void );
	void					ClearPlayerSimulationList( void );
#endif
	// Forces processing of usercmds (e.g., even if game is paused, etc.)
	void					ForceSimulation();
	// Process new user settings from the engine
	void					ClientSettingsChanged();
	bool					ShouldTakeDamageInCommentaryMode( const CTakeDamageInfo &inputInfo );
	void					PauseBonusProgress( bool bPause = true );
	void					SetBonusProgress( int iBonusProgress );
	void					SetBonusChallenge( int iBonusChallenge );
	int						GetBonusProgress() const;
	int						GetBonusChallenge() const;
	const QAngle			&EyeAngles( );
	void					EyePositionAndVectors( Vector *pPosition, Vector *pForward, Vector *pRight, Vector *pUp );
	void					EyeVectors( Vector *pForward, Vector *pRight = NULL, Vector *pUp = NULL );
	void					CacheVehicleView( void );
	// Sets the view angles
	void					SnapEyeAngles( const QAngle &viewAngles );
	bool					IsHLTV( void ) const;
	bool					IsReplay( void ) const;
	// Get the client index (entindex-1).
	int						GetClientIndex();
	// returns the player name
	const char *			GetPlayerName();
	void					SetPlayerName( const char *name );
	int						GetUserID() const;
	const char *			GetNetworkIDString();
	void					VelocityPunch( const Vector &vecForce );
	void					ViewPunch( const QAngle &angleOffset );
	void					ViewPunchReset( float tolerance = 0 );
	void					ShowViewModel( bool bShow );
	void					ShowCrosshair( bool bShow );
	bool					ScriptIsPlayerNoclipping( void );
	void					SetForceLocalDraw( bool bForceLocalDraw );
	bool					GetForceLocalDraw( void );
	// View model prediction setup
	void					CalcView( Vector &eyeOrigin, QAngle &eyeAngles, float &zNear, float &zFar, float &fov );
	// Handle view smoothing when going up stairs
	void					SmoothViewOnStairs( Vector& eyeOrigin );
	void					CalcViewRoll( QAngle& eyeAngles );
	bool					IsDead() const;
	bool					HasPhysicsFlag( unsigned int flag );
	void					Weapon_DropSlot( int weaponSlot );
	CBaseCombatWeapon		*GetLastWeapon( void );
	bool					HasAnyAmmoOfType( int nAmmoIndex );
	bool					IsOnLadder( void );
	void					UpdatePlayerSound ( void );
	void					SetWeaponAnimType( const char *szExtention );
	void					NotifySinglePlayerGameEnding();
	bool					IsSinglePlayerGameEnding();
	bool					HandleVoteCommands( const CCommand &args );
			bool			CanEnterVehicle( IServerVehicle *pVehicle, int nRole );
	int						GetVehicleAnalogControlBias();
	void					SetVehicleAnalogControlBias( int bias );
	bool					UsingStandardWeaponsInVehicle( void );
	void					AddPoints( int score, bool bAllowNegativeScore );
	void					AddPointsToTeam( int score, bool bAllowNegativeScore );
	CBaseEntity				*HasNamedPlayerItem( const char *pszItemName );
	bool 					HasWeapons( void );
	void					ItemPreFrame( void );
	void					EnableControl(bool fControl);
	void					AbortReload( void );
	void					SendAmmoUpdate(void);
	void					WaterMove( void );
	float					GetWaterJumpTime() const;
	void					SetWaterJumpTime( float flWaterJumpTime );
	float					GetSwimSoundTime( void ) const;
	void					SetSwimSoundTime( float flSwimSoundTime );
	void					UpdateUnderwaterState( void );
	bool					IsPlayerUnderwater( void );
	bool					ClearUseEntity();
	CBaseEntity				*DoubleCheckUseNPC( CBaseEntity *pNPC, const Vector &vecSrc, const Vector &vecDir );
	// physics interactions
	// mass/size limit set to zero for none
	static bool				CanPickupObject( CBaseEntity *pObject, float massLimit, float sizeLimit );
	void					CheckSuitUpdate();
	void					SetSuitUpdate(const char *name, int fgroup, int iNoRepeat);
	void					CheckTimeBasedDamage( void );
	void					ResetAutoaim( void );
	float					GetAutoaimScore( const Vector &eyePosition, const Vector &viewDir, const Vector &vecTarget, CBaseEntity *pTarget, float fScale, CBaseCombatWeapon *pActiveWeapon );
	QAngle					AutoaimDeflection( Vector &vecSrc, autoaim_params_t &params );
	void					SetTargetInfo( Vector &vecSrc, float flDist );
	void					SetViewEntity( CBaseEntity *pEntity );
	CBaseEntity				*GetViewEntity( void );
	void					DeathMessage( CBaseEntity *pKiller );
	bool					IsUserCmdDataValid( CUserCmd *pCmd );
	void					AvoidPhysicsProps( CUserCmd *pCmd );
	void					RunNullCommand();
	CUserCmd *				GetCurrentCommand( void );
	float					GetTimeSinceLastUserCommand( void );
	audioparams_t			&GetAudioParams();
	const QAngle& GetPunchAngle();
	void SetPunchAngle( const QAngle &punchAngle );
	const char *GetLastKnownPlaceName( void ) const;

#if defined USES_ECON_ITEMS
	void					PlayWearableAnimsForPlaybackEvent( wearableanimplayback_t iPlayback );
#endif

public:
	// Player Physics Shadow
	void					SetupVPhysicsShadow( const Vector &vecAbsOrigin, const Vector &vecAbsVelocity, CPhysCollide *pStandModel, const char *pStandHullName, CPhysCollide *pCrouchModel, const char *pCrouchHullName );
	IPhysicsPlayerController* GetPhysicsController();
	bool					IsRideablePhysics( IPhysicsObject *pPhysics );
	IPhysicsObject			*GetGroundVPhysics();
	void					SetTouchedPhysics( bool bTouch );
	bool					TouchedPhysics( void );
	void					SetVCollisionState( const Vector &vecAbsOrigin, const Vector &vecAbsVelocity, int collisionState );
	void					PostThinkVPhysics( void );
	void					UpdatePhysicsShadowToPosition( const Vector &vecAbsOrigin );
	void					UpdateVPhysicsPosition( const Vector &position, const Vector &velocity, float secondsToArrival );
	bool					ShouldShowHints( void );
	void					SetShowHints( bool bShowHints );
	bool 					HintMessage( int hint, bool bForce = false );
	void 					HintMessage( const char *pMessage );
	void					StartHintTimer( int iHintID );
	void					StopHintTimer( int iHintID );
	void					RemoveHintTimer( int iHintID );
	// Accessor methods
	int		FragCount() const;
	int		DeathCount() const;
	bool	IsConnected() const;
	bool	IsDisconnecting() const;
	bool	IsSuitEquipped() const;
	int		ArmorValue() const;
	bool	HUDNeedsRestart() const;
	float	MaxSpeed() const;
	Activity GetActivity( ) const;
	inline void SetActivity( Activity eActivity );
	bool	IsPlayerLockedInPlace() const;
	bool	IsObserver() const;
	bool	IsOnTarget() const;
	float	MuzzleFlashTime() const;
	float	PlayerDrownTime() const;
	int		GetObserverMode() const;
	CBaseEntity *GetObserverTarget() const;
	void			AllowInstantSpawn( void );
	void	ResetFragCount();
	void	IncrementFragCount( int nCount );
	void	ResetDeathCount();
	void	IncrementDeathCount( int nCount );
	void	SetArmorValue( int value );
	void	IncrementArmorValue( int nCount, int nMaxValue = -1 );
	void	SetConnected( PlayerConnectedState iConnected );
	void	SetMaxSpeed( float flMaxSpeed );
	void	NotifyNearbyRadiationSource( float flRange );
	void	SetAnimationExtension( const char *pExtension );
	void	SetAdditionalPVSOrigin( const Vector &vecOrigin );
	void	SetCameraPVSOrigin( const Vector &vecOrigin );
	void	SetMuzzleFlashTime( float flTime );
	void	SetUseEntity( CBaseEntity *pUseEntity );
	// Used to set private physics flags PFLAG_*
	void	SetPhysicsFlag( int nFlag, bool bSet );
	void	AllowImmediateDecalPainting();
	// For debugging...
	void	ForceOrigin( const Vector &vecOrigin );
	// Bot accessors...
	void	SetTimeBase( float flTimeBase );
	float	GetTimeBase() const;
	void	SetLastUserCommand( const CUserCmd &cmd );
	const CUserCmd *GetLastUserCommand( void );
	bool	IsPredictingWeapons( void ) const;
	int		CurrentCommandNumber() const;
	const CUserCmd *GetCurrentUserCommand() const;
	int		GetLockViewanglesTickNumber() const;
	QAngle	GetLockViewanglesData() const;
	bool	IsLerpingFOV( void ) const;
	int		GetFOV( void );
	int		GetDefaultFOV( void ) const;
	int		GetFOVForNetworking( void );
	bool	SetFOV( CBaseEntity *pRequester, int FOV, float zoomRate = 0.0f, int iZoomStart = 0 );
	void	SetDefaultFOV( int FOV );
	CBaseEntity *GetFOVOwner( void );
	float	GetFOVDistanceAdjustFactor();
	float	GetFOVDistanceAdjustFactorForNetworking();
	int		GetImpulse( void ) const;
	// Movement constraints
	void	ActivateMovementConstraint( CBaseEntity *pEntity, const Vector &vecCenter, float flRadius, float flConstraintWidth, float flSpeedFactor );
	void	DeactivateMovementConstraint( );
	void	NotePlayerTalked();
	float	LastTimePlayerTalked() const;
	bool	ArePlayerTalkMessagesAvailable();
	void	DisableButtons( int nButtons );
	void	EnableButtons( int nButtons );
	void	ForceButtons( int nButtons );
	void	UnforceButtons( int nButtons );
	//---------------------------------
	// Inputs
	//---------------------------------
	void	InputSetHealth( inputdata_t &inputdata );
	void	InputSetHUDVisibility( inputdata_t &inputdata );
	void	InputHandleMapEvent( inputdata_t &inputdata );
	surfacedata_t *GetSurfaceData( void );
	void SetLadderNormal( Vector vecLadderNormal );

#if !defined(NO_STEAM)
	//----------------------------
	// Steam handling
	bool		GetSteamID( CSteamID *pID );
	uint64		GetSteamIDAsUInt64( void );
#endif
	int GetRemainingMovementTicksForUserCmdProcessing() const;
	int ConsumeMovementTicksForUserCmdProcessing( int nTicks );

private:
	// For queueing up CUserCmds and running them from PhysicsSimulate
	int					GetCommandContextCount( void ) const;
	CCommandContext		*GetCommandContext( int index );
	CCommandContext		*AllocCommandContext( void );
	void				RemoveCommandContext( int index );
	void				RemoveAllCommandContexts( void );
	CCommandContext		*RemoveAllCommandContextsExceptNewest( void );
	void				ReplaceContextCommands( CCommandContext *ctx, CUserCmd *pCommands, int nCommands );
	int					DetermineSimulationTicks( void );
	void				AdjustPlayerTimeBase( int simulation_ticks );

public:
	// How long since this player last interacted with something the game considers an objective/target/goal
	float				GetTimeSinceLastObjective( void ) const;
	void				SetLastObjectiveTime( float flTime );
	void InitFogController( void );
	void InputSetFogController( inputdata_t &inputdata );
	float		GetDeathTime( void );
	void		ClearZoomOwner( void );
	void		SetPreviouslyPredictedOrigin( const Vector &vecAbsOrigin );
	const Vector &GetPreviouslyPredictedOrigin() const;
	float		GetFOVTime( void );
	void		AdjustDrownDmg( int nAmount );

#if defined USES_ECON_ITEMS
	CEconWearable			*GetWearable( int i );
	const CEconWearable		*GetWearable( int i ) const;
	int						GetNumWearables( void ) const;
#endif

private:

protected:
	void					CalcPlayerView( Vector& eyeOrigin, QAngle& eyeAngles, float& fov );
	void					CalcVehicleView( IServerVehicle *pVehicle, Vector& eyeOrigin, QAngle& eyeAngles, 	
								float& zNear, float& zFar, float& fov );
	void					CalcObserverView( Vector& eyeOrigin, QAngle& eyeAngles, float& fov );
	void					CalcViewModelView( const Vector& eyeOrigin, const QAngle& eyeAngles);
	void					UpdateButtonState( int nUserCmdButtonMask );

private:
	void HandleFuncTrain();

private:

protected:

private:

protected:
	// the player's personal view model
	typedef CHandle<CBaseViewModel> CBaseViewModelHandle;

private:

public:
	bool					GetToggledDuckState( void );
	void					ToggleDuck( void );
	float					GetStickDist( void );

private:

protected:
	// Accessors for gamemovement
	bool IsDucked( void ) const;
	bool IsDucking( void ) const;
	float GetStepSize( void ) const;

public:
	float  GetLaggedMovementValue( void );
	void   SetLaggedMovementValue( float flValue );
	inline bool IsAutoKickDisabled( void ) const;
	inline void DisableAutoKick( bool disabled );
	void	DumpPerfToRecipient( CBasePlayer *pRecipient, int nMaxRecords );
	const char* GetScriptOverlayMaterial() const;
	void SetScriptOverlayMaterial( const char *pszMaterial );
	void InputSetScriptOverlayMaterial( inputdata_t &inputdata );

private:
	struct StepSoundCache_t;

public:
	// Recovered fields of the native player. Accessors add no SDK storage.
	int& GetMovementJumpCount();
	float& GetMovementJumpPower();
	int& GetMovementDuckState();
	int& GetMovementDuckTimer();
	byte& GetMovementCrouchToggle();
	int& GetMovementStance();
	Vector& GetMovementGravityUp();
	float& GetMovementSurfaceFriction();
	Vector& GetMovementWallNormal();
	float& GetMovementWaterJump();
	CUserCmd*& GetMovementCurrentCommand();
	uint32& GetMovementWeaponPermission();
	void SetMovementJumpCount(int count);
	void SetMovementJumpPower(float power);
	bool IsOnGround() const;
	bool IsWallRunning() const;
	bool IsZiplining() const;
	int GetPlayerModelSkinIndex() const;
	static int64 Event_Killed(CBasePlayer* player, const CTakeDamageInfo& info);
	static void Event_Dying(CBasePlayer* player);
	void Precache() override;
protected:
	~CBasePlayer() override;
};

class CBaseMultiplayerPlayer : public CBasePlayer
{
public:
	virtual bool CanSpeakVoiceCommand(); // 488
	virtual bool ShouldShowVoiceSubtitleToEnemy(); // 489
	// [INFERENCE] Callable subset for the ret-only native body. Original explicit
	// parameters and return type are unrecoverable; this is not a signature claim.
	virtual void NoteSpokeVoiceCommand(); // 490
	virtual int CalculateTeamBalanceScore(); // 491
protected:
	~CBaseMultiplayerPlayer() override;
};

inline int(*CBasePlayer__GetRank)(CBasePlayer* thisptr);
inline void(*CBasePlayer__SetRank)(CBasePlayer* thisptr, int nRank);
inline int(*CBasePlayer__GetLevel)(CBasePlayer* thisptr);
inline void(*CBasePlayer__AddXP)(CBasePlayer* thisptr, int nXP);
inline void(*CBasePlayer__Script_XPChanged)(CBasePlayer* thisptr);
inline void(*CBasePlayer__Script_GenChanged)(CBasePlayer* thisptr);
inline int(*v_GetLevelFromXP)(int nXP);

//-----------------------------------------------------------------------------
inline CBasePlayer *ToBasePlayer( CBaseEntity *pEntity )
{
	if ( !pEntity || !pEntity->IsPlayer() )
		return NULL;
#if _DEBUG
	return dynamic_cast<CBasePlayer *>( pEntity );
#else
	return static_cast<CBasePlayer *>( pEntity );
#endif
}

inline const CBasePlayer *ToBasePlayer( const CBaseEntity *pEntity )
{
	if ( !pEntity || !pEntity->IsPlayer() )
		return NULL;
#if _DEBUG
	return dynamic_cast<const CBasePlayer *>( pEntity );
#else
	return static_cast<const CBasePlayer *>( pEntity );
#endif
}




//-----------------------------------------------------------------------------------------------
/**
 * The interface for an iterative player functor
 */
class IPlayerFunctor
{
public:
	virtual void OnBeginIteration( void )						{ }		// invoked once before iteration begins
	
	virtual bool operator() ( CBasePlayer *player ) = 0;
	
	virtual void OnEndIteration( bool allElementsIterated )		{ }		// invoked once after iteration is complete whether successful or not
};


enum
{
	VEHICLE_ANALOG_BIAS_NONE = 0,
	VEHICLE_ANALOG_BIAS_FORWARD,
	VEHICLE_ANALOG_BIAS_REVERSE,
};


#endif // PLAYER_H
