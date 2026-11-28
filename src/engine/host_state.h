//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef HOST_STATE_H
#define HOST_STATE_H
#ifdef _WIN32
#pragma once
#endif

#include "mathlib/vector.h"

void		HostState_Init();
void		HostState_RunGameInit();
void		HostState_Frame( float time );
void		HostState_NewGame( char const *pMapName, bool remember_location, bool background, bool bSplitScreenConnect );
void		HostState_LoadGame( char const *pSaveFileName, bool remember_location, bool bLetToolsOverrideLoadGameEnts );
void		HostState_ChangeLevelSP( char const *pNewLevel, char const *pLandmarkName );
void		HostState_ChangeLevelMP( char const *pNewLevel, char const *pLandmarkName );
void		HostState_SetMapGroupName( char const *pMapGroupName );
void		HostState_GameShutdown();
void		HostState_Shutdown();
void		HostState_Restart();
bool		HostState_IsGameShuttingDown();
void		HostState_OnClientConnected();
void		HostState_OnClientDisconnected();
void		HostState_SetSpawnPoint(Vector &position, QAngle &angle);
bool		HostState_IsTransitioningToLoad();
bool		HostState_GameHasShutDownAndFlushedMemory();
void		HostState_Pre_LoadMapIntoMemory();
void		HostState_Post_FlushMapFromMemory();
const char	*HostState_GetNewLevel( void );

enum class HostStates_t : int
{
	HS_NEW_GAME = 0,
	HS_LOAD_GAME = 1,
	HS_CHANGE_LEVEL_SP = 2,
	HS_CHANGE_LEVEL_MP = 3,
	HS_RUN = 4,
	HS_GAME_SHUTDOWN = 5,
	HS_SHUTDOWN = 6,
	HS_RESTART = 7,
};

constexpr size_t HOST_STATE_PATH_LENGTH = 256;
constexpr size_t HOST_STATE_VECTOR_COMPONENTS = 3;

class CHostState
{
public:
	CHostState() = delete;
	CHostState(const CHostState&) = delete;
	CHostState& operator=(const CHostState&) = delete;

	void State_GameShutdown();
	bool IsActiveGame() const { return m_activeGame; }
	bool IsRunning() const { return m_currentState == HostStates_t::HS_RUN; }
	bool IsChangingLevel() const
	{
		return m_currentState == HostStates_t::HS_CHANGE_LEVEL_SP
			|| m_currentState == HostStates_t::HS_CHANGE_LEVEL_MP;
	}

	HostStates_t m_currentState;
	HostStates_t m_nextState;
	float m_vecLocation[HOST_STATE_VECTOR_COMPONENTS];
	float m_angLocation[HOST_STATE_VECTOR_COMPONENTS];
	char m_levelName[HOST_STATE_PATH_LENGTH];
	char m_landmarkName[HOST_STATE_PATH_LENGTH];
	char m_saveName[HOST_STATE_PATH_LENGTH];
	float m_flShortFrameTime;
	bool m_activeGame;
	bool m_bRememberLocation;
	bool m_bBackgroundLevel;
	bool m_bWaitingForConnection;
	bool m_bLetToolsOverrideLoadGameEnts;
	bool m_bSplitScreenConnect;
	bool m_bGameHasShutDownAndFlushedMemory;
	int m_mapCheckpointReloads;
private:
	~CHostState() = delete;
};
static_assert(offsetof(CHostState, m_currentState) == 0);
static_assert(offsetof(CHostState, m_nextState) == 4);
static_assert(offsetof(CHostState, m_activeGame) == 804);
static_assert(offsetof(CHostState, m_vecLocation) == 8);
static_assert(offsetof(CHostState, m_angLocation) == 20);
static_assert(offsetof(CHostState, m_levelName) == 32);
static_assert(offsetof(CHostState, m_landmarkName) == 288);
static_assert(offsetof(CHostState, m_saveName) == 544);
static_assert(offsetof(CHostState, m_flShortFrameTime) == 800);
static_assert(offsetof(CHostState, m_bSplitScreenConnect) == 809);
static_assert(offsetof(CHostState, m_bGameHasShutDownAndFlushedMemory) == 810);
static_assert(offsetof(CHostState, m_mapCheckpointReloads) == 812);
static_assert(sizeof(CHostState) == 816);

inline void(*CHostState__State_GameShutdown)(CHostState* thisptr);

typedef void (*HostStateCallback_t)(void);
// Runs before the engine tears the server down, on the main thread.
// Register before the first map loads.
void HostState_AddGameShutdownCallback(const HostStateCallback_t pCallback);


#endif // HOST_STATE_H
