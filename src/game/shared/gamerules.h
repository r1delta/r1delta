//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef GAMERULES_H
#define GAMERULES_H
#ifdef _WIN32
#pragma once
#endif

// Debug history should be disabled in release builds
//#define DISABLE_DEBUG_HISTORY	

#include "game/shared/igamesystem.h"


//#include "items.h"
class CBaseCombatWeapon;
class CBaseCombatCharacter;
class CBasePlayer;
class CItem;
class CAmmoDef;
class CTacticalMissionManager;
class CBaseEntity;
class CCommand;
class CGameTrace;
class CTakeDamageInfo;
class CViewVectors;
class IRecipientFilter;
class KeyValues;
class Vector;
class QAngle;
struct edict_t;


// Autoaiming modes
enum
{
	AUTOAIM_NONE = 0,		// No autoaim at all.
	AUTOAIM_ON,				// Autoaim is on.
	AUTOAIM_ON_CONSOLE,		// Autoaim is on, including enhanced features for Console gaming (more assistance, etc)
};

// weapon respawning return codes
enum
{	
	GR_NONE = 0,
	
	GR_WEAPON_RESPAWN_YES,
	GR_WEAPON_RESPAWN_NO,
	
	GR_AMMO_RESPAWN_YES,
	GR_AMMO_RESPAWN_NO,
	
	GR_ITEM_RESPAWN_YES,
	GR_ITEM_RESPAWN_NO,

	GR_PLR_DROP_GUN_ALL,
	GR_PLR_DROP_GUN_ACTIVE,
	GR_PLR_DROP_GUN_NO,

	GR_PLR_DROP_AMMO_ALL,
	GR_PLR_DROP_AMMO_ACTIVE,
	GR_PLR_DROP_AMMO_NO,
};

// Player relationship return codes
enum
{
	GR_NOTTEAMMATE = 0,
	GR_TEAMMATE,
	GR_ENEMY,
	GR_ALLY,
	GR_NEUTRAL,
};


class CMemZeroOnNew {};

class CGameRules : public CMemZeroOnNew, public CAutoGameSystemPerFrame
{
public:

	// Damage Queries - these need to be implemented by the various subclasses (single-player, multi-player, etc).
	// The queries represent queries against damage types and properties.
	virtual bool	Damage_IsTimeBased( int iDmgType ) = 0;			// Damage types that are time-based.
	virtual bool	Damage_ShouldGibCorpse( int iDmgType ) = 0;		// Damage types that gib the corpse.
	virtual bool	Damage_ShowOnHUD( int iDmgType ) = 0;			// Damage types that have client HUD art.
	virtual bool	Damage_NoPhysicsForce( int iDmgType ) = 0;		// Damage types that don't have to supply a physics force & position.
	//Temp: These will go away once DamageTypes become enums.
	virtual int		Damage_GetTimeBased( void ) = 0;				// Actual bit-fields.
	virtual int		Damage_GetShouldGibCorpse( void ) = 0;
	virtual int		Damage_GetShowOnHud( void ) = 0;					
	virtual int		Damage_GetNoPhysicsForce( void )= 0;
	virtual bool ShouldCollide( int collisionGroup0, int collisionGroup1 ) = 0;


	// Get the view vectors for this mod.
	virtual const CViewVectors* GetViewVectors() const = 0;


// Functions to verify the single/multiplayer status of a game
	virtual bool IsMultiplayer( void ) = 0;// is this a multiplayer game? (either coop or deathmatch)

	virtual const unsigned char *GetEncryptionKey() = 0;

	virtual bool InRoundRestart( void ) = 0;

	virtual bool CheckAchievementsEnabled(int achievementId) = 0;
	virtual void RegisterScriptFunctions() = 0;

	virtual void ClientCommandKeyValues( edict_t *pEntity, KeyValues *pKeyValues ) = 0;

	// IsConnectedUserInfoChangeAllowed allows the clients to change
	// cvars with the FCVAR_NOT_CONNECTED rule if it returns true
	virtual bool IsConnectedUserInfoChangeAllowed( CBasePlayer *pPlayer ) = 0;
	virtual void GetTaggedConVarList( KeyValues *pCvarTagList ) = 0;
	virtual void OnPlayerRespawned(CBasePlayer* player) = 0;
	virtual void DamageEntity(CBaseEntity* entity, CTakeDamageInfo& info) = 0;
	virtual bool IsAllTalk() const = 0;

// CBaseEntity overrides.
public:

// Setup
	
	// Called when game rules are destroyed by CWorld
	virtual void LevelShutdown( void ) = 0;

	virtual void Precache( void ) = 0;

	virtual void RefreshSkillData( bool forceUpdate );// fill skill data struct with proper values
	

	virtual void Think( void ) = 0;// GR_Think - runs every server frame, should handle any timer tasks, periodic events, etc.
	virtual bool IsAllowedToSpawn( CBaseEntity *pEntity ) = 0;  // Can this item spawn (eg NPCs don't spawn in deathmatch).

	// Called at the end of GameFrame (i.e. after all game logic has run this frame)
	virtual void EndGameFrame( void );

	virtual bool IsSkillLevel( int iLevel ) = 0;
	virtual int	GetSkillLevel() = 0;
	virtual void OnSkillLevelChanged( int iNewLevel ) = 0;
	virtual void SetSkillLevel( int iLevel ) = 0;
	virtual bool FShouldSwitchWeapon( CBasePlayer *pPlayer, CBaseCombatWeapon *pWeapon ) = 0;// should the player switch to this weapon?

// Functions to verify the single/multiplayer status of a game
	virtual bool IsTeamplay( void ) = 0;// is this deathmatch game being played with team rules?
	virtual const char *GetGameDescription( void ) = 0;  // this is the game name that gets seen in the server browser
	
// Client connection/disconnection
	virtual bool ClientConnected( edict_t *pEntity, const char *pszName, const char *pszAddress, char *reject, int maxrejectlen ) = 0;// a client just connected to the server (player hasn't spawned yet)
	virtual void InitHUD( CBasePlayer *pl ) = 0;		// the client dll is ready for updating
	virtual bool ShouldTimeoutClient(int userId, float timeSinceLastReceived) = 0;
	
// Client damage rules
	virtual bool FPlayerCanTakeDamage( CBasePlayer *pPlayer, CBaseEntity *pAttacker ) = 0;// can this player take damage from this attacker?
	virtual bool ShouldAutoAim( CBasePlayer *pPlayer, edict_t *target ) = 0;
	// Let the game rules specify if fall death should fade screen to black
	virtual bool FlPlayerFallDeathDoesScreenFade( CBasePlayer *pl ) = 0;

	virtual bool AllowDamage( CBaseEntity *pVictim, const CTakeDamageInfo &info ) = 0;


// Client spawn/respawn control
	virtual void PlayerSpawn( CBasePlayer *pPlayer ) = 0;// called by CBasePlayer::Spawn just before releasing player into the game
	virtual void PlayerThink( CBasePlayer *pPlayer ) = 0; // called by CBasePlayer::PreThink every frame, before physics are run and after keys are accepted
	virtual bool FPlayerCanRespawn( CBasePlayer *pPlayer ) = 0;// is this player allowed to respawn now?
	virtual float FlPlayerSpawnTime( CBasePlayer *pPlayer ) = 0;// When in the future will this player be able to spawn?
	virtual CBaseEntity *GetPlayerSpawnSpot( CBasePlayer *pPlayer );// Place this player on their spawnspot and face them the proper direction.
	virtual void PlacePlayerAtSpawn(CBasePlayer* player, CBaseEntity* spot) = 0;
	virtual bool IsSpawnPointValid( CBaseEntity *pSpot, CBasePlayer *pPlayer );

	virtual bool AllowAutoTargetCrosshair( void ) = 0;
	virtual bool ClientCommand( CBaseEntity *pEdict, const CCommand &args );  // handles the user commands;  returns TRUE if command handled properly
	virtual void ClientSettingsChanged( CBasePlayer *pPlayer );		 // the player has changed cvars

// Client kills/scoring
	virtual int IPointsForKill( CBasePlayer *pAttacker, CBasePlayer *pKilled ) = 0;// how many points do I award whoever kills this player?
	virtual void PlayerKilled( CBasePlayer *pVictim, const CTakeDamageInfo &info ) = 0;// Called each time a player dies
	virtual void DeathNotice( CBasePlayer *pVictim, const CTakeDamageInfo &info )=  0;// Call this from within a GameRules class to report an obituary.
	virtual const char *GetDamageCustomString( const CTakeDamageInfo &info ) = 0;
	virtual void NPCKilled(CBaseEntity* victim, const CTakeDamageInfo& info) = 0;
	virtual void EntityKilled(CBaseEntity* victim, const CTakeDamageInfo& info) = 0;

// Weapon Damage
	// Determines how much damage Player's attacks inflict, based on skill level.
	virtual float AdjustPlayerDamageInflicted( float damage ) = 0;
	virtual void AdjustPlayerDamageTaken( CTakeDamageInfo *pInfo ) = 0;


// Weapon spawn/respawn control
	virtual int WeaponShouldRespawn( CBaseCombatWeapon *pWeapon ) = 0;// should this weapon respawn?
	virtual float FlWeaponRespawnTime( CBaseCombatWeapon *pWeapon ) = 0;// when may this weapon respawn?
	virtual float FlWeaponTryRespawn( CBaseCombatWeapon *pWeapon ) = 0; // can i respawn now,  and if not, when should i try again?
	virtual Vector VecWeaponRespawnSpot( CBaseCombatWeapon *pWeapon ) = 0;// where in the world should this weapon respawn?

// Item retrieval
	virtual bool CanHaveItem( CBasePlayer *pPlayer, CItem *pItem ) = 0;// is this player allowed to take this item?
	virtual void PlayerGotItem( CBasePlayer *pPlayer, CItem *pItem ) = 0;// call each time a player picks up an item (battery, healthkit)

// Item spawn/respawn control
	virtual int ItemShouldRespawn( CItem *pItem ) = 0;// Should this item respawn?
	virtual float FlItemRespawnTime( CItem *pItem ) = 0;// when may this item respawn?
	virtual Vector VecItemRespawnSpot( CItem *pItem ) = 0;// where in the world should this item respawn?

// Ammo retrieval
	virtual float GetAmmoQuantityScale( int iAmmoIndex ) = 0;

// AI Definitions
	virtual void InitDefaultAIRelationships( void ) = 0;
	virtual const char* AIClassText(int classType) = 0;
	virtual int NumEntityClasses() const = 0;
	virtual int NumFactions() const = 0;

// Healthcharger respawn control
	virtual float FlHealthChargerRechargeTime( void ) = 0;// how long until a depleted HealthCharger recharges itself?
	virtual float FlHEVChargerRechargeTime( void ) = 0;// how long until a depleted HealthCharger recharges itself?

// What happens to a dead player's weapons
	virtual int DeadPlayerWeapons( CBasePlayer *pPlayer ) = 0;// what do I do with a player's weapons when he's killed?

// What happens to a dead player's ammo	
	virtual int DeadPlayerAmmo( CBasePlayer *pPlayer ) = 0;// Do I drop ammo when the player dies? How much?

// Teamplay stuff
	virtual const char *GetTeamID( CBaseEntity *pEntity ) = 0;// what team is this entity on?
	virtual int PlayerRelationship( CBaseEntity *pPlayer, CBaseEntity *pTarget ) = 0;// What is the player's relationship with this entity?
	virtual bool PlayerCanHearChat( CBasePlayer *pListener, CBasePlayer *pSpeaker ) = 0;
	virtual void CheckChatText( CBasePlayer *pPlayer, char *pText ) = 0;

	virtual int GetTeamIndex( const char *pTeamName ) = 0;
	virtual const char *GetIndexedTeamName( int teamIndex ) = 0;
	virtual bool IsValidTeam( const char *pTeamName ) = 0;
	virtual void ChangePlayerTeam( CBasePlayer *pPlayer, const char *pTeamName, bool bKill, bool bGib ) = 0;
	virtual void UpdateClientData( CBasePlayer *pPlayer ) = 0;

// Sounds
	virtual bool PlayTextureSounds( void ) = 0;
	virtual bool PlayFootstepSounds( CBasePlayer *pl ) = 0;

// NPCs
	virtual bool FAllowNPCs( void ) = 0;//are NPCs allowed

	// Immediately end a multiplayer game
	virtual void EndMultiplayerGame( void ) = 0;
	virtual void SetIntermissionEndTime(float delay) = 0;
				    
	// trace line rules
	virtual float WeaponTraceEntity( CBaseEntity *pEntity, const Vector &vecStart, const Vector &vecEnd, unsigned int mask, CGameTrace *ptr );

	// Setup g_pPlayerResource (some mods use a different entity type here).
	virtual void CreateStandardEntities();


	// Whether props that are on fire should get a DLIGHT.
	virtual bool ShouldBurningPropsEmitLight() = 0;

	virtual bool CanEntityBeUsePushed( CBaseEntity *pEnt ) = 0;

	virtual void CreateCustomNetworkStringTables( void ) = 0;

	// Game Achievements (server version)
	virtual void MarkAchievement ( IRecipientFilter& filter, char const *pchAchievementName );

	virtual void ResetMapCycleTimeStamp( void ) = 0;

	virtual void OnNavMeshLoad( void ) = 0;

	virtual void UpdateGameplayStatsFromSteam() = 0;
	virtual edict_t* DoFindClientInPVS(edict_t* entity, unsigned char* pvs, unsigned int pvsSize) = 0;
	virtual const char *GetGameTypeName( void ) = 0;
	virtual bool ForceSplitScreenPlayersOnToSameTeam() = 0;
	virtual bool IsTopDown() = 0;
	virtual const QAngle& GetTopDownMovementAxis() = 0;
	virtual int GetMaxHumanPlayers() const = 0;

protected:
	CGameRules() = delete;
	~CGameRules() override = default;
};



#endif // GAMERULES_H
