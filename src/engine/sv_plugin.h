//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//

#ifndef SV_SERVERPLUGIN_H
#define SV_SERVERPLUGIN_H

#ifdef _WIN32
#pragma once
#endif

#include "eiface.h"
#include "engine/iserverplugin.h"
#include "tier0/platform.h"
#include "tier1/utlvector.h"

class CSysModule;
class IPluginHelpersCheck;

//---------------------------------------------------------------------------------
// Purpose: a single plugin
//---------------------------------------------------------------------------------
class CPlugin
{
public:
	CPlugin() = delete;
	CPlugin(const CPlugin&) = delete;
	CPlugin& operator=(const CPlugin&) = delete;
private:
	~CPlugin() = delete;
public:

	const char *GetName() const { return m_szName; }
	bool Load( const char *fileName );
	void Unload();
	void Disable( bool state );
	bool IsDisabled() const { return m_bDisable; }
	int GetPluginInterfaceVersion() const { return m_iPluginInterfaceVersion; }

	IServerPluginCallbacks *GetCallback() const { return m_pPlugin; }

private:
	void SetName( const char *name );
public:
	char m_szName[128];
	bool m_bDisable;
	
	IServerPluginCallbacks *m_pPlugin;
	int m_iPluginInterfaceVersion;	// Tells if we got INTERFACEVERSION_ISERVERPLUGINCALLBACKS or an older version.
	
	CSysModule		*m_pPluginModule;
};
static_assert(offsetof(CPlugin, m_bDisable) == 128);
static_assert(offsetof(CPlugin, m_pPlugin) == 136);
static_assert(offsetof(CPlugin, m_iPluginInterfaceVersion) == 144);
static_assert(offsetof(CPlugin, m_pPluginModule) == 152);
static_assert(sizeof(CPlugin) == 160);

//---------------------------------------------------------------------------------
// Purpose: implenents passthroughs for plugins and their special helper functions
//---------------------------------------------------------------------------------
class CServerPlugin : public IServerPluginHelpers
{
public:
	CServerPlugin() = delete;
	CServerPlugin(const CServerPlugin&) = delete;
	CServerPlugin& operator=(const CServerPlugin&) = delete;
private:
	~CServerPlugin() = delete;
public:

	// management functions
	void LoadPlugins();
	void UnloadPlugins();
	bool UnloadPlugin( int index );
	bool LoadPlugin( const char *fileName );

	void DisablePlugins();
	void DisablePlugin( int index );

	void EnablePlugins();
	void EnablePlugin( int index );

	void PrintDetails();

	// multiplex the passthroughs
	virtual void			LevelInit( char const *pMapName, 
									char const *pMapEntities, char const *pOldLevel, 
									char const *pLandmarkName, bool loadGame, bool background );
	virtual void			ServerActivate( edict_t *pEdictList, int edictCount, int clientMax );
	virtual void			GameFrame( bool simulating );
	virtual void			LevelShutdown( void );

	virtual void			ClientActive( edict_t *pEntity, bool bLoadGame );
	virtual void			ClientFullyConnect( edict_t *pEntity );
	virtual void			ClientDisconnect( edict_t *pEntity );
	virtual void			ClientPutInServer( edict_t *pEntity, char const *playername );
	virtual void			SetCommandClient( int index );
	virtual void			ClientSettingsChanged( edict_t *pEdict );
	virtual bool			ClientConnect( edict_t *pEntity, const char *pszName, const char *pszAddress, char *reject, int maxrejectlen );
	virtual void			ClientCommandArgs( edict_t *pEntity, const CCommand &args );
	virtual void			NetworkIDValidated( const char *pszUserName, const char *pszNetworkID );
	virtual void			OnQueryCvarValueFinished( QueryCvarCookie_t iCookie, edict_t *pPlayerEntity, EQueryCvarValueStatus eStatus, const char *pCvarName, const char *pCvarValue );


	// implement helpers
	virtual void CreateMessage( edict_t *pEntity, DIALOG_TYPE type, KeyValues *data, IServerPluginCallbacks *plugin );
	virtual void ClientCommand( edict_t *pEntity, const char *cmd );
	virtual QueryCvarCookie_t StartQueryCvarValue( edict_t *pEntity, const char *pName );

public:
	int GetPluginCount() const { return m_Plugins.Count(); }
	CPlugin* const* GetPlugins() const { return m_Plugins.Base(); }
	CUtlVector<CPlugin *>	m_Plugins;
	IPluginHelpersCheck		*m_pPluginHelpersCheck;

public:
	//New plugin interface callbacks
	virtual void			OnEdictAllocated( edict_t *edict );
	virtual void			OnEdictFreed( const edict_t *edict  ); 

	// Native helper entry: retain the explicit borrowed helper receiver.
	static void CreateMessage(void* pHelpers, edict_t* pEntity, int type, KeyValues* pData, void* pPlugin);

};
static_assert(offsetof(CServerPlugin, m_Plugins) == 8);
static_assert(offsetof(CServerPlugin, m_pPluginHelpersCheck) == 40);

inline bool(*CServerPlugin__LoadPlugin)(CServerPlugin*, const char* pszFileName);
/* ==== CSERVERPLUGIN =================================================================================================================================================== */
// void CServerPlugin::CreateMessage(edict_t* pEntity, DIALOG_TYPE type, KeyValues* data, IServerPluginCallbacks* plugin)
inline void(*CServerPlugin__CreateMessage)(void* thisptr, edict_t* pEntity, int nType, KeyValues* pData, void* pPlugin);

extern CServerPlugin *g_pServerPluginHandler;

class IClient;
QueryCvarCookie_t SendCvarValueQueryToClient( IClient *client, const char *pCvarName, bool bPluginQuery );

#endif //SV_SERVERPLUGIN_H
