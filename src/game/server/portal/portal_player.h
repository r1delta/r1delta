//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//
#ifndef PORTAL_PLAYER_H
#define PORTAL_PLAYER_H
#pragma once

class CPortal_Player;

#include "game/server/player.h"

class CPortal_Base2D;
class CWeaponPortalBase;
class CPortalPlayerLocalData;
class CTrigger_TractorBeam;
struct ScriptedNPCInteraction_t;

extern bool UTIL_TimeScaleIsNonStandard( void );


#define PORTAL_COLOR_FLAG_BLUE		( 1 << 0 )
#define PORTAL_COLOR_FLAG_PURPLE	( 1 << 1 )
#define PORTAL_COLOR_FLAG_ORANGE	( 1 << 2 )
#define PORTAL_COLOR_FLAG_RED		( 1 << 3 )

enum PlayerGunType
{
	PLAYER_NO_GUN = 0,
	PLAYER_PAINT_GUN,
	PLAYER_PORTAL_GUN
};

enum ForcedGrabControllerType
{
	FORCE_GRAB_CONTROLLER_DEFAULT = 0,
	FORCE_GRAB_CONTROLLER_VM,
	FORCE_GRAB_CONTROLLER_PHYSICS
};


class CMoveData;

//=============================================================================
// >> Portal_Player
//=============================================================================
class CPortal_Player : public CBaseMultiplayerPlayer
{
public:
	virtual void PlayerTransitionCompleteThink();
	virtual void PlayerCatchPatnerNotConnectingThink();

	void UpdatePortalPlaneSounds( void );
	void UpdateWooshSounds( void );

	Activity TranslateActivity( Activity ActToTranslate, bool *pRequired = NULL );

	Activity TranslateTeamActivity( Activity ActToTranslate );

	
	void UnDuck( void );
	bool UseFoundEntity( CBaseEntity *pUseEntity, bool bAutoGrab );
	bool IsInvalidHandoff( CBaseEntity *pObject );
	void PollForUseEntity( bool bBasicUse, CBaseEntity **ppUseEnt, CPortal_Base2D **ppUseThroughPortal );
	CBaseEntity* FindUseEntity( CPortal_Base2D **pThroughPortal );
	CBaseEntity* FindUseEntityThroughPortal( void );

	void ZoomIn( void );
	void ZoomOut( void );

	bool	ValidatePlayerModel( const char *pModel );

	void ClearScriptedInteractions( void );
	void ParseScriptedInteractions( void );
	void AddScriptedInteraction( ScriptedNPCInteraction_t *pInteraction );
	CUtlVector<ScriptedNPCInteraction_t> *GetScriptedInteractions( void );

	void	FireConcept( const char *pConcept );
	bool	IsTaunting( void );
	int		GetTeamTauntState( void ) const;
	void	SetTeamTauntState( int nTeamTauntState );
	Vector	GetTeamTauntPosition( void );
	QAngle	GetTeamTauntAngles( void );
	QAngle	GetTrickFireAngles( void );
	bool IsTrickFiring( void ) const;
	void ClearTrickFiring( void );

	QAngle GetAnimEyeAngles( void );

	float GetAttackSpread( CBaseCombatWeapon *pWeapon, CBaseEntity *pTarget = NULL ) override;

	void CreateRagdollEntity( const CTakeDamageInfo &info );
	void GiveAllItems( void );

	void GiveDefaultItems( void );

	void NoteWeaponFired( void );

	void ResetAnimation( void );

	void SetPlayerModel( void );
	
	int	  GetPlayerModelType( void );

	virtual void ForceDuckThisFrame( void );


	void ToggleHeldObjectOnOppositeSideOfPortal( void );
	void SetHeldObjectOnOppositeSideOfPortal( bool p_bHeldObjectOnOppositeSideOfPortal );
	bool IsHeldObjectOnOppositeSideOfPortal( void );
	CPortal_Base2D *GetHeldObjectPortal( void ) const;
	void SetHeldObjectPortal( CPortal_Base2D *pPortal );
	void SetUsingVMGrabState( bool bState );
	bool IsUsingVMGrab( void );
	bool WantsVMGrab( void );
	void UpdateVMGrab( CBaseEntity *pEntity );
	bool IsForcingDrop( void );


	void SetForcedGrabControllerType( ForcedGrabControllerType type );

	void SetUseKeyCooldownTime( float flCooldownDuration );

	void SetStuckOnPortalCollisionObject( void );

	CWeaponPortalBase* GetActivePortalWeapon() const;

	void IncrementPortalsPlaced( bool bSecondaryPortal );
	void IncrementStepsTaken( void );
	void IncrementDistanceTaken( void );
	void UpdateSecondsTaken( void );
	void ResetThisLevelStats( void );
	int NumPortalsPlaced( void ) const;
	int NumStepsTaken( void ) const;
	float NumSecondsTaken( void ) const;
	float NumDistanceTaken( void ) const;
	
	bool	IsHoldingEntity( CBaseEntity *pEnt );
	float	GetHeldObjectMass( IPhysicsObject *pHeldObject );

	void SetNeuroToxinDamageTime( float fCountdownSeconds );

	void IncNumCamerasDetatched( void );
	int GetNumCamerasDetatched( void ) const;

	void MarkClientCheckPVSDirty( void );

	void SetIsHoldingObject( bool bSet );


	void SetAirControlSupressionTime( float flDuration );
	bool IsSuppressingAirControl( void );


	float GetImplicitVerticalStepSpeed() const;
	void SetImplicitVerticalStepSpeed( float speed );

	const CPortalPlayerLocalData& GetPortalPlayerLocalData() const;


	void	ShowViewFinder( void );
	void	HideViewFinder( void );

	// Coop ping effect
	void	PlayCoopPingEffect( void );


	friend class CPortal_Base2D;

	void PickTeam( void );
	static void ClientDisconnected( edict_t *pPlayer );
	using CBaseMultiplayerPlayer::ChangeTeam;
	static bool ChangeTeam(CPortal_Player* thisptr, int iTeamNum);

	int FlashlightIsOn( void );
	bool FlashlightTurnOn( bool playSound /*= false*/ );
	void FlashlightTurnOff( bool playSound /*= false*/ );

	void SetInTractorBeam( CTrigger_TractorBeam *pTractorBeam );
	void SetLeaveTractorBeam( CTrigger_TractorBeam *pTractorBeam, bool bKeepFloating );
	CTrigger_TractorBeam* GetTractorBeam( void ) const;

	friend class CPortalGameMovement;

	void PreventCrouchJump( CUserCmd* ucmd );

	void BridgeRemovedFromUnder( void );
	void WasDroppedByOtherPlayerWhileTaunting();
	void OnPlayerLanded();

	void IncWheatleyMonitorDestructionCount( void );
	int GetWheatleyMonitorDestructionCount( void );

	void TurnOffPotatos( void );
	void TurnOnPotatos( void );

	void PlayCoopStepSound( const Vector& origin, int side, float volume );

protected:

	void RespawnPlayer( void );

private:
	void	PlayUseDenySound( void );

public:
	void	Taunt( const char *pchTauntForce = NULL, bool bAuto = false );

private:
	bool	SolveTeamTauntPositionAndAngles( CPortal_Player *pInitiator );
	bool	ValidateTeamTaunt( CPortal_Player *pInitiator, Vector &vInitiatorPos, QAngle &angInitiatorAng, Vector &vAcceptorPos, QAngle &angAcceptorAng, bool bRecursed = false );
	void	StartTaunt( void );
	bool	FindRemoteTauntViewpoint( Vector *pOriginOut, QAngle *pAnglesOut );

protected:
	~CPortal_Player() override;
};

inline CPortal_Player *ToPortalPlayer( CBaseEntity *pEntity )
{
	if ( !pEntity || !pEntity->IsPlayer() )
		return NULL;

	return static_cast<CPortal_Player*>( pEntity );
}


#endif //PORTAL_PLAYER_H
