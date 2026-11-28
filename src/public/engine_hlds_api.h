//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef ENGINE_HLDS_API_H
#define ENGINE_HLDS_API_H
#ifdef _WIN32
#pragma once
#endif

#include "tier1/interface.h"
#include "appframework/IAppSystem.h"
#include "tier1/netadr.h"

class CAppSystemGroup;


#define VENGINE_HLDS_API_VERSION "VENGINE_HLDS_API_VERSION002"


struct ModInfo_t
{
	void *m_pInstance;
	const char *m_pBaseDirectory;	// Executable directory ("c:/program files/half-life 2", for example)
	const char *m_pInitialMod;		// Mod name ("cstrike", for example)
	const char *m_pInitialGame;		// Root game name ("hl2", for example, in the case of cstrike)
	CAppSystemGroup *m_pParentAppSystemGroup;
	bool m_bTextMode;
};


//-----------------------------------------------------------------------------
// Purpose: This is the interface exported by the engine.dll to allow a dedicated server front end
//  application to host it.
//-----------------------------------------------------------------------------
class IDedicatedServerAPI : public IAppSystem
{
// Functions
public:
	// Initialize the engine with the specified base directory and interface factories
	virtual bool		ModInit( ModInfo_t &info ) = 0;
	// Shutdown the engine
	virtual void		ModShutdown( void ) = 0;
	// Run a frame
	virtual bool		RunFrame( void ) = 0;
	// Insert text into console
	virtual void		AddConsoleText( const char *text ) = 0;
	// Get current status to display in the hlds UI (console window title bar, e.g. )
	virtual void		UpdateStatus(float *fps, int *nActive, int *nMaxPlayers, char *pszMap, int maxlen ) = 0;
	// Get current Hostname to display in the hlds UI (console window title bar, e.g. )
	virtual void		UpdateHostname(char *pszHostname, int maxlen) = 0;

	// for the multi-processed fork() server, set the server instance number (1..)
	virtual void        SetSubProcessID( int nID, int nSocketHandle ) = 0;
	virtual bool IsRunningSimulation() const = 0;
	virtual void NextMap() = 0;
	virtual void InitializePlaylists() = 0;
	virtual void UpdatePlaylists() = 0;
	virtual int GetPlaylistVersion() const = 0;
	virtual const char* GetPlaylistByIndex(int index) = 0;
	virtual bool GetLocalAddress(netadr_t* address) = 0;

};

static_assert(offsetof(ModInfo_t, m_pBaseDirectory) == 8);
static_assert(offsetof(ModInfo_t, m_pInitialMod) == 16);
static_assert(offsetof(ModInfo_t, m_pInitialGame) == 24);
static_assert(offsetof(ModInfo_t, m_pParentAppSystemGroup) == 32);
static_assert(offsetof(ModInfo_t, m_bTextMode) == 40);

#endif // ENGINE_HLDS_API_H
