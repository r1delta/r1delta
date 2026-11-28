//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//===========================================================================//

#ifndef EIFACE_H
#define EIFACE_H

#ifdef _WIN32
#pragma once
#endif

#include "tier1/convar.h"
#include "tier1/icvar.h"
#include "edict.h"
#include "mathlib/vplane.h"
#include "iserverentity.h"
#include "engine/ivmodelinfo.h"
#include "soundflags.h"
#include "bitvec.h"
#include "engine/iserverplugin.h"
#include "tier1/bitbuf.h"
#include "tier0/platform.h"

#ifdef CopyFile
#undef CopyFile
#endif

class ISPSharedMemory;
class CGlobalVars;
typedef struct netpacket_s netpacket_t;
struct con_nprint_s;
struct CCheckTransmitInfo;

//-----------------------------------------------------------------------------
// forward declarations
//-----------------------------------------------------------------------------
class	SendTable;
class	ServerClass;
class	IMoveHelper;
struct  Ray_t;
class	CGameTrace;
typedef	CGameTrace trace_t;
struct	typedescription_t;
class	CSaveRestoreData;
struct	datamap_t;
class	SendTable;
class	ServerClass;
class	IMoveHelper;
struct  Ray_t;
struct	studiohdr_t;
class	CBaseEntity;
class	CRestore;
class	CSave;
class	variant_t;
struct	vcollide_t;
class	IRecipientFilter;
class	CBaseEntity;
class	ITraceFilter;
struct	client_textmessage_t;
class	INetChannelInfo;
class	ISpatialPartition;
class IScratchPad3D;
class CStandardSendProxies;
class IAchievementMgr;
class CGamestatsData;
class CSteamID;
class IReplayFactory;
class IReplaySystem;
class IServer;

typedef struct player_info_s player_info_t;

//-----------------------------------------------------------------------------
// defines
//-----------------------------------------------------------------------------

#ifdef _WIN32
#define DLLEXPORT __stdcall
#else
#define DLLEXPORT /* */
#endif

#define INTERFACEVERSION_VENGINESERVER				"VEngineServer022"
#define INTERFACEVERSION_VENGINESERVER_INT			22

struct bbox_t
{
	Vector mins;
	Vector maxs;
};

struct WorkshopMapDesc_t
{
	char	szMapName[MAX_PATH];
	char	szOriginalMapName[MAX_PATH];
	uint32	uTimestamp;
	bool	bDownloaded;
};

//-----------------------------------------------------------------------------
// Purpose: Interface the engine exposes to the game DLL
//-----------------------------------------------------------------------------
class IVEngineServer
{
public:
	virtual void ProcessAsyncModelLoads() = 0;
	// Tell engine to change level ( "changelevel s1\n" or "changelevel2 s1 s2\n" )
	virtual void ChangeLevel(const char* mapName, const char* landmarkName) = 0;
	// Ask engine whether the specified map is a valid map file (exists and has valid version number).
	virtual int IsMapValid(const char* filename) = 0;
	virtual bool AINMapCRC(const char* filename, unsigned int* crcResult) = 0;
	// Is this a dedicated server?
	virtual bool IsDedicatedServer() = 0;
	// Is in Hammer editing mode?
	virtual int IsInEditMode() = 0;
	virtual KeyValues* GetLaunchOptions() = 0;
	virtual void GetNETConfigDisableFunction(void (**function)()) = 0;
	virtual void GetNETConfigEnableFunction(void (**function)()) = 0;
	virtual void GetNETGetPacketFunction(netpacket_t* (**function)(int socket, void* packetBuffer, bool allowLoopback)) = 0;
	virtual void GetNETGetLoopPacketFunction(netpacket_t* (**function)(int socket, void* packetBuffer)) = 0;
	// Add to the server/client lookup/precache table, the specified string is given a unique index
	// NOTE: The indices for PrecacheModel are 1 based
	//  a 0 returned from those methods indicates the model or sound was not correctly precached
	// However, generic and decal are 0 based
	// If preload is specified, the file is loaded into the server/client's cache memory before level startup, otherwise
	//  it'll only load when actually used (which can cause a disk i/o hitch if it occurs during play of a level).
	virtual int PrecacheModel(const char* name, bool preload) = 0;
	virtual int PrecacheDecal(const char* name, bool preload) = 0;
	virtual int PrecacheGeneric(const char* name, bool preload) = 0;
	// Check's if the name is precached, but doesn't actually precache the name if not...
	virtual bool IsModelPrecached(const char* name) const = 0;
	virtual bool IsDecalPrecached(const char* name) const = 0;
	virtual bool IsGenericPrecached(const char* name) const = 0;
	virtual bool IsSimulatingThisFrame() = 0;
	virtual uint64 GetPlayerConnectionIdentity(const edict_t* player) = 0;
	// Returns the server assigned userid for this player.  Useful for logging frags, etc.
	//  returns -1 if the edict couldn't be found in the list of players.
	virtual int GetPlayerUserId(const edict_t* player) = 0;
	virtual const char* GetPlayerNetworkIDString(const edict_t* player) = 0;
	virtual bool IsUserIDInUse(int userId) = 0;
	virtual int GetLoadingProgressForUserID(int userId) = 0;
	// Return the current number of used edict slots
	virtual int GetEntityCount() = 0;
	// Get stats info interface for a client netchannel
	virtual INetChannelInfo* GetPlayerNetInfo(int playerIndex) = 0;
	virtual bool IsClientValid(int clientIndex) = 0;
	virtual void PlayerTrueTeamSwitch(int playerIndex) = 0;
	virtual void RequestClientScreenshot(int playerSlot, bool remote, uint16 requestId, bool fullSize) = 0;
	// Allocate space for string and return index/offset of string in global string list
	// If iForceEdictIndex is not -1, then it will return the edict with that index. If that edict index
	// is already used, it'll return null.
	virtual edict_t* CreateEdict(int forcedIndex) = 0;
	// Remove the specified edict and place back into the free edict list
	virtual void RemoveEdict(edict_t* edict) = 0;
	// Memory allocation for entity class data
	virtual void* PvAllocEntPrivateData(long bytes) = 0;
	virtual void FreeEntPrivateData(void* memory) = 0;
	// Save/restore uses a special memory allocator (which zeroes newly allocated memory, etc.)
	virtual void* SaveAllocMemory(size_t count, size_t size) = 0;
	virtual void SaveFreeMemory(void* memory) = 0;
	// Fade out the client's volume level toward silence (or fadePercent)
	virtual void FadeClientVolume(const edict_t* player, float fadePercent, float fadeOutSeconds, float holdTime, float fadeInSeconds) = 0;
	// Issue a command to the command parser as if it was typed at the server console.
	virtual void ServerCommand(const char* str) = 0;
	// Execute any commands currently in the command parser immediately (instead of once per frame)
	virtual void ServerExecute() = 0;
	// Issue the specified command to the specified client (mimics that client typing the command at the console).
	virtual void ClientCommand(edict_t* player, const char* format, ...) = 0;
	// Set the lightstyle to the specified value and network the change to any connected clients.  Note that val must not
	//  change place in memory (use MAKE_STRING) for anything that's not compiled into your mod.
	virtual void LightStyle(int style, const char* val) = 0;
	// Project a static decal onto the specified entity / model (for level placed decals in the .bsp)
	virtual void StaticDecal(const Vector& origin, int decalIndex, int entityIndex, int modelIndex, bool lowPriority) = 0;
	virtual bf_write* EntityMessageBeginWithFilter(IRecipientFilter* filter, int entityIndex, ServerClass* entityClass) = 0;
	// Begin a message from a server side entity to its client side counterpart (func_breakable glass, e.g.)
	virtual bf_write* EntityMessageBegin(int entityIndex, ServerClass* entityClass, bool reliable) = 0;
	// Begin a usermessage from the server to the client .dll
	virtual bf_write* UserMessageBegin(IRecipientFilter* filter, int messageIndex, const char* messageName, bool replay) = 0;
	// Finish the Entity or UserMessage and dispatch to network layer
	virtual void MessageEnd() = 0;
	// Print szMsg to the client console.
	virtual void ClientPrintf(edict_t* player, const char* text) = 0;
	// SINGLE PLAYER/LISTEN SERVER ONLY (just matching the client .dll api for this)
	// Prints the formatted string to the notification area of the screen ( down the right hand edge
	//  numbered lines starting at position 0
	virtual void Con_NPrintf(int pos, const char* fmt, ...) = 0;
	// SINGLE PLAYER/LISTEN SERVER ONLY(just matching the client .dll api for this)
	// Similar to Con_NPrintf, but allows specifying custom text color and duration information
	virtual void Con_NXPrintf(con_nprint_s* info, const char* fmt, ...) = 0;
	virtual void Engine_SetViewIndex(const edict_t* player, const edict_t* viewEntity) = 0;
	virtual int GetViewIndexForEntity(const edict_t* viewEntity) = 0;
	virtual void SetPlayerReplayInflictorEncodedEHandle(const edict_t* player, int handle) = 0;
	virtual void SetPlayerReplayVictim(const edict_t* player, const edict_t* victim) = 0;
	// Set the player's crosshair angle
	virtual void CrosshairAngle(const edict_t* player, float pitch, float yaw) = 0;
	// Get the current game directory (hl2, tf2, hl1, cstrike, etc.)
	virtual void GetGameDir(char* szGetGameDir, int maxlength) = 0;
	// Used by AI node graph code to determine if .bsp and .ain files are out of date
	virtual int CompareFileTime(const char* first, const char* second, int* comparison) = 0;
	// Locks/unlocks the network string tables (.e.g, when adding bots to server, this needs to happen).
	// Be sure to reset the lock after executing your code!!!
	virtual bool LockNetworkStringTables(bool lock) = 0;
	// Create a bot with the given name.  Returns NULL if fake client can't be created
	virtual edict_t* CreateFakeClient(const char* name, bool reportFake, int type, int team, int flags, int slot) = 0;
	// Get a convar keyvalue for s specified client
	virtual const char* GetClientConVarValue(int clientIndex, const char* name) = 0;
	virtual bool Replay_IsEnabled() = 0;
	virtual edict_t* GetReplayClientEdict() = 0;
	virtual void SetPlayerReplayDelay(int clientIndex, float delay, int replayType) = 0;
	virtual float GetPlayerReplayDelay(int clientIndex) = 0;
	virtual void ReplaySetIsRoundWinning(int clientIndex, bool roundWinning) = 0;
	virtual void SetLastCmdTimeForPlayer(edict_t* player, float commandTime) = 0;
	virtual void SetPredictionEnabled(int clientIndex, bool enabled) = 0;
	// Parse a token from a file
	virtual const char* ParseFile(const char* data, char* token, int maxlen) = 0;
	// Copies a file
	virtual bool CopyFile(const char* source, const char* destination) = 0;
	// Queue a temp entity for transmission
	virtual void PlaybackTempEntity(IRecipientFilter& filter, float delay, const void* sender, const SendTable* table, int classID) = 0;
	// Note that sounds are precached using the IEngineSound interface
	// Special purpose PVS checking
	// Get the cluster # for the specified position
	virtual int GetClusterForOrigin(const Vector& origin) = 0;
	// Save/restore wrapper - FIXME:  At some point we should move this to it's own interface
	virtual bool LoadGameState(const char* mapName, bool createPlayers) = 0;
	virtual void LoadAdjacentEnts(const char* oldLevel, const char* landmarkName) = 0;
	virtual void ClearSaveDir() = 0;
	// Get the pristine map entity lump string.  (e.g., used by CS to reload the map entities when restarting a round.)
	virtual const char* GetMapEntitiesString() = 0;
	virtual int GetNumPlaylists() = 0;
	virtual const char* GetPlaylistName(int playlistIndex) = 0;
	virtual const char* GetPlaylistVar(const char* playlistName, const char* varName) = 0;
	virtual const char* GetPlaylistVarOriginal(const char* playlistName, const char* varName) = 0;
	virtual bool SetPlaylistVarOverride(const char* name, const char* value) = 0;
	virtual void ClearPlaylistVarOverrides() = 0;
	virtual bool SetCurrentPlaylist(const char* playlistName) = 0;
	virtual const char* GetCurrentPlaylistName() = 0;
	virtual const char* GetCurrentPlaylistVar(const char* varName) = 0;
	virtual const char* GetCurrentPlaylistVarOriginal(const char* varName) = 0;
	virtual int GetPlaylistMapsCount(const char* playlistName) = 0;
	virtual int GetCurrentPlaylistMapsCount() = 0;
	virtual const char* GetPlaylistMapByIndex(const char* playlistName, int mapIndex) = 0;
	virtual const char* GetCurrentPlaylistMapByIndex(const char* unusedPlaylistName, int mapIndex) = 0;
	virtual const char* GetPlaylistGamemodeByIndex(const char* playlistName, int mapIndex) = 0;
	virtual const char* GetCurrentPlaylistGamemodeByIndex(const char* unusedPlaylistName, int mapIndex) = 0;
	virtual bool IsMatchmakingDedicatedServer() = 0;
	virtual bool GetLobbyTeamsShowAsBalanced() = 0;
	virtual bool Matchmaking_DoesPlayerWantToMatchmake(int clientSlot) = 0;
	virtual bool IsAnyMatchSearchActive() = 0;
	virtual bool IsPrivateMatch() = 0;
	virtual bool IsCoopMatch() = 0;
	virtual bool IsClosedMatch() = 0;
	// Text message system -- lookup the text message of the specified name
	virtual client_textmessage_t* TextMessageGet(const char* name) = 0;
	virtual client_textmessage_t* TextNetworkMessageGet(int messageIndex) = 0;
	// Print a message to the server log file
	virtual void LogPrint(const char* text) = 0;
	virtual bool IsLoggingToFile() = 0;
	virtual bool LevelHasWater() = 0;
	// A solid entity moved, update spatial partition
	virtual void SolidMoved(edict_t* entity, ICollideable* collideable, const Vector* previousOrigin, bool surroundingBoundsOnly) = 0;
	// A trigger entity moved, update spatial partition
	virtual void TriggerMoved(edict_t* entity, bool surroundingBoundsOnly) = 0;
	// Create/destroy a custom spatial partition
	virtual ISpatialPartition* CreateSpatialPartition(const Vector& worldMins, const Vector& worldMaxs) = 0;
	virtual void DestroySpatialPartition(ISpatialPartition* partition) = 0;
	// This returns which entities, to the best of the server's knowledge, the client currently knows about.
	// This is really which entities were in the snapshot that this client last acked.
	// This returns a bit vector with one bit for each entity.
	//
	// USE WITH CARE. Whatever tick the client is really currently on is subject to timing and
	// ordering differences, so you should account for about a quarter-second discrepancy in here.
	// Also, this will return NULL if the client doesn't exist or if this client hasn't acked any frames yet.
	//
	// iClientIndex is the CLIENT index, so if you use pPlayer->entindex(), subtract 1.
	virtual const void* GetEntityTransmitBitsForClient(int clientIndex) = 0;
	// Is the game paused?
	virtual bool IsPaused() = 0;
	virtual float GetTimescale() = 0;
	// Marks the filename for consistency checking.  This should be called after precaching the file.
	virtual void ForceExactFile(const char* filename) = 0;
	virtual void ForceModelBounds(const char* filename, const Vector& mins, const Vector& maxs) = 0;
	virtual void ClearSaveDirAfterClientLoad() = 0;
	// Sets a USERINFO client ConVar for a fakeclient
	virtual void SetFakeClientConVarValue(edict_t* player, const char* name, const char* value) = 0;
	// Marks the material (vmt file) for consistency checking.  If the client and server have different
	// contents for the file, the client's vmt can only use the VertexLitGeneric shader, and can only
	// contain $baseTexture and $bumpmap vars.
	virtual void ForceSimpleMaterial(const char* filename) = 0;
	// Is the engine in Commentary mode?
	virtual int IsInCommentaryMode() = 0;
	// Returns true if the engine is an internal build. i.e. is using the internal bugreporter.
	virtual bool IsInternalBuild() = 0;
	// Called when relevant edict state flags change.
	virtual void NotifyEdictFlagsChange(int edictIndex) = 0;
	// Only valid during CheckTransmit. Also, only the PVS, networked areas, and
	// m_pTransmitInfo are valid in the returned strucutre.
	virtual const CCheckTransmitInfo* GetPrevCheckTransmitInfo(edict_t* player) = 0;
	virtual CSharedEdictChangeInfo* GetSharedEdictChangeInfo() = 0;
	// Tells the engine we can immdiately re-use all edict indices
	// even though we may not have waited enough time
	virtual void AllowImmediateEdictReuse() = 0;
	virtual bool IsImmediateEdictReuseAllowed() = 0;
	virtual IChangeInfoAccessor* GetChangeAccessor(const edict_t* edict) = 0;
	// Name of most recently load .sav file
	virtual const char* GetMostRecentlyLoadedFileName() = 0;
	virtual const char* GetSaveFileName() = 0;
	virtual bool IsSaveEnabled() = 0;
	virtual int GetAppID() = 0;
	virtual bool IsLowViolence() = 0;
	virtual bool IsAnyClientLowViolence() = 0;
	// Call this to find out the value of a cvar on the client.
	//
	// It is an asynchronous query, and it will call IServerGameDLL::OnQueryCvarValueFinished when
	// the value comes in from the client.
	//
	// Store the return value if you want to match this specific query to the OnQueryCvarValueFinished call.
	// Returns InvalidQueryCvarCookie if the entity is invalid.
	virtual int StartQueryCvarValue(edict_t* player, const char* name) = 0;
	virtual void InsertServerCommand(const char* command) = 0;
	// Fill in the player info structure for the specified player index (name, model, etc.)
	virtual bool GetPlayerInfo(int entityIndex, player_info_t* info) = 0;
	// Returns true if this client has been fully authenticated by Steam
	virtual bool IsClientFullyAuthenticated(edict_t* player) = 0;
	// This makes the host run 1 tick per frame instead of checking the system timer to see how many ticks to run in a certain frame.
	// i.e. it does the same thing timedemo does.
	virtual void SetDedicatedServerBenchmarkMode(bool enabled) = 0;
	virtual bool IsSplitScreenPlayer(int entityIndex) = 0;
	virtual edict_t* GetSplitScreenPlayerAttachToEdict(int entityIndex) = 0;
	virtual int GetNumSplitScreenUsersAttachedToEdict(int entityIndex) = 0;
	virtual edict_t* GetSplitScreenPlayerForEdict(int entityIndex, int splitScreenSlot) = 0;
	virtual bool IsOverrideLoadGameEntsOn() = 0;
	virtual void ForceFlushEntity(int entityIndex) = 0;
	virtual ISPSharedMemory* GetSinglePlayerSharedMemorySpace(const char* name, int entityIndex) = 0;
	virtual void* AllocLevelStaticData(size_t bytes) = 0;
	virtual bool IsMapReslistGenerationEnabled() = 0;
	virtual bool IsGeneratingMapReslist() = 0;
	virtual bool IsPlayingDemo() = 0;
	virtual void SetPaused(bool paused, bool force) = 0;
	virtual void SetTimescale(float scale) = 0;
	// Methods to set/get a gamestats data container so client & server running in same process can send combined data
	virtual void SetGamestatsData(CGamestatsData* data) = 0;
	virtual CGamestatsData* GetGamestatsData() = 0;
	virtual void SetAchievementMgr(IAchievementMgr* manager) = 0;
	virtual IAchievementMgr* GetAchievementMgr() = 0;
	// Send a client command keyvalues
	// keyvalues are deleted inside the function
	virtual void ClientCommandKeyValues(edict_t* player, KeyValues* command) = 0;
	virtual void MarkTeamsAsBalancedOn() = 0;
	virtual void MarkTeamsAsBalancedOff() = 0;
	virtual void RefreshPlayerSkillRatings() = 0;
	virtual void SetPlayerTeam(edict_t* player, int team) = 0;
	virtual int GetPlayerTeam(edict_t* player) = 0;
	virtual int GetPlayerMMDebugFlags(edict_t* player) = 0;
	virtual void DisconnectPlayer(edict_t* player, const char* reason) = 0;
	virtual void ResetTeams() = 0;
	virtual void NoteMatchState(int phase, int maxRounds, int roundsIMC, int roundsMilitia, int timeLimitSec, int timePassedSec, int maxScore, int scoreIMC, int scoreMilitia) = 0;
	virtual void NoteLobbyState(int countdownRemaining, const char* nextMap) = 0;
	virtual void SendPlayersToPartyScreen(int count, const edict_t* const* players) = 0;
	virtual void SendPlayersToTraining(int count, const edict_t* const* players) = 0;
	virtual void AbortTrainingSearchesForPlayers(int count, const edict_t* const* players) = 0;
	virtual void SendPlayersToPrivateMatch(int count, const edict_t* const* players) = 0;
	virtual void AbortPrivateMatchSearchesForPlayers(int count, const edict_t* const* players) = 0;
	virtual void SendPlayersToCoopMatch(int count, const edict_t* const* players, const char* playlistName, bool force) = 0;
	virtual void SendPlayersToMatchmaking(int count, const edict_t* const* players) = 0;
	virtual void AbortMatchSearchesForPlayers(int count, const edict_t* const* players) = 0;
	virtual void AbortMatchSearchesForPlayer(const char* reason, edict_t* player) = 0;
	virtual void LogPlayerMatchStat_KilledAPilot(edict_t* player) = 0;
	virtual void LogPlayerMatchStat_Death(edict_t* player) = 0;
	virtual void LogPlayerMatchStat_EarnedXP(edict_t* player, int xp) = 0;
	virtual int GetGlobalUserCount() = 0;
	virtual int GetRegionUserCount() = 0;
	virtual int GetDatacenterUserCount() = 0;
	virtual int GetGlobalUserCountForPlaylist(const char* playlistName) = 0;
	virtual int GetRegionUserCountForPlaylist(const char* playlistName) = 0;
	virtual int GetDatacenterUserCountForPlaylist(const char* playlistName) = 0;
	virtual int GetGlobalUserCountForHashtag(const char* hashtag) = 0;
	virtual int GetRegionUserCountForHashtag(const char* hashtag) = 0;
	virtual int GetDatacenterUserCountForHashtag(const char* hashtag) = 0;
	virtual int GetGlobalUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) = 0;
	virtual int GetRegionUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) = 0;
	virtual int GetDatacenterUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) = 0;
	// Returns the SteamID of the specified player. It'll be NULL if the player hasn't authenticated yet.
	virtual uint64 GetClientSteamID(edict_t* player) = 0;
	virtual bool IsForegroundApp() = 0;
	virtual int GetClientSignonState(int clientIndex) = 0;
	virtual void WriteBandwidthStatsToFile(const char* filename) = 0;
	virtual bool IsDevErrorScreenInLockout() = 0;
	virtual int GetMapReloadCount() = 0;
	virtual int GetMaxTeams() = 0;
	virtual int GetPendingClientsCount() = 0;
	virtual void ReportTeamMatchmakingStats(const int* playerCounts, const int* lastJoinTimes, const int* lastLeaveTimes, const float* averageSkill, int teamCount) = 0;
	virtual const char* GetServerSessionId() = 0;
	virtual const char* GetBuildVersionString() = 0;
	virtual void BeginServerTelemetryBatch() = 0;
	virtual void AppendServerTelemetryEvent() = 0;
	virtual void SetPlayerHashtag(int team, const char* hashtag) = 0; // per-team name (match_myHashtag), not per client slot
	virtual void SendStatsToStatsServer(const char* stats) = 0;
	virtual bool IsOneCmdPerClientFrame() = 0;
	virtual int GetDLCMapGroupForMap(const char* mapName) = 0;
	virtual bool GetMMDebugFlag(unsigned int flag) = 0;
	virtual bool GetPlayerMMDebugFlag(edict_t* player, unsigned int flag) = 0;
	virtual void MarkLevelLoading() = 0;

protected:
	IVEngineServer() = default;
	~IVEngineServer() = default;
};



#define INTERFACEVERSION_SERVERGAMEDLL				"ServerGameDLL005"
#define INTERFACEVERSION_SERVERGAMEDLL_INT			5

class IServerGCLobby;

//-----------------------------------------------------------------------------
// Purpose: These are the interfaces that the game .dll exposes to the engine
//-----------------------------------------------------------------------------
class IServerGameDLL
{
public:
	// Initialize the game (one-time call when the DLL is first loaded )
	// Return false if there is an error during startup.
	virtual bool DLLInit(CreateInterfaceFn engineFactory, CreateInterfaceFn physicsFactory, CreateInterfaceFn fileSystemFactory, CGlobalVars* globals) = 0;
	// This is called when a new game is started. (restart, map)
	virtual bool GameInit() = 0;
	// Called any time a new level is started (after GameInit() also on level transitions within a game)
	virtual bool LevelInit(const char* mapName, const char* mapEntities, const char* oldLevel, const char* landmarkName, bool loadGame, bool background) = 0;
	// The server is about to activate
	virtual void ServerActivate(edict_t* edictList, int edictCount, int clientMax) = 0;
	// The server should run physics/think on all edicts
	virtual void GameFrame(bool simulating) = 0;
	// Called once per simulation frame on the final tick
	virtual void PreClientUpdate(bool simulating) = 0;
	// Called when a level is shutdown (including changing levels)
	virtual void LevelShutdown() = 0;
	// This is called when a game ends (server disconnect, death, restart, load)
	// NOT on level transitions within a game
	virtual void GameShutdown() = 0;
	// Called once during DLL shutdown
	virtual void DLLShutdown() = 0;
	// Get the simulation interval (must be compiled with identical values into both client and game .dll for MOD!!!)
	// Right now this is only requested at server startup time so it can't be changed on the fly, etc.
	virtual float GetTickInterval() const = 0;
	// Give the list of datatable classes to the engine.  The engine matches class names from here with
	//  edict_t::classname to figure out how to encode a class's data for networking
	virtual ServerClass* GetAllServerClasses() = 0;
	virtual bool ServerClassesAreLocked() = 0;
	virtual void LockServerClasses() = 0;
	// Returns string describing current .dll.  e.g., TeamFortress 2, Half-Life 2.
	//  Hey, it's more descriptive than just the name of the game directory
	virtual const char* GetGameDescription() = 0;
	// Let the game .dll allocate it's own network/shared string tables
	virtual void CreateNetworkStringTables() = 0;
	// Save/restore system hooks
	virtual CSaveRestoreData* SaveInit(int size) = 0;
	virtual void SaveWriteFields(CSaveRestoreData* data, const char* name, void* baseData, datamap_t* map, typedescription_t* fields, int count) = 0;
	virtual void SaveReadFields(CSaveRestoreData* data, const char* name, void* baseData, datamap_t* map, typedescription_t* fields, int count) = 0;
	virtual void SaveGlobalState(CSaveRestoreData* data) = 0;
	virtual void RestoreGlobalState(CSaveRestoreData* data) = 0;
	virtual void PreSave(CSaveRestoreData* data) = 0;
	virtual void Save(CSaveRestoreData* data) = 0;
	virtual void GetSaveComment(char* comment, int maxLength, float minutes, float seconds, bool noTime = false) = 0;
	virtual void WriteSaveHeaders(CSaveRestoreData* data) = 0;
	virtual void ReadRestoreHeaders(CSaveRestoreData* data) = 0;
	virtual void Restore(CSaveRestoreData* data, bool createPlayers) = 0;
	virtual bool IsRestoring() = 0;
	virtual bool SupportsSaveRestore() = 0;
	// Returns the number of entities moved across the transition
	virtual int CreateEntityTransitionList(CSaveRestoreData* data, int levelMask) = 0;
	// Build the list of maps adjacent to the current map
	virtual void BuildAdjacentMapList() = 0;
	// Retrieve info needed for parsing the specified user message
	virtual bool GetUserMessageInfo(int messageType, char* name, int maxNameLength, int& size) = 0;
	// Hand over the StandardSendProxies in the game DLL's module.
	virtual CStandardSendProxies* GetStandardSendProxies() = 0;
	// Called once during startup, after the game .dll has been loaded and after the client .dll has also been loaded
	virtual void PostInit() = 0;
	// Called once per frame even when no level is loaded...
	virtual void Think(bool finalTick) = 0;
	virtual void PreSaveGameLoaded(const char* saveName, bool currentlyInGame) = 0;
	virtual void GetNETConfigDisableFunction(void (**function)()) = 0;
	virtual void GetNETGetLoopPacketFunction(netpacket_t* (**function)(int socket, void* packetBuffer)) = 0;
	// Returns true if the game DLL wants the server not to be made public.
	// Used by commentary system to hide multiplayer commentary servers from the master.
	virtual bool ShouldHideServer() = 0;
	virtual void InvalidateMdlCache() = 0;
	// * This function is new with version 6 of the interface.
	//
	// This is called when a query from IServerPluginHelpers::StartQueryCvarValue is finished.
	// iCookie is the value returned by IServerPluginHelpers::StartQueryCvarValue.
	// Added with version 2 of the interface.
	virtual void OnQueryCvarValueFinished(QueryCvarCookie_t cookie, edict_t* entity, EQueryCvarValueStatus status, const char* name, const char* value) = 0;
	virtual void PostToolsInit() = 0;
	virtual void ApplyGameSettings(KeyValues* settings) = 0;
	virtual void GetMatchmakingTags(char* buffer, unsigned long long bufferSize) = 0;
	virtual void ServerHibernationUpdate(bool hibernating) = 0;
	virtual bool ShouldPreferSteamAuth() = 0;
	virtual bool ChangePlayersTeam(edict_t* player, int team) = 0;
	virtual int GetPlayerGeneration(edict_t* player) = 0;
	virtual int GetPlayerLevel(edict_t* player) = 0;
	virtual void SetPlayerSkill(edict_t* player, float skill, float uncertainty, int skillCount) = 0;
	virtual void SetPlayerMatchAdminRole(edict_t* player, int role) = 0;
	virtual void GetPlayerMicStatus(edict_t* player, bool* hasMic, bool* inPartyChat) = 0;
	virtual void FinalizePersistentDataForPlayer(edict_t* player) = 0;
	virtual void SetTeamSkill(int team, float skill, float uncertainty) = 0;
	virtual void GetTeamSkill(int team, float* skill, float* uncertainty) = 0;
	virtual void BeginTeamSkillUpdate() = 0;
	virtual void EndTeamSkillUpdate() = 0;
	virtual int GetTeamCount() = 0;
	virtual int GetTeamScore(int team) = 0;
	virtual int GetTeamPlayerCount(int team) = 0;
	virtual const char* GetTeamName(int team) = 0;
	virtual void SetTeamName(int team, const char* name) = 0;
	virtual void SetTeamStatsFromIntegers(int team, const char* label, int first, int second, int third, int fourth) = 0;
	virtual void SetTeamStatsWithScoreText(int team, const char* label, const char* first, int second, int third, int fourth) = 0;
	virtual void SetTeamStats(int team, int first, int second, int third) = 0;
	virtual void ClearRecentMatchScores() = 0;
	virtual void ClearRecentMapNames() = 0;
	virtual void OnPlaylistChanged(const char* playlistName) = 0;
	virtual void OnModelCacheInvalidated(unsigned int modelType, unsigned short modelHandle) = 0;
	virtual void OnHostFrameStart() = 0;
	virtual void OnHostFrameEnd() = 0;
	virtual void OnSpike() = 0;
	virtual void OnSendSnapshot(int clientIndex, int snapshotTick) = 0;
	virtual void GetKillReplayEntityList(int clientIndex, int* entityIndices, int* entityCount, int capacity) = 0;
	virtual void OnReceivedSayTextMessage(int clientIndex, char* text, bool teamChat) = 0;
	virtual void SetPlayerPlatformPartyInfo(edict_t* player, unsigned long long platformUserId, unsigned long long partyLeaderUserId, edict_t* partyLeader, bool partyFlag) = 0;
	virtual void ConnectScriptDebugger() = 0;
	virtual void SetScriptDebuggerAutoLaunch(bool enable) = 0;

protected:
	IServerGameDLL() = default;
	~IServerGameDLL() = default;
};


//-----------------------------------------------------------------------------
// Just an interface version name for the random number interface
// See vstdlib/random.h for the interface definition
// NOTE: If you change this, also change VENGINE_CLIENT_RANDOM_INTERFACE_VERSION in cdll_int.h
//-----------------------------------------------------------------------------
#define VENGINE_SERVER_RANDOM_INTERFACE_VERSION	"VEngineRandom001"

#define INTERFACEVERSION_SERVERGAMEENTS			"ServerGameEnts001"
//-----------------------------------------------------------------------------
// Purpose: Interface to get at server entities
//-----------------------------------------------------------------------------
abstract_class IServerGameEnts
{
public:
	virtual					~IServerGameEnts()	{}

	// Only for debugging. Set the edict base so you can get an edict's index in the debugger while debugging the game .dll
	virtual void			SetDebugEdictBase(edict_t *base) = 0;
	
	// The engine wants to mark two entities as touching
	virtual void			MarkEntitiesAsTouching( edict_t *e1, edict_t *e2 ) = 0;

	// Frees the entity attached to this edict
	virtual void			FreeContainingEntity( edict_t * ) = 0; 

	// This allows the engine to get at edicts in a CGameTrace.
	virtual edict_t*		BaseEntityToEdict( CBaseEntity *pEnt ) = 0;
	virtual CBaseEntity*	EdictToBaseEntity( edict_t *pEdict ) = 0;

	// This sets a bit in pInfo for each edict in the list that wants to be transmitted to the 
	// client specified in pInfo.
	//
	// This is also where an entity can force other entities to be transmitted if it refers to them
	// with ehandles.
	virtual void			CheckTransmit( CCheckTransmitInfo *pInfo, const unsigned short *pEdictIndices, int nEdicts ) = 0;
};

#define INTERFACEVERSION_SERVERGAMECLIENTS				"ServerGameClients003"

//-----------------------------------------------------------------------------
// Purpose: Player / Client related functions
//-----------------------------------------------------------------------------
class IServerGameClients
{
public:
	// Get server maxplayers and lower bound for same
	virtual void GetPlayerLimits(int& minplayers, int& maxplayers, int& defaultMaxPlayers) const = 0;
	// Client is connecting to server ( return false to reject the connection )
	//	You can specify a rejection message by writing it into reject
	virtual bool ClientConnect(edict_t* entity, const char* name, const char* address, char* reject, int maxRejectLength) = 0;
	// Client is going active
	// If bLoadGame is true, don't spawn the player because its state is already setup.
	virtual void ClientActive(edict_t* entity, bool loadGame) = 0;
	virtual void ClientFullyConnect(edict_t* entity) = 0;
	// Client is disconnecting from server
	virtual void ClientDisconnect(edict_t* entity) = 0;
	// Client is connected and should be put in the game
	virtual void ClientPutInServer(edict_t* entity, const char* playerName) = 0;
	// The client has typed a command at the console
	virtual void ClientCommand(edict_t* entity, const CCommand& command) = 0;
	// Sets the client index for the client who typed the command into his/her console
	virtual void SetCommandClient(int index) = 0;
	// A player changed one/several replicated cvars (name etc)
	virtual void ClientSettingsChanged(edict_t* entity) = 0;
	// A block of CUserCmds has arrived from the user, decode them and buffer for execution during player simulation
	virtual float ProcessUsercmds(edict_t* player, bf_read* buffer, int numcmds, int totalcmds, int droppedPackets, bool ignore, bool paused) = 0;
	virtual void PostClientMessagesSent() = 0;
	// For players, looks up the CPlayerState structure corresponding to the player
	virtual CPlayerState* GetPlayerState(edict_t* player) = 0;
	// Get the ear position for a specified client
	virtual void ClientEarPosition(edict_t* entity, Vector* earOrigin) = 0;
	// Anything this game .dll wants to add to the bug reporter text (e.g., the entity/model under the picker crosshair)
	//  can be added here
	virtual void GetBugReportInfo(char* buffer, int bufferLength) = 0;
	// A user has had their network id setup and validated
	virtual void NetworkIDValidated(const char* userName, const char* networkID) = 0;
	virtual int GetMaxSplitscreenPlayers() = 0;
	virtual int GetMaxHumanPlayers() = 0;
	// The client has submitted a keyvalues command
	virtual void ClientCommandKeyValues(edict_t* entity, KeyValues* keyValues) = 0;
	virtual void SendPlayerScreenshot(edict_t* entity, const void* jpegData, unsigned int jpegSize) = 0;
	virtual void SetPlayerName(edict_t* entity, const char* playerName) = 0;
	virtual const char* GetPlayerName(edict_t* entity) = 0;

protected:
	IServerGameClients() = default;
	~IServerGameClients() = default;
};


#define INTERFACEVERSION_UPLOADGAMESTATS		"ServerUploadGameStats001"

abstract_class IUploadGameStats
{
public:
	// Note that this call will block the server until the upload is completed, so use only at levelshutdown if at all.
	virtual bool UploadGameStats( 
		char const *mapname,				// Game map name
		unsigned int blobversion,			// Version of the binary blob data
		unsigned int blobsize,				// Size in bytes of blob data
		const void *pvBlobData ) = 0;		// Pointer to the blob data.

	// Call when created to init the CSER connection
	virtual void InitConnection( void ) = 0;

	// Call periodically to poll steam for a CSER connection
	virtual void UpdateConnection( void ) = 0;

	// If user has disabled stats tracking, do nothing
	virtual bool IsGameStatsLoggingEnabled() = 0;

	// Gets a non-personally identifiable unique ID for this steam user, used for tracking total gameplay time across
	//  multiple stats sessions, but isn't trackable back to their Steam account or id.
	// Buffer should be 16 bytes, ID will come back as a hexadecimal string version of a GUID
	virtual void GetPseudoUniqueId( char *buf, size_t bufsize ) = 0;

	// For determining general % of users running using cyber cafe accounts...
	virtual bool IsCyberCafeUser( void ) = 0;

	// Only works in single player
	virtual bool IsHDREnabled( void ) = 0;
};

#define INTERFACEVERSION_PLUGINHELPERSCHECK		"PluginHelpersCheck001"

//-----------------------------------------------------------------------------
// Purpose: allows the game dll to control which plugin functions can be run
//-----------------------------------------------------------------------------
abstract_class IPluginHelpersCheck
{
public:
	virtual bool CreateMessage( const char *plugin, edict_t *pEntity, DIALOG_TYPE type, KeyValues *data ) = 0;
};

//-----------------------------------------------------------------------------
// Purpose: Interface exposed from the client .dll back to the engine for specifying shared .dll IAppSystems (e.g., ISoundEmitterSystem)
//-----------------------------------------------------------------------------
abstract_class IServerDLLSharedAppSystems
{
public:
	virtual int	Count() = 0;
	virtual char const *GetDllName( int idx ) = 0;
	virtual char const *GetInterfaceName( int idx ) = 0;
};

#define SERVER_DLL_SHARED_APPSYSTEMS		"VServerDllSharedAppSystems001"

#define INTERFACEVERSION_SERVERGAMETAGS		"ServerGameTags001"

//-----------------------------------------------------------------------------
// Purpose: querying the game dll for Server cvar tags
//-----------------------------------------------------------------------------
abstract_class IServerGameTags
{
public:
	// Get the list of cvars that require tags to show differently in the server browser
	virtual void			GetTaggedConVarList( KeyValues *pCvarTagList ) = 0;
};

//-----------------------------------------------------------------------------
// Purpose: Provide hooks for the GC based lobby system
//-----------------------------------------------------------------------------
abstract_class IServerGCLobby
{
public:
	virtual bool HasLobby() const = 0;
	virtual bool SteamIDAllowedToConnect( const CSteamID &steamId ) const = 0;
	virtual void UpdateServerDetails(void) = 0;
	virtual bool ShouldHibernate() = 0;

	virtual bool MatchAllowsNameChanges() = 0;
	virtual bool GetPlayerGCMatchName( const CSteamID &steamId, char *pszOutGCMatchName, size_t nGCMatchNameLen ) = 0;
};

#endif // EIFACE_H
