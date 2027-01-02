//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Interfaces between the client.dll and engine
//
//===========================================================================//

#ifndef CDLL_INT_H
#define CDLL_INT_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/basetypes.h"
#include "tier1/interface.h"
#include "mathlib/mathlib.h"
#include "const.h"
#include "tier1/checksum_crc.h"
#include "datamap.h"
#include "tier1/bitbuf.h"
#include "inputsystem/ButtonCode.h"
#include "modes.h"
#include "vgui/VGUI.h"

class C_BaseAnimating;
class ISPSharedMemory;
class IClientEntity;
class ICollideable;
class CGameTrace;
typedef CGameTrace trace_t;
class IReplayFactory;
class IMaterialProxy;
struct InputEvent_t;
struct dworldlight_t;
struct ShadowPvsData;
struct con_nprint_s;
struct IVoiceTweak_s;
struct PvsData;
struct AlphaSortOrg;
struct InputContextHandle_t__;
struct WriteReplayScreenshotParams_t;
enum OverrideViewAnglesSource : int;
enum EngineInputContextId_t : int;
enum MatchmakingServerSearchState : int;
enum ReplayType : int;
enum XBoxVoiceCommand : int;

#if !defined( _X360 )
#include "common/xbox/xboxstubs.h"
#endif

//-----------------------------------------------------------------------------
// forward declarations
//-----------------------------------------------------------------------------
class ClientClass;
struct model_t;
class CSentence;
struct vrect_t;
struct cmodel_t;
class IMaterial;
class CAudioSource;
class CMeasureSection;
class SurfInfo;
class ISpatialQuery;
struct cache_user_t;
class IMaterialSystem;
class VMatrix;
struct ScreenFade_t;
struct ScreenShake_t;
class CViewSetup;
class CEngineSprite;
class CGlobalVarsBase;
class CPhysCollide;
class CSaveRestoreData;
class INetChannelInfo;
struct datamap_t;
struct typedescription_t;
class CStandardRecvProxies;
struct client_textmessage_t;
class IAchievementMgr;
class CGamestatsData;
class KeyValues;
class IFileList;
class CRenamedRecvTableInfo;
class CMouthInfo;
class IConVar;

//-----------------------------------------------------------------------------
// Purpose: This data structure is filled in by the engine when the client .dll requests information about
//  other players that the engine knows about
//-----------------------------------------------------------------------------

// Engine player info, no game related infos here
// If you change this, change the two byteswap defintions: 
// cdll_client_int.cpp and host.cpp
typedef struct player_info_s
{
	uint64			m_nVersion;
	// scoreboard information
	char			szName[MAX_PLAYER_NAME_LENGTH];
	char			m_NamePadding[0x100 - MAX_PLAYER_NAME_LENGTH];
	int				userID;
	char			m_Unknown010C[0x128];
	bool			fakeplayer;
	bool			isreplay;
	char			m_Unknown0236[0x1A];
} player_info_t;
static_assert(offsetof(player_info_t, szName) == 0x08);
static_assert(offsetof(player_info_t, userID) == 0x108);
static_assert(offsetof(player_info_t, fakeplayer) == 0x234);
static_assert(offsetof(player_info_t, isreplay) == 0x235);
static_assert(sizeof(player_info_t) == 0x250);


//-----------------------------------------------------------------------------
// Hearing info
//-----------------------------------------------------------------------------
struct AudioState_t
{
	Vector m_Origin;
	QAngle m_Angles;
	bool m_bIsUnderwater;
};


//-----------------------------------------------------------------------------
// Skybox visibility
//-----------------------------------------------------------------------------
enum SkyboxVisibility_t
{
	SKYBOX_NOT_VISIBLE = 0,
	SKYBOX_3DSKYBOX_VISIBLE,
	SKYBOX_2DSKYBOX_VISIBLE,
};

//-----------------------------------------------------------------------------
// Skybox materials
//-----------------------------------------------------------------------------
struct SkyBoxMaterials_t
{
	// order: "rt", "bk", "lf", "ft", "up", "dn"
	IMaterial *material[6];
};

//-----------------------------------------------------------------------------
// Purpose: The engine reports to the client DLL what stage it's entering so the DLL can latch events
//  and make sure that certain operations only happen during the right stages.
// The value for each stage goes up as you move through the frame so you can check ranges of values
//  and if new stages get added in-between, the range is still valid.
//-----------------------------------------------------------------------------
enum ClientFrameStage_t : int
{
	FRAME_UNDEFINED=-1,			// (haven't run any frames yet)
	FRAME_START,

	// A network packet is being recieved
	FRAME_NET_UPDATE_START,
		// Data has been received and we're going to start calling PostDataUpdate
		FRAME_NET_UPDATE_POSTDATAUPDATE_START,
		// Data has been received and we've called PostDataUpdate on all data recipients
		FRAME_NET_UPDATE_POSTDATAUPDATE_END,
	// We've received all packets, we can now do interpolation, prediction, etc..
	FRAME_NET_UPDATE_END,		

	// We're about to start rendering the scene
	FRAME_RENDER_START,
	// We've finished rendering the scene.
	FRAME_RENDER_END
};

// Used by RenderView
enum RenderViewInfo_t
{
	RENDERVIEW_UNSPECIFIED	 = 0,
	RENDERVIEW_DRAWVIEWMODEL = (1<<0),
	RENDERVIEW_DRAWHUD		 = (1<<1),
	RENDERVIEW_SUPPRESSMONITORRENDERING = (1<<2),
};

// Spectator Movement modes (mods define these i
enum ClientDLLObserverMode_t
{
	CLIENT_DLL_OBSERVER_NONE = 0,	// not in spectator mode

	CLIENT_DLL_OBSERVER_DEATHCAM,	// special mode for death cam animation
	CLIENT_DLL_OBSERVER_FREEZECAM,	// zooms to a target, and freeze-frames on them
	CLIENT_DLL_OBSERVER_FIXED,		// view from a fixed camera position
	CLIENT_DLL_OBSERVER_IN_EYE,	// follow a player in first person view
	CLIENT_DLL_OBSERVER_CHASE,		// follow a player in third person view
	CLIENT_DLL_OBSERVER_ROAMING,	// free roaming

	CLIENT_DLL_OBSERVER_OTHER,
};

//-----------------------------------------------------------------------------
// Lightcache entry handle
//-----------------------------------------------------------------------------
DECLARE_POINTER_HANDLE( LightCacheHandle_t );


//-----------------------------------------------------------------------------
// Occlusion parameters
//-----------------------------------------------------------------------------
struct OcclusionParams_t
{
	float	m_flMaxOccludeeArea;
	float	m_flMinOccluderArea;
};


//-----------------------------------------------------------------------------
// Just an interface version name for the random number interface
// See vstdlib/random.h for the interface definition
// NOTE: If you change this, also change VENGINE_SERVER_RANDOM_INTERFACE_VERSION in eiface.h
//-----------------------------------------------------------------------------
#define VENGINE_CLIENT_RANDOM_INTERFACE_VERSION	"VEngineRandom001"

// change this when the new version is incompatable with the old
#define VENGINE_CLIENT_INTERFACE_VERSION		"VEngineClient013"
#define VENGINE_CLIENT_INTERFACE_VERSION_13		"VEngineClient013"

//-----------------------------------------------------------------------------
// Purpose: Interface exposed from the engine to the client .dll
//-----------------------------------------------------------------------------
class IVEngineClient
{
public:
	virtual void ShutdownOutgameWorld() = 0;
	virtual void PrecacheOutgameWorldModel(const char* modelName) = 0;
	virtual bool LoadOutgameWorldMap(const char* mapName) = 0;
	virtual C_BaseAnimating* CreateOutgameWorldAnimating(const char* modelName) = 0;
	virtual void ProcessAsyncModelLoads() = 0;
	// Get the lighting intensivty for a specified point
	// If bClamp is specified, the resulting Vector is restricted to the 0.0 to 1.0 for each element
	virtual Vector GetLightForPoint(Vector& pos, bool bClamp, const float skyScale, Vector* sunColor) = 0;
	virtual void GetLightingStateForPoint() = 0;
	virtual bool MountResourceVPK(const char* path, int mountType, bool failIfMissing) = 0;
	virtual void WaitForResourceVPKLoads() = 0;
	virtual void UnmountResourceVPK() = 0;
	virtual const char* GetMountedResourceVPK() = 0;
	virtual void SetLevelPrecacheComplete(bool complete) = 0;
	virtual void CloudMaskSetTexture(const char* cloudmask) = 0;
	virtual void CloudMaskSetMatrix(VMatrix* lookup) = 0;
	virtual void CloudMaskGetSample(Vector* org, Vector* color) = 0;
	// Given an input text buffer data pointer, parses a single token into the variable token and returns the new
	//  reading position
	virtual const char* ParseFile(const char* data, char* token, int maxlen) = 0;
	virtual bool CopyLocalFile(const char* source, const char* destination) = 0;
	// Gets the dimensions of the game window
	virtual void GetScreenSize(int& w, int& h) = 0;
	virtual int GetScreenHeight() = 0;
	// Forwards szCmdString to the server, sent reliably if bReliable is set
	virtual void ServerCmd(const char* szCmdString, bool bReliable) = 0;
	// Inserts szCmdString into the command buffer as if it was typed by the client to his/her console.
	// Note: Calls to this are checked against FCVAR_CLIENTCMD_CAN_EXECUTE (if that bit is not set, then this function can't change it).
	//       Call ClientCmd_Unrestricted to have access to FCVAR_CLIENTCMD_CAN_EXECUTE vars.
	virtual void ClientCmd(const char* szCmdString) = 0;
	// Fill in the player info structure for the specified player index (name, model, etc.)
	virtual bool GetPlayerInfo(int ent_num, player_info_s* pinfo) = 0;
	virtual bool IsTalking(int ent_num, int ssSlot) = 0;
	// Retrieve the player entity number for a specified userID
	virtual int GetPlayerForUserID(int userID) = 0;
	// Retrieves text message system information for the specified message by name
	virtual client_textmessage_t* TextMessageGet(const char* pName) = 0;
	virtual client_textmessage_t* TextNetworkMessageGet(const int networkMessageIndex) = 0;
	// Returns true if the console is visible
	virtual bool Con_IsVisible() = 0;
	virtual int GetLocalViewPlayer() = 0;
	virtual int GetLocalClientPlayer() = 0;
	virtual int EngineClient_GetViewEntity(int splitscreenSlot) = 0;
	virtual int GetReplayVictimEntIndex(int splitscreenSlot) = 0;
	// Client DLL is hooking a model, loads the model into memory and returns  pointer to the model_t
	virtual model_t* LoadModel(const char* pName) = 0;
	virtual bool ShouldStartPVS() = 0;
	virtual void UnloadUnreferencedModels() = 0;
	virtual void GetShadowPvsData(ShadowPvsData** shadowPvsData) = 0;
	virtual void SetClientFxCreating(bool creating) = 0;
	virtual float GetLatestTimeStamp() = 0;
	virtual float GetCurrentSnapshotTime() = 0;
	virtual bool GetOverrideViewAngles(QAngle& worldViewAngles, OverrideViewAnglesSource& source, int playerIndex) = 0;
	virtual void SetOverrideViewAngles(QAngle& worldViewAngles, OverrideViewAnglesSource source, int playerIndex, int commandNumber) = 0;
	virtual void ClearOverrideViewAngles() = 0;
	virtual void Engine_GetViewAngles(QAngle& va) = 0;
	virtual void Engine_SetViewAngles(QAngle& va) = 0;
	virtual bool GetControlsTurnedThisFrame() = 0;
	virtual void SetControlsTurnedThisFrame(bool newVal) = 0;
	// Retrieve the current game's maxclients setting
	virtual int GetMaxClients() = 0;
	virtual bool IsUsingNetworkDeltas() = 0;
	virtual int GetSnapshotForEntity(IClientEntity* ent) = 0;
	virtual float GetNetworkDeltaBufferPercentUsed() = 0;
	virtual const char* GetPlaylistVersionString() = 0;
	virtual int GetPlaylistVersionNum() = 0;
	virtual bool IsPlaylistDataReady() = 0;
	virtual int GetNumPlaylists() = 0;
	virtual const char* GetPlaylistName(int playlistIndex) = 0;
	virtual const char* GetPlaylistVar(const char* playlistName, const char* varName) = 0;
	virtual const char* GetPlaylistVarOriginal(const char* playlistName, const char* varName) = 0;
	virtual bool SetCurrentPlaylist(const char* playlistName) = 0;
	virtual const char* GetCurrentPlaylistName() = 0;
	virtual const char* GetCurrentPlaylistName_Safe() = 0;
	virtual const char* GetCurrentPlaylistVar(const char* varName) = 0;
	virtual const char* GetCurrentPlaylistVarOriginal(const char* varName) = 0;
	virtual int GetMapCountForPlaylist(const char* playlistName) = 0;
	virtual int GetMapCountForCurrentPlaylist() = 0;
	virtual const char* GetPlaylistMapByIndex(const char* playlistName, int mapIndex) = 0;
	virtual const char* GetCurrentPlaylistMapByIndex(const char* unusedPlaylistName, int mapIndex) = 0;
	virtual const char* GetPlaylistGamemodeByIndex(const char* playlistName, int mapIndex) = 0;
	virtual const char* GetCurrentPlaylistGamemodeByIndex(const char* unusedPlaylistName, int mapIndex) = 0;
	virtual bool IsPrivateMatch() = 0;
	virtual bool IsCoopMatch() = 0;
	virtual int GetGlobalActiveTeamCount() = 0;
	virtual const char* GetGlobalActiveTeamName(int teamIndex) = 0;
	virtual int GetNumSuggestedTeamNames() = 0;
	virtual bool GetTeamNameSuggestion(int suggestionIndex, const char** name, const char** source) = 0;
	virtual void StartMatchmaking() = 0;
	virtual void StopMatchmaking() = 0;
	virtual bool AreWeMatchmaking() = 0;
	virtual MatchmakingServerSearchState GetMatchmakingEmptyServerSearchStatus(int* serverIndex, int* serverCount, unsigned int* errorIndex) = 0;
	virtual bool Origin_IsEnabled() = 0;
	virtual bool Origin_IsOnline() = 0;
	virtual bool Origin_IsReady() = 0;
	virtual bool Origin_IsJoinable() = 0;
	virtual bool Origin_IsOverlayAvailable() = 0;
	virtual int Origin_GetErrorLevel() = 0;
	virtual void Origin_ReInitialize() = 0;
	virtual void Origin_RequestTicket() = 0;
	virtual bool Origin_ShowInviteFriendsDialog() = 0;
	virtual void Origin_AddRecentlyPlayedWith() = 0;
	virtual bool Durango_InErrorScreen() = 0;
	virtual const char* Durango_GetErrorString() = 0;
	virtual void Durango_ShowAccountPicker() = 0;
	virtual void Durango_GoToSplashScreen() = 0;
	virtual bool Durango_InSplashScreen() = 0;
	virtual bool Durango_IsSigningIn() = 0;
	virtual bool Durango_IsSignedIn() = 0;
	virtual bool Durango_SkippedSignIn() = 0;
	virtual bool Durango_IsControllerDisconnected() = 0;
	virtual bool Durango_IsSuspended() = 0;
	virtual bool Durango_IsOnline() = 0;
	virtual uint64 Durango_GetXUID() = 0;
	virtual const char* Durango_GetGameDisplayName() = 0;
	virtual bool Durango_HasPermissionToPlayMultiplayer() = 0;
	virtual bool Durango_IsGuest() = 0;
	virtual int Durango_GetNumPartyMembers() = 0;
	virtual void Durango_CreatePartyOfOneIfRequired() = 0;
	virtual bool Durango_CanInviteFriends() = 0;
	virtual bool Durango_InviteFriends() = 0;
	virtual bool Durango_HasInvite() = 0;
	virtual bool Durango_AcceptInvite() = 0;
	virtual void Durango_OnLobbySessionStart(int gamemodeId, int difficultyLevelId) = 0;
	virtual void Durango_OnPlaySessionEnd() = 0;
	virtual void Durango_OnMultiplayerRoundStart(int gamemodeId, int mapId, int difficultyLevelId, int roundId, int matchTypeId) = 0;
	virtual void Durango_SetGameProgress(float progress) = 0;
	virtual void Durango_SetSpProgress() = 0;
	virtual bool Durango_ShowHelpWindow() = 0;
	virtual bool Durango_IsGameFullyInstalled() = 0;
	virtual bool Durango_IsJoinable() = 0;
	virtual void Durango_OpenPartyApp() = 0;
	virtual void GetDefaultResolution(int* width, int* height) = 0;
	virtual int GetClientFrameCount() = 0;
	virtual int GetMaxClientFrames() = 0;
	virtual void ShowPlayerProfileCard(uint64 userId) = 0;
	virtual bool IsMatchmakingDeveloperMode() = 0;
	virtual void GetPlaylistDebugUserCounts(int* first, int* second, int* third) = 0;
	virtual void GetPlaylistUserCounts(const char* playlistName, int* first, int* second, int* third) = 0;
	// Given the string pBinding which may be bound to a key,
	//  returns the string name of the key to which this string is bound. Returns NULL if no such binding exists
	virtual const char* Key_LookupBinding(const char* binding) = 0;
	// Given the name of the key "mouse1", "e", "tab", etc., return the string it is bound to "+jump", "impulse 50", etc.
	virtual const char* Key_BindingForKey(ButtonCode_t code) = 0;
	// key trapping (for binding keys)
	virtual void StartKeyTrapMode() = 0;
	virtual bool CheckDoneKeyTrapping(ButtonCode_t& code) = 0;
	// Returns true if the player is fully connected and active in game (i.e, not still loading)
	virtual bool IsInGame() = 0;
	// Returns true if the player is connected, but not necessarily active in game (could still be loading)
	virtual bool IsConnected() = 0;
	// Returns true if the loading plaque should be drawn
	virtual bool IsDrawingLoadingImage() = 0;
	virtual void HideLoadingPlaque() = 0;
	virtual int GetTeam() = 0;
	// Prints the formatted string to the notification area of the screen ( down the right hand edge
	//  numbered lines starting at position 0
	virtual void Con_NPrintf(int pos, const char* fmt, ...) = 0;
	// Similar to Con_NPrintf, but allows specifying custom text color and duration information
	virtual void Con_NXPrintf(const con_nprint_s* info, const char* fmt, ...) = 0;
	// Get the current game directory ( e.g., hl2, tf2, cstrike, hl1 )
	virtual const char* GetGameDirectory() = 0;
	// The .bsp file can have mod-specified data lumps. These APIs are for working with such game lumps.
	// Get mod-specified lump version id for the specified game data lump
	virtual int GameLumpVersion(int lumpId) const = 0;
	// Get the raw size of the specified game data lump.
	virtual int GameLumpSize(int lumpId) const = 0;
	// Loads a game lump off disk, writing the data into the buffer pointed to bye pBuffer
	// Returns false if the data can't be read or the destination buffer is too small
	virtual bool LoadGameLump(int lumpId, void* buffer, int size) = 0;
	// Convert texlight to gamma...
	virtual void LinearToGamma(float* linear, float* gamma) = 0;
	// Get the lightstyle value
	virtual float LightStyleValue(int style) = 0;
	// Computes light due to dynamic lighting at a point
	// If the normal isn't specified, then it'll return the maximum lighting
	virtual void ComputeDynamicLighting(const Vector& point, const Vector* normal, Vector& color) = 0;
	// Returns the color of the ambient light
	virtual void GetAmbientLightColor(Vector& color) = 0;
	// Returns the dx support level
	virtual int GetDXSupportLevel() = 0;
	// GR - returns the HDR support status
	virtual bool SupportsHDR() = 0;
	virtual void IN_Accumulate() = 0;
	virtual const char* GetLevelName() = 0;
	virtual const char* GetLevelNameShort() = 0;
	virtual bool GetLevelIsLobby() = 0;
	virtual bool GetLevelIsTraining() = 0;
	// Obtain access to the voice tweaking API
	virtual IVoiceTweak_s* GetVoiceTweakAPI() = 0;
	// Tell engine stats gathering system that the rendering frame is beginning/ending
	virtual void EngineStats_BeginFrame() = 0;
	virtual void EngineStats_EndFrame() = 0;
	// This tells the engine to fire any events (temp entity messages) that it has queued up this frame.
	// It should only be called once per frame.
	virtual void FireEvents() = 0;
	// Computes light due to dynamic lighting at a point
	// If the normal isn't specified, then it'll return the maximum lighting
	// If pBoxColors is specified (it's an array of 6), then it'll copy the light contribution at each box side.
	virtual void ComputeLighting(const Vector& point, const Vector* normal, bool clamp, float skyScale, Vector* sunColor, Vector* cloudMask, Vector& color) = 0;
	// The save restore system allocates memory from a shared memory pool, use this allocator to allocate/free saverestore
	//  memory.
	virtual void* SaveAllocMemory(size_t count, size_t size) = 0;
	virtual void SaveFreeMemory(void* memory) = 0;
	// returns info interface for client netchannel
	virtual INetChannelInfo* GetNetChannelInfo() = 0;
	// Debugging functionality:
	// Very slow routine to draw a physics model
	virtual void DebugDrawPhysCollide(const CPhysCollide* collide, IMaterial* material, matrix3x4_t& transform, const color32& color) = 0;
	virtual bool IsPausedDuringPause() = 0;
	virtual const char* GetModelName(model_t* model) = 0;
	// This can be used to notify test scripts that we're at a particular spot in the code.
	virtual void CheckPoint(const char* name) = 0;
	// Determine whether the client is playing back or recording a demo
	virtual bool IsPlayingDemo() = 0;
	virtual bool IsRecordingDemo() = 0;
	virtual bool IsPlayingTimeDemo() = 0;
	virtual int GetDemoRecordingTick() = 0;
	virtual int GetDemoPlaybackTick() = 0;
	virtual int GetDemoPlaybackStartTick() = 0;
	virtual float GetDemoPlaybackTimeScale() = 0;
	virtual int GetDemoPlaybackTotalTicks() = 0;
	// Is the game paused?
	virtual bool IsPaused() = 0;
	virtual bool IsFreeCam() = 0;
	virtual float GetTimescale() = 0;
	// Is the game currently taking a screenshot?
	virtual bool IsTakingScreenshot() = 0;
	virtual bool IsWatchingServerDemo() = 0;
	virtual bool IsServerDemoStopped() = 0;
	virtual bool Replay_IsEnabled() = 0;
	virtual bool IsWatchingReplay() = 0;
	virtual ReplayType GetReplayType() = 0;
	virtual bool ReplayIsRoundWinning() = 0;
	virtual bool NewPredictionSnapshotReceived() = 0;
	// is this level loaded as just the background to the main menu? (active, but unplayable)
	virtual bool IsLevelMainMenuBackground() = 0;
	// returns the name of the background level
	virtual void GetMainMenuBackgroundName(char* destination, int destinationLength) = 0;
	// What language is the user expecting to hear .wavs in, "english" or another...
	virtual void GetUILanguage(char* dest, int destlen) = 0;
	// Get the pristine map entity lump string.  (e.g., used by CS to reload the map entities when restarting a round.)
	virtual const char* GetMapEntitiesString() = 0;
	// Is the engine in map edit mode ?
	virtual bool IsInEditMode() = 0;
	// current screen aspect ratio (eg. 4.0f/3.0f, 16.0f/9.0f)
	virtual float GetScreenAspectRatio(int viewportWidth, int viewportHeight) = 0;
	// allow the game UI to login a user
	virtual bool REMOVED_SteamRefreshLogin(const char* password, bool secure) = 0;
	virtual bool REMOVED_SteamProcessCall(bool& finished) = 0;
	// allow other modules to know about engine versioning (one use is a proxy for network compatability)
	virtual unsigned int GetEngineBuildNumber() = 0;
	// engines build
	virtual const char* GetProductVersionString() = 0;
	// mods version number (steam.inf)
	// Communicates to the color correction editor that it's time to grab the pre-color corrected frame
	// Passes in the actual size of the viewport
	virtual void GrabPreColorCorrectedFrame(int x, int y, int width, int height) = 0;
	virtual bool IsHammerRunning() const = 0;
	virtual void ClientSayText(const char* text, bool teamOnly) = 0;
	// Inserts szCmdString into the command buffer as if it was typed by the client to his/her console.
	// And then executes the command string immediately (vs ClientCmd() which executes in the next frame)
	//
	// Note: this is NOT checked against the FCVAR_CLIENTCMD_CAN_EXECUTE vars.
	virtual void ExecuteClientCmd(const char* szCmdString) = 0;
	virtual int GetAppID() = 0;
	// This version does NOT check against FCVAR_CLIENTCMD_CAN_EXECUTE.
	virtual void ClientCmd_Unrestricted(const char* command) = 0;
	// This used to be accessible through the cl_restrict_server_commands cvar.
	// By default, Valve games restrict the server to only being able to execute commands marked with FCVAR_SERVER_CAN_EXECUTE.
	// By default, mods are allowed to execute any server commands, and they can restrict the server's ability to execute client
	// commands with this function.
	virtual void SetRestrictServerCommands(bool restrict) = 0;
	// If set to true (defaults to true for Valve games and false for others), then IVEngineClient::ClientCmd
	// can only execute things marked with FCVAR_CLIENTCMD_CAN_EXECUTE.
	virtual void SetRestrictClientCommands(bool restrict) = 0;
	virtual bool CopyFrameBufferToMaterial(const char* pMaterialName) = 0;
	// Causes the engine to read in the user's configuration on disk
	virtual void ReadConfiguration() = 0;
	virtual bool MapLoadFailed() = 0;
	virtual void SetMapLoadFailed(bool failed) = 0;
	virtual bool IsLowViolence() = 0;
	virtual const char* GetMostRecentSaveGame(bool ensureExists) = 0;
	virtual void SetMostRecentSaveGame(const char* fileName) = 0;
	virtual void StartXboxExitingProcess() = 0;
	virtual bool IsSaveInProgress() = 0;
	virtual bool IsAutoSaveDangerousInProgress() = 0;
	virtual unsigned int OnStorageDeviceAttached(int controller) = 0;
	virtual void OnStorageDeviceDetached(int controller) = 0;
	virtual const char* GetSaveDirName() = 0;
	virtual void WriteScreenshot(const char* fileName) = 0;
	virtual void ResetDemoInterpolation() = 0;
	virtual int GetActiveSplitScreenPlayerSlot() = 0;
	virtual int SetActiveSplitScreenPlayerSlot(int slot) = 0;
	virtual bool SetLocalPlayerIsResolvable(const char* pchContext, int nLine, bool bResolvable) = 0;
	virtual bool IsLocalPlayerResolvable() = 0;
	virtual int GetSplitScreenPlayer(int nSlot) = 0;
	virtual bool IsSplitScreenActive() = 0;
	virtual bool IsValidSplitScreenSlot(int nSlot) = 0;
	virtual int FirstValidSplitScreenSlot() = 0;
	virtual int NextValidSplitScreenSlot(int nPreviousSlot) = 0;
	virtual ISPSharedMemory* GetSinglePlayerSharedMemorySpace(const char* name, int entityNumber) = 0;
	virtual void RegisterDemoCustomDataCallback(const char* callbackSaveID, void (*callback)(unsigned char*, size_t)) = 0;
	virtual void RecordDemoCustomData(void (*callback)(unsigned char*, size_t), const void* data, size_t length) = 0;
	virtual bool LoadFilmmaker() = 0;
	virtual void UnloadFilmmaker() = 0;
	virtual bool IsCreatingReslist() = 0;
	virtual bool IsCreatingXboxReslist() = 0;
	virtual void SetTimescale(float timescale) = 0;
	// Methods to set/get a gamestats data container so client & server running in same process can send combined data
	virtual void SetGamestatsData(CGamestatsData* pGamestatsData) = 0;
	virtual CGamestatsData* GetGamestatsData() = 0;
	virtual const char* Key_LookupBindingEx(const char* binding, int userID, int startCount) = 0;
	virtual ButtonCode_t Key_CodeForBinding(const char* binding, int userID, int startCount) = 0;
	virtual void UpdateDAndELights() = 0;
	virtual void SetDynamicMaterialLighting() = 0;
	virtual void SetLeafFlag(int leafIndex, int flagBits) = 0;
	virtual bool DoesLevelContainWater() = 0;
	virtual float GetServerSimulationFrameTime() = 0;
	virtual void SolidMoved(IClientEntity* entity, ICollideable* collideable, const Vector* previousOrigin, bool testSurroundingBounds) = 0;
	virtual void TriggerMoved(IClientEntity* entity, bool testSurroundingBounds) = 0;
	virtual bool IsInCommentaryMode() = 0;
	virtual void SetBlurFade(float scale) = 0;
	virtual bool IsTransitioningToLoad() = 0;
	virtual void SearchPathsChangedAfterInstall() = 0;
	virtual void ConfigureSystemLevel(int cpuLevel, int gpuLevel) = 0;
	virtual void SetConnectionPassword(const char* password) = 0;
	// engines build
	// Is App Active
	virtual bool IsActiveApp() = 0;
	virtual bool IsForegroundApp() = 0;
	virtual bool IsListenServer() = 0;
	virtual void TickProgressBar() = 0;
	virtual bool PumpMessagesAndCheckRenderThread() = 0;
	virtual InputContextHandle_t__* GetInputContext(EngineInputContextId_t id) = 0;
	virtual void GetStartupImage(char* dest, int destlen) = 0;
	virtual bool IsUsingLocalNetworkBackdoor() = 0;
	virtual bool SaveGame(const char* fileName, bool isXSave, char* outName, int outNameSize, char* outComment, int outCommentSize) = 0;
	virtual int GetGenericMemoryStats() = 0;
	virtual bool GameHasShutdownAndFlushedMemory() = 0;
	virtual int GetLastAcknowledgedCommand() = 0;
	virtual void FinishContainerWrites(int controller) = 0;
	virtual void FinishAsyncSave() = 0;
	virtual int GetServerTick() = 0;
	virtual float GetNonSimulationTime() = 0;
	virtual const char* GetModDirectory() = 0;
	virtual bool IsAutoSaveInProgress() = 0;
	virtual bool IsDevErrorScreenInLockout() = 0;
	virtual void DecalNextFrame() = 0;
	virtual void DecalDisableBegin() = 0;
	virtual void DecalDisableEnd() = 0;
	virtual void ClearAllDecals() = 0;
	virtual const char* GetBuildDescription() = 0;
	virtual const char* GetGameVersionString() = 0;
	virtual void SetStaticMaterialLighting() = 0;
	virtual void SetFreeCamEnabled(bool bEnabled) = 0;
	virtual void SendToSpamLog(const char* spamText) = 0;
	virtual int GetBaseSnapshotRawTick() = 0;
	virtual int GetFutureSnapshotRawTick() = 0;
	virtual void SendStatsToStatsServer(const char* stats) = 0;
	virtual bool IsOneCmdPerClientFrame() = 0;
	virtual int GetDLCMapGroupForMap(const char* mapName) = 0;
	virtual bool ServerHasDLCMapGroupEnabled(int mapGroup) = 0;
	virtual bool IsDLCMapGroupEnabledForLocalPlayer(int mapGroup) = 0;
	virtual bool DoWeHaveRequiredDLCForPlaylist(const char* playlistName) = 0;
	virtual bool IsThereNewDLC() = 0;
	virtual void ShowDLCStore() = 0;
	virtual void WriteSaveGameScreenshotOfSize(const char* fileName, int width, int height, bool pad, bool writeVTF) = 0;
	virtual void WriteReplayScreenshot(WriteReplayScreenshotParams_t& params) = 0;

protected:
	IVEngineClient() = default;
	~IVEngineClient() = default;
};



//-----------------------------------------------------------------------------
// Purpose: Interface exposed from the client .dll back to the engine
//-----------------------------------------------------------------------------
class IBaseClientDLL
{
public:
	virtual void BeginLevelShutdown() = 0;
	virtual void EndLevelShutdown() = 0;
	virtual void LevelInitResources(const char* mapName) = 0;
	virtual C_BaseAnimating* CreateClientsideAnimating(const char* modelName) = 0;
	virtual int Connect(CreateInterfaceFn appSystemFactory, CGlobalVarsBase* globals) = 0;
	virtual void Disconnect() = 0;
	// Called once when the client DLL is loaded
	virtual int Init(CreateInterfaceFn appSystemFactory, CGlobalVarsBase* globals) = 0;
	virtual void PostInit() = 0;
	// Called once when the client DLL is being unloaded
	virtual void Shutdown() = 0;
	virtual void InitPvs(PvsData* pvsData) = 0;
	// Called at the start of each level change
	virtual void LevelInitPreEntity(const char* mapName) = 0;
	// Called at the start of a new level, after the entities have been received and created
	virtual void LevelInitPostEntity() = 0;
	// Called at the end of a level
	virtual void LevelShutdown() = 0;
	// Request a pointer to the list of client datatable classes
	virtual ClientClass* GetAllClasses() = 0;
	// Called once per level to re-initialize any hud element drawing stuff
	virtual int HudVidInit() = 0;
	// Called by the engine when gathering user input
	virtual void HudProcessInput(bool active) = 0;
	// Called oncer per frame to allow the hud elements to think
	virtual void HudUpdate(bool active) = 0;
	// Reset the hud elements to their initial states
	virtual void HudReset() = 0;
	// Display a hud text message
	virtual void HudText(const char* message) = 0;
	// Draw the console overlay?
	virtual bool ShouldDrawDropdownConsole() = 0;
	// Mouse Input Interfaces
	// Activate the mouse (hides the cursor and locks it to the center of the screen)
	virtual void IN_ActivateMouse() = 0;
	// Deactivates the mouse (shows the cursor and unlocks it)
	virtual void IN_DeactivateMouse() = 0;
	// This is only called during extra sound updates and just accumulates mouse x, y offets and recenters the mouse.
	//  This call is used to try to prevent the mouse from appearing out of the side of a windowed version of the engine if
	//  rendering or other processing is taking too long
	virtual void IN_Accumulate() = 0;
	// Reset all key and mouse states to their initial, unpressed state
	virtual void IN_ClearStates() = 0;
	// If key is found by name, returns whether it's being held down in isdown, otherwise function returns false
	virtual bool IN_IsKeyDown(const char* name, bool& isDown) = 0;
	virtual void IN_PreKeyEvent(bool down, ButtonCode_t key) = 0;
	// Raw keyboard signal, if the client .dll returns 1, the engine processes the key as usual, otherwise,
	//  if the client .dll returns 0, the key is swallowed.
	virtual int IN_KeyEvent(bool down, ButtonCode_t key, const char* currentBinding) = 0;
	virtual int GetAbilityBindingForBinding(int firstAbilityIndex, int slot, const char* binding) = 0;
	virtual void Client_CreateMove(int sequenceNumber, float inputSampleFrametime, bool active) = 0;
	// True if the player is active (not paused)
	// If the game is running faster than the tick_interval framerate, then we do extra mouse sampling to avoid jittery input
	//  This code path is much like the normal move creation code, except no move is created
	virtual void ExtraMouseSample(float frametime, bool active) = 0;
	// Encode the delta (changes) between the CUserCmd in slot from vs the one in slot to.  The game code will have
	//  matching logic to read the delta.
	virtual bool WriteUsercmdDeltaToBuffer(int slot, bf_write* buffer, int from, int to, bool isNewCommand) = 0;
	// Demos need to be able to encode/decode CUserCmds to memory buffers, so these functions wrap that
	virtual void EncodeUserCmdToBuffer(int slot, bf_write& buffer, int commandSlot) = 0;
	virtual void DecodeUserCmdFromBuffer(int slot, bf_read& buffer, int commandSlot) = 0;
	virtual void HLClient_Render(vrect_t* rect) = 0;
	// Allow engine to expressly render a view (e.g., during timerefresh)
	// See IVRenderView.h, PushViewFlags_t for nFlags values
	virtual void RenderView(const CViewSetup& view, int clearFlags, int whatToDraw) = 0;
	// Apply screen fade directly from engine
	virtual void View_Fade(ScreenFade_t* fade) = 0;
	// The engine has parsed a crosshair angle message, this function is called to dispatch the new crosshair angle
	virtual void SetCrosshairAngle(const QAngle& angle) = 0;
	virtual AlphaSortOrg* InitAlphaSortTransWorld(unsigned int firstTransGeoIndex, unsigned int count) = 0;
	virtual AlphaSortOrg* InitAlphaSortTransStaticProps(unsigned int firstTransGeoIndex, unsigned int firstStaticPropIndex, unsigned int count) = 0;
	// Sprite (.spr) model handling code
	// Load a .spr file by name
	virtual void InitSprite(CEngineSprite* sprite, const char* loadName) = 0;
	// Shutdown a .spr file
	virtual void ShutdownSprite(CEngineSprite* sprite) = 0;
	// Returns sizeof( CEngineSprite ) so the engine can allocate appropriate memory
	virtual int GetSpriteSize() const = 0;
	// Networked string table definitions have arrived, allow client .dll to
	//  hook string changes with a callback function ( see INetworkStringTableClient.h )
	virtual void InstallStringTableCallback(const char* tableName) = 0;
	virtual void EnsureEffectsAreFinishedUpdating() = 0;
	virtual void ClientDLL_StartPostDataUpdate() = 0;
	virtual void ClientDLL_FinishPostDataUpdate() = 0;
	// Notification that we're moving into another stage during the frame.
	virtual void FrameStageNotify(ClientFrameStage_t stage) = 0;
	// The engine has received the specified user message, this code is used to dispatch the message handler
	virtual bool DispatchUserMessage(int messageType, bf_read& data) = 0;
	// Save/restore system hooks
	virtual CSaveRestoreData* SaveInit(int size) = 0;
	virtual void SaveWriteFields(CSaveRestoreData* data, const char* name, void* baseData, datamap_t* map, typedescription_t* fields, int fieldCount) = 0;
	virtual void SaveReadFields(CSaveRestoreData* data, const char* name, void* baseData, datamap_t* map, typedescription_t* fields, int fieldCount) = 0;
	virtual void PreSave(CSaveRestoreData* data) = 0;
	virtual void Save(CSaveRestoreData* data) = 0;
	virtual void WriteSaveHeaders(CSaveRestoreData* data) = 0;
	virtual void ReadRestoreHeaders(CSaveRestoreData* data) = 0;
	virtual void Restore(CSaveRestoreData* data, bool createPlayers) = 0;
	virtual void DispatchOnRestore() = 0;
	// Hand over the StandardRecvProxies in the client DLL's module.
	virtual CStandardRecvProxies* GetStandardRecvProxies() = 0;
	// save game screenshot writing
	virtual void WriteSaveGameScreenshot(const char* filename) = 0;
	// Given a list of "S(wavname) S(wavname2)" tokens, look up the localized text and emit
	//  the appropriate close caption if running with closecaption = 1
	virtual void EmitSentenceCloseCaption(const char* tokenStream) = 0;
	// Emits a regular close caption by token name
	virtual void EmitCloseCaption(const char* captionName, int additionalToken, float duration) = 0;
	virtual bool IsPlayerVoiceMuted(int playerIndex) = 0;
	virtual unsigned int RequestClientTrace(const Vector* start, const Vector* end, IClientEntity* skipEntity, int mask, int collisionGroup) = 0;
	virtual bool GetClientTraceResult(unsigned int traceHandle, trace_t** result) = 0;
	// Returns true if the client can start recording a demo now.  If the client returns false,
	// an error message of up to length bytes should be returned in errorMsg.
	virtual bool CanRecordDemo(char* errorMessage, int length) const = 0;
	// Give the Client a chance to do setup/cleanup.
	virtual void OnDemoRecordStart(const char* demoBaseName) = 0;
	virtual void OnDemoRecordStop() = 0;
	virtual void OnDemoPlaybackStart(const char* demoBaseName) = 0;
	virtual void OnDemoPlaybackStop() = 0;
	virtual void RecordDemoPolishUserInput(int commandIndex) = 0;
	virtual bool CacheReplayRagdolls(const char* filename, int startTick) = 0;
	virtual void ReplayUI_SendMessage(KeyValues* message) = 0;
	virtual IReplayFactory* GetReplayFactory() = 0;
	// Get client screen dimensions
	virtual int GetScreenWidth() = 0;
	virtual int GetScreenHeight() = 0;
	// Added interface
	// save game screenshot writing
	virtual void WriteSaveGameScreenshotOfSize(const char* filename, int width, int height, bool powerOfTwoPadded, bool writeVTF) = 0;
	virtual void WriteReplayScreenshot(WriteReplayScreenshotParams_t& params) = 0;
	virtual void UpdateReplayScreenshotCache() = 0;
	// Gets the current view
	virtual bool GetPlayerView(CViewSetup& view) = 0;
	virtual bool ShouldHideLoadingPlaque() = 0;
	virtual void InvalidateMdlCache() = 0;
	virtual void IN_SetSampleTime(float frametime) = 0;
	virtual void OnActiveSplitscreenPlayerChanged(int newSlot) = 0;
	virtual void OnSplitScreenStateChanged() = 0;
	virtual void CenterStringOff() = 0;
	virtual void OnScreenSizeChanged(int oldWidth, int oldHeight) = 0;
	virtual IMaterialProxy* InstantiateMaterialProxy(const char* proxyName) = 0;
	virtual vgui::VPANEL GetFullscreenClientDLLVPanel() = 0;
	virtual void MarkEntitiesAsTouching(IClientEntity* first, IClientEntity* second) = 0;
	virtual void OnKeyBindingChanged(ButtonCode_t button, const char* keyName, const char* newBinding) = 0;
	virtual void SetBlurFade(float scale) = 0;
	virtual void ResetHudCloseCaption() = 0;
	virtual bool HandleGameUIEvent(const InputEvent_t& event) = 0;
	virtual void Hud_SaveStarted() = 0;
	virtual void ShutdownMovies() = 0;
	virtual bool IsPlayingMovie() = 0;
	virtual bool ClientCanMoveWhilePaused() = 0;
	virtual void BeginEntityScriptInstanceCache() = 0;
	virtual void EndEntityScriptInstanceCache() = 0;
	virtual void DumpScriptState() = 0;
	virtual void OnReplayTransition() = 0;
	virtual void ForceScriptEntityThink() = 0;
	virtual void CreateRealTimeShadowsForWorldGlobalLights(dworldlight_t* lights, unsigned int lightCount) = 0;
	virtual void SetNetworkTimeOffset(float offset) = 0;
	virtual void SetProcessingReplaySnapshot(bool processing) = 0;
	virtual void OnModelCacheInvalidated() = 0;
	virtual void GetSunSkyIntensityScale(float* sunScale, float* skyScale) = 0;
	virtual void GetSunDirectionOverride(Vector* sunDirection) = 0;
	virtual void FireEvents(float clientTime) = 0;
	virtual void OnDevNetBugScreenshot() = 0;
	virtual void OnDevErrorTrackingReset() = 0;
	virtual int GetPlayerLevelForXP(int xp) = 0;
	virtual int GetMaxPlayerLevel() = 0;
	virtual bool IsGameJoinable() = 0;
	virtual void GetConnectedUsers(int& userCount, unsigned long long* userIds) = 0;
	virtual void HandleXBoxVoiceCommand(XBoxVoiceCommand command) = 0;
	virtual void PrintMatchingPlayerSettings(const char** searchTerms, int searchTermCount) = 0;
	virtual void PrintMatchingWeaponSettings(const char** searchTerms, int searchTermCount) = 0;
	virtual void ClearClientWeaponList() = 0;
	virtual void ActivateMainMenu() = 0;
	virtual void PlayAcceptSound() = 0;
	virtual void PlayBackSound() = 0;
	virtual bool ShouldSyncPredictionWithWorld() = 0;
	virtual bool UIScript_TryCloseDialog() = 0;

protected:
    IBaseClientDLL() = default;
    ~IBaseClientDLL() = default;
};

#define CLIENT_DLL_INTERFACE_VERSION		"VClient018"

//-----------------------------------------------------------------------------
// Purpose: Interface exposed from the client .dll back to the engine for specifying shared .dll IAppSystems (e.g., ISoundEmitterSystem)
//-----------------------------------------------------------------------------
abstract_class IClientDLLSharedAppSystems
{
public:
	virtual int	Count() = 0;
	virtual char const *GetDllName( int idx ) = 0;
	virtual char const *GetInterfaceName( int idx ) = 0;
};

#define CLIENT_DLL_SHARED_APPSYSTEMS		"VClientDllSharedAppSystems001"

#endif // CDLL_INT_H
