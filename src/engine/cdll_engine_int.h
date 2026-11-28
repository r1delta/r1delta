//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef CDLL_ENGINE_INT_H
#define CDLL_ENGINE_INT_H
#ifdef _WIN32
#pragma once
#endif


#include "cdll_int.h"

class IVModelRender;
class IClientLeafSystemEngine;
class ClientClass;

bool ClientDLL_Load( void );
void ClientDLL_Unload ( void );
void ClientDLL_Init( void );
void ClientDLL_Connect( void );
void ClientDLL_Disconnect();
void ClientDLL_Shutdown( void );
void ClientDLL_GameInit();
void ClientDLL_GameShutdown();
void ClientDLL_HudVidInit( void );
void ClientDLL_ProcessInput( void );
void ClientDLL_Update( void );
void ClientDLL_VoiceStatus( int entindex, int iSsSlot, bool bTalking );
// returns false if the player can't hear the other client due to game rules (eg. the other team)
bool ClientDLL_IsPlayerAudible( int iPlayerIndex );
// Returns the index of the entity the local player is spectating, if any, otherwise returns -1
int  ClientDLL_GetSpectatorTarget( ClientDLLObserverMode_t *pObserverMode );
void ClientDLL_FrameStageNotify( ClientFrameStage_t frameStage );
ClientClass *ClientDLL_GetAllClasses( void );
CreateInterfaceFn ClientDLL_GetFactory( void );
void ClientDLL_OnActiveSplitscreenPlayerChanged( int slot );
void ClientDLL_OnSplitScreenStateChanged();
vgui::VPANEL ClientDLL_GetFullscreenClientDLLVPanel( void );

//-----------------------------------------------------------------------------
// slow routine to draw a physics model
//-----------------------------------------------------------------------------
void DebugDrawPhysCollide( const CPhysCollide *pCollide, IMaterial *pMaterial, const matrix3x4_t& transform, const color32 &color, bool drawAxes );

#ifndef DEDICATED
extern IBaseClientDLL *g_ClientDLL;
#endif

extern IVModelRender* modelrender;
extern ClientClass *g_pClientClasses;
extern IClientLeafSystemEngine* clientleafsystem;
extern bool scr_drawloading;

class CEngineClient : public IVEngineClient
{
public:
	CEngineClient() = delete;
	~CEngineClient() = delete;
	CEngineClient(const CEngineClient&) = delete;
	CEngineClient& operator=(const CEngineClient&) = delete;

	void ShutdownOutgameWorld() override;
	void PrecacheOutgameWorldModel(const char* modelName) override;
	bool LoadOutgameWorldMap(const char* mapName) override;
	C_BaseAnimating* CreateOutgameWorldAnimating(const char* modelName) override;
	void ProcessAsyncModelLoads() override;
	Vector GetLightForPoint(Vector& pos, bool bClamp, const float skyScale, Vector* sunColor) override;
	void GetLightingStateForPoint() override;
	bool MountResourceVPK(const char* path, int mountType, bool failIfMissing) override;
	void WaitForResourceVPKLoads() override;
	void UnmountResourceVPK() override;
	const char* GetMountedResourceVPK() override;
	void SetLevelPrecacheComplete(bool complete) override;
	void CloudMaskSetTexture(const char* cloudmask) override;
	void CloudMaskSetMatrix(VMatrix* lookup) override;
	void CloudMaskGetSample(Vector* org, Vector* color) override;
	const char* ParseFile(const char* data, char* token, int maxlen) override;
	bool CopyLocalFile(const char* source, const char* destination) override;
	void GetScreenSize(int& w, int& h) override;
	int GetScreenHeight() override;
	void ServerCmd(const char* szCmdString, bool bReliable) override;
	void ClientCmd(const char* szCmdString) override;
	bool GetPlayerInfo(int ent_num, player_info_s* pinfo) override;
	bool IsTalking(int ent_num, int ssSlot) override;
	int GetPlayerForUserID(int userID) override;
	client_textmessage_t* TextMessageGet(const char* pName) override;
	client_textmessage_t* TextNetworkMessageGet(const int networkMessageIndex) override;
	bool Con_IsVisible() override;
	int GetLocalViewPlayer() override;
	int GetLocalClientPlayer() override;
	int EngineClient_GetViewEntity(int splitscreenSlot) override;
	int GetReplayVictimEntIndex(int splitscreenSlot) override;
	model_t* LoadModel(const char* pName) override;
	bool ShouldStartPVS() override;
	void UnloadUnreferencedModels() override;
	void GetShadowPvsData(ShadowPvsData** shadowPvsData) override;
	void SetClientFxCreating(bool creating) override;
	float GetLatestTimeStamp() override;
	float GetCurrentSnapshotTime() override;
	bool GetOverrideViewAngles(QAngle& worldViewAngles, OverrideViewAnglesSource& source, int playerIndex) override;
	void SetOverrideViewAngles(QAngle& worldViewAngles, OverrideViewAnglesSource source, int playerIndex, int commandNumber) override;
	void ClearOverrideViewAngles() override;
	void Engine_GetViewAngles(QAngle& va) override;
	void Engine_SetViewAngles(QAngle& va) override;
	bool GetControlsTurnedThisFrame() override;
	void SetControlsTurnedThisFrame(bool newVal) override;
	int GetMaxClients() override;
	bool IsUsingNetworkDeltas() override;
	int GetSnapshotForEntity(IClientEntity* ent) override;
	float GetNetworkDeltaBufferPercentUsed() override;
	const char* GetPlaylistVersionString() override;
	int GetPlaylistVersionNum() override;
	bool IsPlaylistDataReady() override;
	int GetNumPlaylists() override;
	const char* GetPlaylistName(int playlistIndex) override;
	const char* GetPlaylistVar(const char* playlistName, const char* varName) override;
	const char* GetPlaylistVarOriginal(const char* playlistName, const char* varName) override;
	bool SetCurrentPlaylist(const char* playlistName) override;
	const char* GetCurrentPlaylistName() override;
	const char* GetCurrentPlaylistName_Safe() override;
	const char* GetCurrentPlaylistVar(const char* varName) override;
	const char* GetCurrentPlaylistVarOriginal(const char* varName) override;
	int GetMapCountForPlaylist(const char* playlistName) override;
	int GetMapCountForCurrentPlaylist() override;
	const char* GetPlaylistMapByIndex(const char* playlistName, int mapIndex) override;
	const char* GetCurrentPlaylistMapByIndex(const char* unusedPlaylistName, int mapIndex) override;
	const char* GetPlaylistGamemodeByIndex(const char* playlistName, int mapIndex) override;
	const char* GetCurrentPlaylistGamemodeByIndex(const char* unusedPlaylistName, int mapIndex) override;
	bool IsPrivateMatch() override;
	bool IsCoopMatch() override;
	int GetGlobalActiveTeamCount() override;
	const char* GetGlobalActiveTeamName(int teamIndex) override;
	int GetNumSuggestedTeamNames() override;
	bool GetTeamNameSuggestion(int suggestionIndex, const char** name, const char** source) override;
	void StartMatchmaking() override;
	void StopMatchmaking() override;
	bool AreWeMatchmaking() override;
	MatchmakingServerSearchState GetMatchmakingEmptyServerSearchStatus(int* serverIndex, int* serverCount, unsigned int* errorIndex) override;
	bool Origin_IsEnabled() override;
	bool Origin_IsOnline() override;
	bool Origin_IsReady() override;
	bool Origin_IsJoinable() override;
	bool Origin_IsOverlayAvailable() override;
	int Origin_GetErrorLevel() override;
	void Origin_ReInitialize() override;
	void Origin_RequestTicket() override;
	bool Origin_ShowInviteFriendsDialog() override;
	void Origin_AddRecentlyPlayedWith() override;
	bool Durango_InErrorScreen() override;
	const char* Durango_GetErrorString() override;
	void Durango_ShowAccountPicker() override;
	void Durango_GoToSplashScreen() override;
	bool Durango_InSplashScreen() override;
	bool Durango_IsSigningIn() override;
	bool Durango_IsSignedIn() override;
	bool Durango_SkippedSignIn() override;
	bool Durango_IsControllerDisconnected() override;
	bool Durango_IsSuspended() override;
	bool Durango_IsOnline() override;
	uint64 Durango_GetXUID() override;
	const char* Durango_GetGameDisplayName() override;
	bool Durango_HasPermissionToPlayMultiplayer() override;
	bool Durango_IsGuest() override;
	int Durango_GetNumPartyMembers() override;
	void Durango_CreatePartyOfOneIfRequired() override;
	bool Durango_CanInviteFriends() override;
	bool Durango_InviteFriends() override;
	bool Durango_HasInvite() override;
	bool Durango_AcceptInvite() override;
	void Durango_OnLobbySessionStart(int gamemodeId, int difficultyLevelId) override;
	void Durango_OnPlaySessionEnd() override;
	void Durango_OnMultiplayerRoundStart(int gamemodeId, int mapId, int difficultyLevelId, int roundId, int matchTypeId) override;
	void Durango_SetGameProgress(float progress) override;
	void Durango_SetSpProgress() override;
	bool Durango_ShowHelpWindow() override;
	bool Durango_IsGameFullyInstalled() override;
	bool Durango_IsJoinable() override;
	void Durango_OpenPartyApp() override;
	void GetDefaultResolution(int* width, int* height) override;
	int GetClientFrameCount() override;
	int GetMaxClientFrames() override;
	void ShowPlayerProfileCard(uint64 userId) override;
	bool IsMatchmakingDeveloperMode() override;
	void GetPlaylistDebugUserCounts(int* first, int* second, int* third) override;
	void GetPlaylistUserCounts(const char* playlistName, int* first, int* second, int* third) override;
	const char* Key_LookupBinding(const char* binding) override;
	const char* Key_BindingForKey(ButtonCode_t code) override;
	void StartKeyTrapMode() override;
	bool CheckDoneKeyTrapping(ButtonCode_t& code) override;
	bool IsInGame() override;
	bool IsConnected() override;
	bool IsDrawingLoadingImage() override;
	void HideLoadingPlaque() override;
	int GetTeam() override;
	void Con_NPrintf(int pos, const char* fmt, ...) override;
	void Con_NXPrintf(const con_nprint_s* info, const char* fmt, ...) override;
	const char* GetGameDirectory() override;
	int GameLumpVersion(int lumpId) const override;
	int GameLumpSize(int lumpId) const override;
	bool LoadGameLump(int lumpId, void* buffer, int size) override;
	void LinearToGamma(float* linear, float* gamma) override;
	float LightStyleValue(int style) override;
	void ComputeDynamicLighting(const Vector& point, const Vector* normal, Vector& color) override;
	void GetAmbientLightColor(Vector& color) override;
	int GetDXSupportLevel() override;
	bool SupportsHDR() override;
	void IN_Accumulate() override;
	const char* GetLevelName() override;
	const char* GetLevelNameShort() override;
	bool GetLevelIsLobby() override;
	bool GetLevelIsTraining() override;
	IVoiceTweak_s* GetVoiceTweakAPI() override;
	void EngineStats_BeginFrame() override;
	void EngineStats_EndFrame() override;
	void FireEvents() override;
	void ComputeLighting(const Vector& point, const Vector* normal, bool clamp, float skyScale, Vector* sunColor, Vector* cloudMask, Vector& color) override;
	void* SaveAllocMemory(size_t count, size_t size) override;
	void SaveFreeMemory(void* memory) override;
	INetChannelInfo* GetNetChannelInfo() override;
	void DebugDrawPhysCollide(const CPhysCollide* collide, IMaterial* material, matrix3x4_t& transform, const color32& color) override;
	bool IsPausedDuringPause() override;
	const char* GetModelName(model_t* model) override;
	void CheckPoint(const char* name) override;
	bool IsPlayingDemo() override;
	bool IsRecordingDemo() override;
	bool IsPlayingTimeDemo() override;
	int GetDemoRecordingTick() override;
	int GetDemoPlaybackTick() override;
	int GetDemoPlaybackStartTick() override;
	float GetDemoPlaybackTimeScale() override;
	int GetDemoPlaybackTotalTicks() override;
	bool IsPaused() override;
	bool IsFreeCam() override;
	float GetTimescale() override;
	bool IsTakingScreenshot() override;
	bool IsWatchingServerDemo() override;
	bool IsServerDemoStopped() override;
	bool Replay_IsEnabled() override;
	bool IsWatchingReplay() override;
	ReplayType GetReplayType() override;
	bool ReplayIsRoundWinning() override;
	bool NewPredictionSnapshotReceived() override;
	bool IsLevelMainMenuBackground() override;
	void GetMainMenuBackgroundName(char* destination, int destinationLength) override;
	void GetUILanguage(char* dest, int destlen) override;
	const char* GetMapEntitiesString() override;
	bool IsInEditMode() override;
	float GetScreenAspectRatio(int viewportWidth, int viewportHeight) override;
	bool REMOVED_SteamRefreshLogin(const char* password, bool secure) override;
	bool REMOVED_SteamProcessCall(bool& finished) override;
	unsigned int GetEngineBuildNumber() override;
	const char* GetProductVersionString() override;
	void GrabPreColorCorrectedFrame(int x, int y, int width, int height) override;
	bool IsHammerRunning() const override;
	void ClientSayText(const char* text, bool teamOnly) override;
	void ExecuteClientCmd(const char* szCmdString) override;
	int GetAppID() override;
	void ClientCmd_Unrestricted(const char* command) override;
	void SetRestrictServerCommands(bool restrict) override;
	void SetRestrictClientCommands(bool restrict) override;
	bool CopyFrameBufferToMaterial(const char* pMaterialName) override;
	void ReadConfiguration() override;
	bool MapLoadFailed() override;
	void SetMapLoadFailed(bool failed) override;
	bool IsLowViolence() override;
	const char* GetMostRecentSaveGame(bool ensureExists) override;
	void SetMostRecentSaveGame(const char* fileName) override;
	void StartXboxExitingProcess() override;
	bool IsSaveInProgress() override;
	bool IsAutoSaveDangerousInProgress() override;
	unsigned int OnStorageDeviceAttached(int controller) override;
	void OnStorageDeviceDetached(int controller) override;
	const char* GetSaveDirName() override;
	void WriteScreenshot(const char* fileName) override;
	void ResetDemoInterpolation() override;
	int GetActiveSplitScreenPlayerSlot() override;
	int SetActiveSplitScreenPlayerSlot(int slot) override;
	bool SetLocalPlayerIsResolvable(const char* pchContext, int nLine, bool bResolvable) override;
	bool IsLocalPlayerResolvable() override;
	int GetSplitScreenPlayer(int nSlot) override;
	bool IsSplitScreenActive() override;
	bool IsValidSplitScreenSlot(int nSlot) override;
	int FirstValidSplitScreenSlot() override;
	int NextValidSplitScreenSlot(int nPreviousSlot) override;
	ISPSharedMemory* GetSinglePlayerSharedMemorySpace(const char* name, int entityNumber) override;
	void RegisterDemoCustomDataCallback(const char* callbackSaveID, void (*callback)(unsigned char*, size_t)) override;
	void RecordDemoCustomData(void (*callback)(unsigned char*, size_t), const void* data, size_t length) override;
	bool LoadFilmmaker() override;
	void UnloadFilmmaker() override;
	bool IsCreatingReslist() override;
	bool IsCreatingXboxReslist() override;
	void SetTimescale(float timescale) override;
	void SetGamestatsData(CGamestatsData* pGamestatsData) override;
	CGamestatsData* GetGamestatsData() override;
	const char* Key_LookupBindingEx(const char* binding, int userID, int startCount) override;
	ButtonCode_t Key_CodeForBinding(const char* binding, int userID, int startCount) override;
	void UpdateDAndELights() override;
	void SetDynamicMaterialLighting() override;
	void SetLeafFlag(int leafIndex, int flagBits) override;
	bool DoesLevelContainWater() override;
	float GetServerSimulationFrameTime() override;
	void SolidMoved(IClientEntity* entity, ICollideable* collideable, const Vector* previousOrigin, bool testSurroundingBounds) override;
	void TriggerMoved(IClientEntity* entity, bool testSurroundingBounds) override;
	bool IsInCommentaryMode() override;
	void SetBlurFade(float scale) override;
	bool IsTransitioningToLoad() override;
	void SearchPathsChangedAfterInstall() override;
	void ConfigureSystemLevel(int cpuLevel, int gpuLevel) override;
	void SetConnectionPassword(const char* password) override;
	bool IsActiveApp() override;
	bool IsForegroundApp() override;
	bool IsListenServer() override;
	void TickProgressBar() override;
	bool PumpMessagesAndCheckRenderThread() override;
	InputContextHandle_t__* GetInputContext(EngineInputContextId_t id) override;
	void GetStartupImage(char* dest, int destlen) override;
	bool IsUsingLocalNetworkBackdoor() override;
	bool SaveGame(const char* fileName, bool isXSave, char* outName, int outNameSize, char* outComment, int outCommentSize) override;
	int GetGenericMemoryStats() override;
	bool GameHasShutdownAndFlushedMemory() override;
	int GetLastAcknowledgedCommand() override;
	void FinishContainerWrites(int controller) override;
	void FinishAsyncSave() override;
	int GetServerTick() override;
	float GetNonSimulationTime() override;
	const char* GetModDirectory() override;
	bool IsAutoSaveInProgress() override;
	bool IsDevErrorScreenInLockout() override;
	void DecalNextFrame() override;
	void DecalDisableBegin() override;
	void DecalDisableEnd() override;
	void ClearAllDecals() override;
	const char* GetBuildDescription() override;
	const char* GetGameVersionString() override;
	void SetStaticMaterialLighting() override;
	void SetFreeCamEnabled(bool bEnabled) override;
	void SendToSpamLog(const char* spamText) override;
	int GetBaseSnapshotRawTick() override;
	int GetFutureSnapshotRawTick() override;
	void SendStatsToStatsServer(const char* stats) override;
	bool IsOneCmdPerClientFrame() override;
	int GetDLCMapGroupForMap(const char* mapName) override;
	bool ServerHasDLCMapGroupEnabled(int mapGroup) override;
	bool IsDLCMapGroupEnabledForLocalPlayer(int mapGroup) override;
	bool DoWeHaveRequiredDLCForPlaylist(const char* playlistName) override;
	bool IsThereNewDLC() override;
	void ShowDLCStore() override;
	void WriteSaveGameScreenshotOfSize(const char* fileName, int width, int height, bool pad, bool writeVTF) override;
	void WriteReplayScreenshot(WriteReplayScreenshotParams_t& params) override;

	// Explicit receiver prevents detouring to the inherited virtual-dispatch thunk.
	static const char* GetCurrentPlaylistVar(CEngineClient* engine, const char* name);
};
static_assert(sizeof(CEngineClient) == sizeof(void*));

// Checked implementation/trampoline bindings retain their existing users.
inline const char*(*v_CEngineClient__GetPlaylistVar)(CEngineClient*, const char* name);
inline const char*(*CEngineClient__GetLevelNameShort)(void);
inline CEngineClient* g_pEngineClient;


#endif // CDLL_ENGINE_INT_H
