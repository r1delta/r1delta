//===== Copyright  1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
// $NoKeywords: $
//===========================================================================//


#ifndef SYS_DLL2_H
#define SYS_DLL2_H
#include "common/engine_launcher_api.h"
#include "idedicatedexports.h"
#include "engine_hlds_api.h"
#include "tier0/platform.h"

//-----------------------------------------------------------------------------
//
// Main engine interface exposed to launcher
//
//-----------------------------------------------------------------------------
class CEngineAPI : public IEngineAPI
{
	typedef IEngineAPI BaseClass;

public:
	CEngineAPI() = delete;
	CEngineAPI(const CEngineAPI&) = delete;
	CEngineAPI& operator=(const CEngineAPI&) = delete;
	static bool Connect(CEngineAPI* self, CreateInterfaceFn factory);
	static void Disconnect(CEngineAPI* self);
	virtual void *QueryInterface( const char *pInterfaceName );
	static InitReturnVal_t Init(CEngineAPI* self);
	static void Shutdown(CEngineAPI* self);

	// This function must be called before init
	static bool SetStartupInfo(CEngineAPI* self, const StartupInfo_t* info);

	static int Run(CEngineAPI* self);

	// Sets the engine to run in a particular editor window
	virtual void SetEngineWindow( void *hWnd );

	// Posts a console command
	virtual void PostConsoleCommand( const char *pConsoleCommand );

	// Are we running the simulation?
	virtual bool IsRunningSimulation( ) const;

	// Start/stop running the simulation
	virtual void ActivateSimulation( bool bActive );

	// Reset the map we're on
	virtual void SetMap( const char *pMapName );

	bool MainLoop();

private:
	int RunListenServer();

	// Hooks a particular mod up to the registry
	void SetRegistryMod( const char *pModName );

	// One-time setup, based on the initially selected mod
	// FIXME: This should move into the launcher!
	bool OnStartup( void *pInstance, const char *pStartupModName );
	void OnShutdown();

	// Initialization, shutdown of a mod.
	bool ModInit( const char *pModName, const char *pGameDir );
	void ModShutdown();

	// Initializes, shuts down the registry
	bool InitRegistry( const char *pModName );
	void ShutdownRegistry();

	// Handles there being an error setting up the video mode
	InitReturnVal_t HandleSetModeError();

	// Purpose: Message pump when running stand-alone
	void PumpMessages();

	// Purpose: Message pump when running with the editor
	void PumpMessagesEditMode( bool &bIdle, long &lIdleCount );

	// Activate/deactivates edit mode shaders
	void ActivateEditModeShaders( bool bActive );

public:
	void *m_hEditorHWnd;
	bool m_bRunningSimulation;
	StartupInfo_t m_StartupInfo;
private:
	~CEngineAPI() = delete;
};

static_assert(offsetof(CEngineAPI, m_hEditorHWnd) == 8);
static_assert(offsetof(CEngineAPI, m_bRunningSimulation) == 16);
static_assert(offsetof(CEngineAPI, m_StartupInfo) == 24);
static_assert(sizeof(CEngineAPI) == 824);

IDedicatedServerAPI* DedicatedAPI_Get();

#endif // SYS_DLL2_H
