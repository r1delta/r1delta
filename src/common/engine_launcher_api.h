//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ========//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//
// engine/launcher interface
#ifndef ENGINE_LAUNCHER_APIH
#define ENGINE_LAUNCHER_APIH
#ifdef _WIN32
#pragma once
#endif

#include "appframework/iappsystem.h"
#include "tier0/platform.h"

class CAppSystemGroup;


constexpr size_t ENGINE_STARTUP_PATH_LENGTH = 260;
struct StartupInfo_t
{
	void *m_pInstance;
	char m_szBaseDirectory[ENGINE_STARTUP_PATH_LENGTH];	// Executable directory ("c:/program files/half-life 2", for example)
	char m_szInitialMod[ENGINE_STARTUP_PATH_LENGTH];		// Mod name ("cstrike", for example)
	char m_szInitialGame[ENGINE_STARTUP_PATH_LENGTH];		// Root game name ("hl2", for example, in the case of cstrike)
	CAppSystemGroup *m_pParentAppSystemGroup;
};
static_assert(offsetof(StartupInfo_t, m_szBaseDirectory) == 8);
static_assert(offsetof(StartupInfo_t, m_szInitialMod) == 268);
static_assert(offsetof(StartupInfo_t, m_szInitialGame) == 528);
static_assert(offsetof(StartupInfo_t, m_pParentAppSystemGroup) == 792);
static_assert(sizeof(StartupInfo_t) == 800);


//-----------------------------------------------------------------------------
// Return values from the initialization stage of the application framework
//-----------------------------------------------------------------------------
enum
{
	INIT_RESTART = INIT_LAST_VAL,
	RUN_FIRST_VAL,
};


//-----------------------------------------------------------------------------
// Return values from IEngineAPI::Run.
//-----------------------------------------------------------------------------
enum
{
	RUN_OK = RUN_FIRST_VAL,
	RUN_RESTART,
};


//-----------------------------------------------------------------------------
// Main engine interface to launcher + tools
//-----------------------------------------------------------------------------
#define VENGINE_LAUNCHER_API_VERSION "VENGINE_LAUNCHER_API_VERSION004"

abstract_class IEngineAPI : public IAppSystem
{
// Functions
public:
	// This function must be called before init
	virtual bool SetStartupInfo( const StartupInfo_t *info ) = 0;

	// Run the engine
	virtual int Run( ) = 0;

	// Sets the engine to run in a particular editor window
	virtual void SetEngineWindow( void *hWnd ) = 0;

	// Sets the engine to run in a particular editor window
	virtual void PostConsoleCommand( const char *pConsoleCommand ) = 0;

	// Are we running the simulation?
	virtual bool IsRunningSimulation( ) const = 0;

	// Start/stop running the simulation
	virtual void ActivateSimulation( bool bActive ) = 0;

	// Reset the map we're on
	virtual void SetMap( const char *pMapName ) = 0;
	virtual bool HasActivated() const = 0;
	virtual void MarkActivated() = 0;
	virtual void PumpMessages() = 0;
};


#endif // ENGINE_LAUNCHER_APIH
