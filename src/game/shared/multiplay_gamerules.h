//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef MULTIPLAY_GAMERULES_H
#define MULTIPLAY_GAMERULES_H
#ifdef _WIN32
#pragma once
#endif


#include "game/shared/gamerules.h"

//=========================================================
// CMultiplayRules - rules for the basic half life multiplayer
// competition
//=========================================================
class CMultiplayRules : public CGameRules
{
public:
// Functions to verify the single/multiplayer status of a game
	virtual bool IsMultiplayer( void ) override = 0;

	virtual bool Init() override = 0;

	// Damage query implementations.
	virtual bool Damage_IsTimeBased( int iDmgType ) override = 0;		// Damage types that are time-based.
	virtual bool Damage_ShouldGibCorpse( int iDmgType ) override = 0;	// Damage types that gib the corpse.
	virtual bool Damage_ShowOnHUD( int iDmgType ) override = 0;		// Damage types that have client HUD art.
	virtual bool Damage_NoPhysicsForce( int iDmgType ) override = 0;	// Damage types that don't have to supply a physics force & position.
	// TEMP: These will go away once DamageTypes become enums.
	virtual int Damage_GetTimeBased( void ) override = 0;
	virtual int Damage_GetShouldGibCorpse( void ) override = 0;
	virtual int Damage_GetShowOnHud( void ) override = 0;
	virtual int Damage_GetNoPhysicsForce( void ) override = 0;

	virtual void FrameUpdatePostEntityThink() override = 0;

// GR_Think
	virtual void Think( void ) override = 0;
	virtual void RefreshSkillData( bool forceUpdate ) override = 0;
	virtual bool IsAllowedToSpawn( CBaseEntity *pEntity ) override = 0;
	virtual bool FShouldSwitchWeapon( CBasePlayer *pPlayer, CBaseCombatWeapon *pWeapon ) override = 0;

// Client connection/disconnection
	virtual void InitHUD( CBasePlayer *pl ) override = 0;	// the client dll is ready for updating

// Client damage rules
	virtual bool FPlayerCanTakeDamage( CBasePlayer *pPlayer, CBaseEntity *pAttacker ) override = 0;
	virtual bool AllowDamage( CBaseEntity *pVictim, const CTakeDamageInfo &info ) override = 0;

// Client spawn/respawn control
	virtual void PlayerSpawn( CBasePlayer *pPlayer ) override = 0;
	virtual void PlayerThink( CBasePlayer *pPlayer ) override = 0;
	virtual bool FPlayerCanRespawn( CBasePlayer *pPlayer ) override = 0;
	virtual float FlPlayerSpawnTime( CBasePlayer *pPlayer ) override = 0;
	virtual CBaseEntity *GetPlayerSpawnSpot( CBasePlayer *pPlayer ) override = 0;
	virtual bool AllowAutoTargetCrosshair( void ) override = 0;

// Client kills/scoring
	virtual int IPointsForKill( CBasePlayer *pAttacker, CBasePlayer *pKilled ) override = 0;
	virtual void PlayerKilled( CBasePlayer *pVictim, const CTakeDamageInfo &info ) override = 0;
	virtual void DeathNotice( CBasePlayer *pVictim, const CTakeDamageInfo &info ) override = 0;

// Weapon spawn/respawn control
	virtual int WeaponShouldRespawn( CBaseCombatWeapon *pWeapon ) override = 0;
	virtual float FlWeaponRespawnTime( CBaseCombatWeapon *pWeapon ) override = 0;
	virtual float FlWeaponTryRespawn( CBaseCombatWeapon *pWeapon ) override = 0;
	virtual Vector VecWeaponRespawnSpot( CBaseCombatWeapon *pWeapon ) override = 0;

// Item retrieval
	virtual bool CanHaveItem( CBasePlayer *pPlayer, CItem *pItem ) override = 0;
	virtual void PlayerGotItem( CBasePlayer *pPlayer, CItem *pItem ) override = 0;

// Item spawn/respawn control
	virtual int ItemShouldRespawn( CItem *pItem ) override = 0;
	virtual float FlItemRespawnTime( CItem *pItem ) override = 0;
	virtual Vector VecItemRespawnSpot( CItem *pItem ) override = 0;

// Healthcharger respawn control
	virtual float FlHealthChargerRechargeTime( void ) override = 0;
	virtual float FlHEVChargerRechargeTime( void ) override = 0;

// What happens to a dead player's weapons
	virtual int DeadPlayerWeapons( CBasePlayer *pPlayer ) override = 0;

// What happens to a dead player's ammo
	virtual int DeadPlayerAmmo( CBasePlayer *pPlayer ) override = 0;

// Teamplay stuff
	virtual const char *GetTeamID( CBaseEntity *pEntity ) override = 0;
	virtual int PlayerRelationship( CBaseEntity *pPlayer, CBaseEntity *pTarget ) override = 0;
	virtual bool PlayerCanHearChat( CBasePlayer *pListener, CBasePlayer *pSpeaker ) override = 0;
	virtual bool PlayTextureSounds( void ) override = 0;
	virtual bool PlayFootstepSounds( CBasePlayer *pl ) override = 0;

// NPCs
	virtual bool FAllowNPCs( void ) override = 0;

	// Immediately end a multiplayer game
	virtual void EndMultiplayerGame( void ) override = 0;
	virtual bool ClientCommand( CBaseEntity *pEdict, const CCommand &args ) override = 0;
	virtual void ResetMapCycleTimeStamp( void ) override = 0;
	virtual void GetTaggedConVarList( KeyValues *pCvarTagList ) override = 0;
	virtual void ClientCommandKeyValues( edict_t *pEntity, KeyValues *pKeyValues ) override = 0;
	virtual void ClientSettingsChanged( CBasePlayer *pPlayer ) override = 0;

	// TFO appends these six methods after the inherited rules table.
	virtual CBasePlayer *GetDeathScorer( CBaseEntity *pKiller, CBaseEntity *pInflictor, CBaseEntity *pVictim ) = 0;

	virtual void HandleTimeLimitChange() = 0;
	virtual bool UseSuicidePenalty() = 0;		// apply point penalty for suicide?
	virtual void GetNextLevelName( char *szNextMap, int bufsize, bool bRandom = false ) = 0;

	virtual void ChangeLevel( void ) = 0;

	virtual void GoToIntermission( void ) = 0;

	// Explicit receiver avoids detouring to an inherited virtual dispatch thunk.
	// If ClientConnected returns FALSE, the connection is rejected and the user is provided the reason specified in
	//  svRejectReason
	// Only the client's name and remote address are provided to the dll for verification.
	static bool ClientConnected(CMultiplayRules* thisptr, edict_t* entity,
		const char* name, const char* address, char* reject, int maxRejectLength);

protected:
	CMultiplayRules() = delete;
	~CMultiplayRules() override = default;
};


#endif // MULTIPLAY_GAMERULES_H
