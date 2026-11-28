//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $NoKeywords: $
//=============================================================================//
#if !defined( SERVER_H )
#define SERVER_H
#ifdef _WIN32
#pragma once
#endif


#include "tier0/platform.h"
#include "engine/packed_entity.h"
#include "tier1/bitbuf.h"
#include "tier1/netadr.h"
#include "tier1/checksum_crc.h"
#include "public/engine/maxplayers.h"
#include "engine/server/sv_client.h"
#include "engine/baseserver.h"
class IHLTVDirector;
class IReplayDirector;
struct model_t;
struct SoundInfo_t;


class CGameTrace;
class ITraceFilter;
class CEventInfo;
typedef CGameTrace trace_t;
typedef int TABLEID;
class IChangeInfoAccessor;
class CPureServerWhitelist;


// find a server class
ServerClass* SV_FindServerClass( const char *pName );
ServerClass* SV_FindServerClass( int index );


//=============================================================================

// Max # of master servers this server can be associated with

class CGameServer : public CBaseServer
{
	typedef CBaseServer BaseClass;

public:
	CGameServer() = delete;
	~CGameServer() override;
	CGameServer(const CGameServer&) = delete;
	CGameServer& operator=(const CGameServer&) = delete;


public: // IServer implementation

	bool	IsPausable( void ) const;
	void	Init( bool isDedicated );
	void	Clear( void );
	void	Shutdown( void );
	void	SetMaxClients(int number);

public: 
	void	InitMaxClients( void );
	bool	SpawnServer( char *mapname, char *mapGroupNmae, char *startspot );
	void	SetMapGroupName( char const *mapGroupName );
	void	SetQueryPortFromSteamServer();
	void	CopyPureServerWhitelistToStringTable();
	void 	RemoveClientFromGame( CBaseClient *client );

	void	SyncClientUpdates();
	bool	ShouldSyncClientUpdates();

	void	SendClientMessages ( bool bSendSnapshots );
	void	FinishRestore();
	void	BroadcastSound( SoundInfo_t &sound, IRecipientFilter &filter );
	bool	IsLevelMainMenuBackground( void )	{ return m_bIsLevelMainMenuBackground; }

	// This is true when we start a level and sv_pure is set to 1.
	bool	IsInPureServerMode() const;
	CPureServerWhitelist * GetPureServerWhitelist() const;
	
	CGameClient *Client( int i );

	bool	AnyClientsInHltvReplayMode();

protected :

	// Reload the whitelist files for pure server mode.
	void		ReloadWhitelist( const char *pMapName );

	CBaseClient *CreateNewClient( int slot );
	bool FinishCertificateCheck( const netadr_t &adr, int nAuthProtocol, const char *szRawCertificate ) override;
	void		CopyTempEntities( CFrameSnapshot* pSnapshot );
	void		AssignClassIds();


	// Data
public:

	static constexpr size_t MAX_CLIENTS_OFFSET = CBaseServer::MAX_CLIENTS_OFFSET;
	static constexpr size_t STOCK_CLIENTS_OFFSET = 0x1E0;
	static constexpr QWORD NATIVE_RVA = 0x2659550;
	bool		m_bLoadgame;			// handle connections specially
	
	char		m_szStartspot[64];
	
	int			num_edicts;
	int			max_edicts;
	edict_t		*edicts;			// Can array index now, edict_t is fixed
	IChangeInfoAccessor *edictchangeinfo; // HACK to allow backward compat since we can't change edict_t layout

	int			m_nMinClientsLimit;    // Min slots allowed on server.
	int			m_nMaxClientsLimit;    // Max allowed on server.
	
	bool		allowsignonwrites;
	bool	    dll_initialized;    // Have we loaded the game dll.
	bool allowDisconnects;

	bool		m_bIsLevelMainMenuBackground;	// true if the level running only as the background to the main menu

	CUtlVector<CEventInfo*>	m_TempEntities;		// temp entities

	bf_write			m_FullSendTables;
	CUtlMemory<byte>	m_FullSendTablesBuffer;

	bool		m_bLoadedPlugins;


public:

	// New style precache lists are done this way
	void		CreateEngineStringTables( void );

	INetworkStringTable *GetModelPrecacheTable( void ) const;
	INetworkStringTable *GetGenericPrecacheTable( void ) const;
	INetworkStringTable *GetSoundPrecacheTable( void ) const;
	INetworkStringTable *GetDecalPrecacheTable( void ) const;

	
	// Accessors to model precaching stuff
	int			PrecacheModel( char const *name, int flags, model_t *model = NULL );
	model_t		*GetModel( int index );
	int			LookupModelIndex( char const *name );

	// Accessors to model precaching stuff
	int			PrecacheSound( char const *name, int flags );
	char const	*GetSound( int index );
	int			LookupSoundIndex( char const *name );

	int			PrecacheGeneric( char const *name, int flags );
	char const	*GetGeneric( int index );
	int			LookupGenericIndex( char const *name );

	int			PrecacheDecal( char const *name, int flags );
	int			LookupDecalIndex( char const *name );

	void		DumpPrecacheStats( INetworkStringTable *table );

	bool		IsHibernating() const;
	void		UpdateHibernationState();
	void		UpdateHibernationStateDeferred();
	void		UpdateReservedState();

	void		ExecGameTypeCfg( const char *mapname );

private:
	void		SetHibernating( bool bHibernating );

};

//============================================================================

class IServerGameDLL;
class IServerGameEnts;
class IServerGameClients;
class IServerGameTags;
extern IServerGameDLL	*serverGameDLL;
extern bool g_bServerGameDLLGreaterThanV5;
extern IServerGameEnts *serverGameEnts;

extern IServerGameClients *serverGameClients;
extern int g_iServerGameClientsVersion;	// This matches the number at the end of the interface name (so for "ServerGameClients004", this would be 4).

extern IHLTVDirector *serverGameDirector;
extern IReplayDirector *serverReplayDirector;

extern IServerGameTags *serverGameTags;

// Master server address struct for use in building heartbeats
extern	ConVar	skill;
extern	ConVar	deathmatch;
extern	ConVar	coop;

extern	CGameServer	sv;				// local server
extern	CGameClient	*host_client;	// current processing client


static_assert(offsetof(CGameServer, m_bLoadgame) == 0x33EEE0);
static_assert(offsetof(CGameServer, m_szStartspot) == 0x33EEE1);
static_assert(offsetof(CGameServer, num_edicts) == 0x33EF24);
static_assert(offsetof(CGameServer, edicts) == 0x33EF30);
static_assert(offsetof(CGameServer, m_nMinClientsLimit) == 0x33EF40);
static_assert(offsetof(CGameServer, m_nMaxClientsLimit) == 0x33EF44);
static_assert(offsetof(CGameServer, m_TempEntities) == 0x33EF50);
static_assert(offsetof(CGameServer, m_FullSendTables) == 0x33EF70);
static_assert(offsetof(CGameServer, m_FullSendTablesBuffer) == 0x33EF90);
static_assert(offsetof(CGameServer, m_bLoadedPlugins) == 0x33EFA8);
static_assert(CGameServer::NATIVE_RVA + CGameServer::MAX_CLIENTS_OFFSET == 0x265971C);

class IClient;
// Active server slots (0 while no server runs); slot lookup returns the
// native IClient subobject, never the full CGameClient receiver.
int SV_GetClientCount();
IClient* SV_GetClient(int nSlot);
inline uint8* g_pSvClientSlots;
inline int* g_pnSvClientSlotCount;
// The server's slot array (sv.m_Clients): the first CGameClient (stock RVA
// 0x2659730), and the IClient sub-object of slot 0 (stock RVA 0x2659738).
// Valid once engine.dll is mapped; may be called from engine hook context
// methods (the array is allocated on first use).
uint8* MaxPlayers_GetGameClients();
uint8* MaxPlayers_GetClientSlots();

inline CGameClient *CGameServer::Client( int i )
{
	return CGameClient::FromIClient( SV_GetClient( i ) );
}
#endif // SERVER_H
