//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: Expose the IVEngineServer implementation to engine code.
//
// $NoKeywords: $
//=============================================================================//

#ifndef VENGINESERVER_IMPL_H
#define VENGINESERVER_IMPL_H

#include "public/eiface.h"
#include "public/edict.h"
#include "tier0/platform.h"

// The engine can call its own exposed functions in here rather than 
// splitting them into naked functions and sharing.
extern IVEngineServer *g_pVEngineServer;

// Used to seed the random # stream
void SeedRandomNumberGenerator( bool random_invariant );

void InvalidateSharedEdictChangeInfos();


class CVEngineServer : public IVEngineServer
{
public:
	static constexpr size_t CLIENTCOMMAND_BUFFER_SIZE = 0x400;
	CVEngineServer() = delete;
	~CVEngineServer() = delete;
	CVEngineServer(const CVEngineServer&) = delete;
	CVEngineServer& operator=(const CVEngineServer&) = delete;

	void ProcessAsyncModelLoads() override;
	void ChangeLevel(const char* mapName, const char* landmarkName) override;
	int IsMapValid(const char* filename) override;
	bool AINMapCRC(const char* filename, unsigned int* crcResult) override;
	bool IsDedicatedServer() override;
	int IsInEditMode() override;
	KeyValues* GetLaunchOptions() override;
	void GetNETConfigDisableFunction(void (**function)()) override;
	void GetNETConfigEnableFunction(void (**function)()) override;
	void GetNETGetPacketFunction(netpacket_t* (**function)(int socket, void* packetBuffer, bool allowLoopback)) override;
	void GetNETGetLoopPacketFunction(netpacket_t* (**function)(int socket, void* packetBuffer)) override;
	int PrecacheModel(const char* name, bool preload) override;
	int PrecacheDecal(const char* name, bool preload) override;
	int PrecacheGeneric(const char* name, bool preload) override;
	bool IsModelPrecached(const char* name) const override;
	bool IsDecalPrecached(const char* name) const override;
	bool IsGenericPrecached(const char* name) const override;
	bool IsSimulatingThisFrame() override;
	uint64 GetPlayerConnectionIdentity(const edict_t* player) override;
	int GetPlayerUserId(const edict_t* player) override;
	const char* GetPlayerNetworkIDString(const edict_t* player) override;
	bool IsUserIDInUse(int userId) override;
	int GetLoadingProgressForUserID(int userId) override;
	int GetEntityCount() override;
	INetChannelInfo* GetPlayerNetInfo(int playerIndex) override;
	bool IsClientValid(int clientIndex) override;
	void PlayerTrueTeamSwitch(int playerIndex) override;
	void RequestClientScreenshot(int playerSlot, bool remote, uint16 requestId, bool fullSize) override;
	edict_t* CreateEdict(int forcedIndex) override;
	void RemoveEdict(edict_t* edict) override;
	void* PvAllocEntPrivateData(long bytes) override;
	void FreeEntPrivateData(void* memory) override;
	void* SaveAllocMemory(size_t count, size_t size) override;
	void SaveFreeMemory(void* memory) override;
	void FadeClientVolume(const edict_t* player, float fadePercent, float fadeOutSeconds, float holdTime, float fadeInSeconds) override;
	void ServerCommand(const char* str) override;
	void ServerExecute() override;
	void ClientCommand(edict_t* player, const char* format, ...) override;
	void LightStyle(int style, const char* val) override;
	void StaticDecal(const Vector& origin, int decalIndex, int entityIndex, int modelIndex, bool lowPriority) override;
	bf_write* EntityMessageBeginWithFilter(IRecipientFilter* filter, int entityIndex, ServerClass* entityClass) override;
	bf_write* EntityMessageBegin(int entityIndex, ServerClass* entityClass, bool reliable) override;
	bf_write* UserMessageBegin(IRecipientFilter* filter, int messageIndex, const char* messageName, bool replay) override;
	void MessageEnd() override;
	void ClientPrintf(edict_t* player, const char* text) override;
	void Con_NPrintf(int pos, const char* fmt, ...) override;
	void Con_NXPrintf(con_nprint_s* info, const char* fmt, ...) override;
	void Engine_SetViewIndex(const edict_t* player, const edict_t* viewEntity) override;
	int GetViewIndexForEntity(const edict_t* viewEntity) override;
	void SetPlayerReplayInflictorEncodedEHandle(const edict_t* player, int handle) override;
	void SetPlayerReplayVictim(const edict_t* player, const edict_t* victim) override;
	void CrosshairAngle(const edict_t* player, float pitch, float yaw) override;
	void GetGameDir(char* szGetGameDir, int maxlength) override;
	int CompareFileTime(const char* first, const char* second, int* comparison) override;
	bool LockNetworkStringTables(bool lock) override;
	edict_t* CreateFakeClient(const char* name, bool reportFake, int type, int team, int flags, int slot) override;
	const char* GetClientConVarValue(int clientIndex, const char* name) override;
	bool Replay_IsEnabled() override;
	edict_t* GetReplayClientEdict() override;
	void SetPlayerReplayDelay(int clientIndex, float delay, int replayType) override;
	float GetPlayerReplayDelay(int clientIndex) override;
	void ReplaySetIsRoundWinning(int clientIndex, bool roundWinning) override;
	void SetLastCmdTimeForPlayer(edict_t* player, float commandTime) override;
	void SetPredictionEnabled(int clientIndex, bool enabled) override;
	const char* ParseFile(const char* data, char* token, int maxlen) override;
	bool CopyFile(const char* source, const char* destination) override;
	void PlaybackTempEntity(IRecipientFilter& filter, float delay, const void* sender, const SendTable* table, int classID) override;
	int GetClusterForOrigin(const Vector& origin) override;
	bool LoadGameState(const char* mapName, bool createPlayers) override;
	void LoadAdjacentEnts(const char* oldLevel, const char* landmarkName) override;
	void ClearSaveDir() override;
	const char* GetMapEntitiesString() override;
	int GetNumPlaylists() override;
	const char* GetPlaylistName(int playlistIndex) override;
	const char* GetPlaylistVar(const char* playlistName, const char* varName) override;
	const char* GetPlaylistVarOriginal(const char* playlistName, const char* varName) override;
	bool SetPlaylistVarOverride(const char* name, const char* value) override;
	void ClearPlaylistVarOverrides() override;
	bool SetCurrentPlaylist(const char* playlistName) override;
	const char* GetCurrentPlaylistName() override;
	const char* GetCurrentPlaylistVar(const char* varName) override;
	const char* GetCurrentPlaylistVarOriginal(const char* varName) override;
	int GetPlaylistMapsCount(const char* playlistName) override;
	int GetCurrentPlaylistMapsCount() override;
	const char* GetPlaylistMapByIndex(const char* playlistName, int mapIndex) override;
	const char* GetCurrentPlaylistMapByIndex(const char* unusedPlaylistName, int mapIndex) override;
	const char* GetPlaylistGamemodeByIndex(const char* playlistName, int mapIndex) override;
	const char* GetCurrentPlaylistGamemodeByIndex(const char* unusedPlaylistName, int mapIndex) override;
	bool IsMatchmakingDedicatedServer() override;
	bool GetLobbyTeamsShowAsBalanced() override;
	bool Matchmaking_DoesPlayerWantToMatchmake(int clientSlot) override;
	bool IsAnyMatchSearchActive() override;
	bool IsPrivateMatch() override;
	bool IsCoopMatch() override;
	bool IsClosedMatch() override;
	client_textmessage_t* TextMessageGet(const char* name) override;
	client_textmessage_t* TextNetworkMessageGet(int messageIndex) override;
	void LogPrint(const char* text) override;
	bool IsLoggingToFile() override;
	bool LevelHasWater() override;
	void SolidMoved(edict_t* entity, ICollideable* collideable, const Vector* previousOrigin, bool surroundingBoundsOnly) override;
	void TriggerMoved(edict_t* entity, bool surroundingBoundsOnly) override;
	ISpatialPartition* CreateSpatialPartition(const Vector& worldMins, const Vector& worldMaxs) override;
	void DestroySpatialPartition(ISpatialPartition* partition) override;
	const void* GetEntityTransmitBitsForClient(int clientIndex) override;
	bool IsPaused() override;
	float GetTimescale() override;
	void ForceExactFile(const char* filename) override;
	void ForceModelBounds(const char* filename, const Vector& mins, const Vector& maxs) override;
	void ClearSaveDirAfterClientLoad() override;
	void SetFakeClientConVarValue(edict_t* player, const char* name, const char* value) override;
	void ForceSimpleMaterial(const char* filename) override;
	int IsInCommentaryMode() override;
	bool IsInternalBuild() override;
	void NotifyEdictFlagsChange(int edictIndex) override;
	const CCheckTransmitInfo* GetPrevCheckTransmitInfo(edict_t* player) override;
	CSharedEdictChangeInfo* GetSharedEdictChangeInfo() override;
	void AllowImmediateEdictReuse() override;
	bool IsImmediateEdictReuseAllowed() override;
	IChangeInfoAccessor* GetChangeAccessor(const edict_t* edict) override;
	const char* GetMostRecentlyLoadedFileName() override;
	const char* GetSaveFileName() override;
	bool IsSaveEnabled() override;
	int GetAppID() override;
	bool IsLowViolence() override;
	bool IsAnyClientLowViolence() override;
	int StartQueryCvarValue(edict_t* player, const char* name) override;
	void InsertServerCommand(const char* command) override;
	bool GetPlayerInfo(int entityIndex, player_info_t* info) override;
	bool IsClientFullyAuthenticated(edict_t* player) override;
	void SetDedicatedServerBenchmarkMode(bool enabled) override;
	bool IsSplitScreenPlayer(int entityIndex) override;
	edict_t* GetSplitScreenPlayerAttachToEdict(int entityIndex) override;
	int GetNumSplitScreenUsersAttachedToEdict(int entityIndex) override;
	edict_t* GetSplitScreenPlayerForEdict(int entityIndex, int splitScreenSlot) override;
	bool IsOverrideLoadGameEntsOn() override;
	void ForceFlushEntity(int entityIndex) override;
	ISPSharedMemory* GetSinglePlayerSharedMemorySpace(const char* name, int entityIndex) override;
	void* AllocLevelStaticData(size_t bytes) override;
	bool IsMapReslistGenerationEnabled() override;
	bool IsGeneratingMapReslist() override;
	bool IsPlayingDemo() override;
	void SetPaused(bool paused, bool force) override;
	void SetTimescale(float scale) override;
	void SetGamestatsData(CGamestatsData* data) override;
	CGamestatsData* GetGamestatsData() override;
	void SetAchievementMgr(IAchievementMgr* manager) override;
	IAchievementMgr* GetAchievementMgr() override;
	void ClientCommandKeyValues(edict_t* player, KeyValues* command) override;
	void MarkTeamsAsBalancedOn() override;
	void MarkTeamsAsBalancedOff() override;
	void RefreshPlayerSkillRatings() override;
	void SetPlayerTeam(edict_t* player, int team) override;
	int GetPlayerTeam(edict_t* player) override;
	int GetPlayerMMDebugFlags(edict_t* player) override;
	void DisconnectPlayer(edict_t* player, const char* reason) override;
	void ResetTeams() override;
	void NoteMatchState(int phase, int maxRounds, int roundsIMC, int roundsMilitia, int timeLimitSec, int timePassedSec, int maxScore, int scoreIMC, int scoreMilitia) override;
	void NoteLobbyState(int countdownRemaining, const char* nextMap) override;
	void SendPlayersToPartyScreen(int count, const edict_t* const* players) override;
	void SendPlayersToTraining(int count, const edict_t* const* players) override;
	void AbortTrainingSearchesForPlayers(int count, const edict_t* const* players) override;
	void SendPlayersToPrivateMatch(int count, const edict_t* const* players) override;
	void AbortPrivateMatchSearchesForPlayers(int count, const edict_t* const* players) override;
	void SendPlayersToCoopMatch(int count, const edict_t* const* players, const char* playlistName, bool force) override;
	void SendPlayersToMatchmaking(int count, const edict_t* const* players) override;
	void AbortMatchSearchesForPlayers(int count, const edict_t* const* players) override;
	void AbortMatchSearchesForPlayer(const char* reason, edict_t* player) override;
	void LogPlayerMatchStat_KilledAPilot(edict_t* player) override;
	void LogPlayerMatchStat_Death(edict_t* player) override;
	void LogPlayerMatchStat_EarnedXP(edict_t* player, int xp) override;
	int GetGlobalUserCount() override;
	int GetRegionUserCount() override;
	int GetDatacenterUserCount() override;
	int GetGlobalUserCountForPlaylist(const char* playlistName) override;
	int GetRegionUserCountForPlaylist(const char* playlistName) override;
	int GetDatacenterUserCountForPlaylist(const char* playlistName) override;
	int GetGlobalUserCountForHashtag(const char* hashtag) override;
	int GetRegionUserCountForHashtag(const char* hashtag) override;
	int GetDatacenterUserCountForHashtag(const char* hashtag) override;
	int GetGlobalUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) override;
	int GetRegionUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) override;
	int GetDatacenterUserCountForHashtagAndPlaylist(const char* hashtag, const char* playlistName) override;
	uint64 GetClientSteamID(edict_t* player) override;
	bool IsForegroundApp() override;
	int GetClientSignonState(int clientIndex) override;
	void WriteBandwidthStatsToFile(const char* filename) override;
	bool IsDevErrorScreenInLockout() override;
	int GetMapReloadCount() override;
	int GetMaxTeams() override;
	int GetPendingClientsCount() override;
	void ReportTeamMatchmakingStats(const int* playerCounts, const int* lastJoinTimes, const int* lastLeaveTimes, const float* averageSkill, int teamCount) override;
	const char* GetServerSessionId() override;
	const char* GetBuildVersionString() override;
	void BeginServerTelemetryBatch() override;
	void AppendServerTelemetryEvent() override;
	void SetPlayerHashtag(int team, const char* hashtag) override;
	void SendStatsToStatsServer(const char* stats) override;
	bool IsOneCmdPerClientFrame() override;
	int GetDLCMapGroupForMap(const char* mapName) override;
	bool GetMMDebugFlag(unsigned int flag) override;
	bool GetPlayerMMDebugFlag(edict_t* player, unsigned int flag) override;
	void MarkLevelLoading() override;

	// Explicit receiver prevents detouring to a virtual-dispatch thunk.
	static void ClientCommand(CVEngineServer* engine, edict_t* player, const char* format, ...);
};
static_assert(sizeof(CVEngineServer) == sizeof(void*));

inline void(*IVEngineServer__ClientCommand)(CVEngineServer*, edict_t*, const char*, ...);
inline CGlobalVars* g_ServerGlobalVariables = nullptr;
#endif // VENGINESERVER_IMPL_H

