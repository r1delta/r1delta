//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $Date:         $
//
//-----------------------------------------------------------------------------
// $Log: $
//
// $NoKeywords: $
//=============================================================================//
#if !defined( CLIENT_H )
#define CLIENT_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "tier1/utllinkedlist.h"
#include "tier1/convar.h"
#include "tier1/checksum_crc.h"
#include "common/protocol.h"
#include "public/cdll_int.h"
#include "public/globalvars_base.h"
#include "public/soundflags.h"
#include "tier1/utlvector.h"
#include "tier1/mempool.h"
#include "engine/baseclientstate.h"
#include "common/netmessages.h"
#include "engine/client/clientframe.h"



struct model_t;

class ClientClass;
class CSfxTable;
class CPureServerWhitelist;

#define	MAX_DEMOS		32
#define	MAX_DEMONAME	32

struct AddAngle
{
	float total;
	float starttime;
};

class Snapshot;

class CClientSnapshotManager
{
public:
	CClientSnapshotManager() = delete;
	virtual ~CClientSnapshotManager();
	CClientSnapshotManager(const CClientSnapshotManager&) = delete;
	CClientSnapshotManager& operator=(const CClientSnapshotManager&) = delete;

	Snapshot* m_Frames;
	CUtlMemoryPool m_ClientFramePool;
};
static_assert(offsetof(CClientSnapshotManager, m_Frames) == 0x08);
static_assert(offsetof(CClientSnapshotManager, m_ClientFramePool) == 0x10);
static_assert(sizeof(CClientSnapshotManager) == 0x40);

//-----------------------------------------------------------------------------
// Purpose: CClientState should hold all pieces of the client state
//   The client_state_t structure is wiped completely at every server signon
//-----------------------------------------------------------------------------
class CClientState : public CBaseClientState, public CClientSnapshotManager
{
	typedef CBaseClientState BaseClass;

	typedef struct CustomFile_s
	{
		CRC32_t			crc;	//file CRC
		unsigned int	reqID;	// download request ID
	} CustomFile_t;

public:
	CClientState() = delete;
	~CClientState() override;
	CClientState(const CClientState&) = delete;
	CClientState& operator=(const CClientState&) = delete;

public: // IConnectionlessPacketHandler interface:
		
	bool ProcessConnectionlessPacket(struct netpacket_s *packet);

public: // CBaseClientState overrides:
	void Disconnect(bool bShowMainMenu, const char *reason) override;
	void ConnectionStart( INetChannel *chan ) override;
	void FullConnect( const netadr_t &adr ) override;
	bool SetSignonState ( int state, int count, NET_SignonState *msg ) override;
	void PacketStart(int incoming_sequence, int outgoing_acknowledged);
	void PacketEnd( void );
	void FileReceived( const char *fileName, unsigned int transferID, bool isReplayDemoFile );
	void FileRequested(const char *fileName, unsigned int transferID, bool isReplayDemoFile );
	void FileDenied(const char *fileName, unsigned int transferID, bool isReplayDemoFile );
	void ConnectionCrashed( const char * reason );
	void ConnectionClosing( const char * reason, unsigned char disconnectFlags ) override;
	const char *GetCDKeyHash( void );
	void SetFriendsID( uint friendsID, const char *friendsName );
	void SendClientInfo( void );
	void SendLoadingProgress( int nProgress );
	void SendServerCmdKeyValues( KeyValues *pKeyValues );
	bool SendNetMsg( INetMessage &msg, bool bForceReliable = false, bool bVoice = false );

	void InstallStringTableCallback( char const *tableName );
	bool HookClientStringTable( char const *tableName );
	bool InstallEngineStringTableCallback( char const *tableName );

	void StartUpdatingSteamResources();
	void CheckUpdatingSteamResources();
	void CheckFileCRCsWithServer();
	void FinishSignonState_New();
	void ConsistencyCheck(bool bForce);
	void RunFrame();

	void ReadDeletions( CEntityReadInfo &u );
	void ReadPacketEntities( CEntityReadInfo &u ) override;

	void SendQueuedEntityMessage( int iEntity );
	void RemoveQueuedMessageForEntity( int iEntity );

	// In case the client DLL is using the old interface to set area bits,
	// copy what they've passed to us into the m_chAreaBits array (and 0xFF-out the m_chAreaPortalBits array).
	void UpdateAreaBits_BackwardsCompatible();

	// Used to be pAreaBits.
	unsigned char** GetAreaBits_BackwardCompatibility();

	int GetHltvReplayDelay()const;
	float GetHltvReplayTimeScale()const;
	void StopHltvReplay();

public: // IServerMessageHandlers
	
	bool ProcessVoiceData(SVC_VoiceData* pMsg) override;
	bool ProcessCreateStringTable(SVC_CreateStringTable* pMsg) override;
	bool ProcessUpdateStringTable(SVC_UpdateStringTable* pMsg) override;
	bool ProcessDurangoVoiceData(SVC_DurangoVoiceData* msg) override;
	bool ProcessSounds(SVC_Sounds* msg) override;
	bool ProcessFixAngle(SVC_FixAngle* msg) override;
	bool ProcessCrosshairAngle(SVC_CrosshairAngle* msg) override;
	bool ProcessBSPDecal(SVC_BSPDecal* msg) override;
	bool ProcessGameEvent(SVC_GameEvent* msg) override;
	bool ProcessUserMessage(SVC_UserMessage* msg) override;
	bool ProcessEntityMessage(SVC_EntityMessage* msg) override;
	bool ProcessTempEntities(SVC_TempEntities* msg) override;
	bool ProcessRequestScreenshot(SVC_RequestScreenshot* msg) override;

	static bool ProcessVoiceData(IServerMessageHandler* pHandler, SVC_VoiceData* pMsg);
	static bool ProcessCreateStringTable(IServerMessageHandler* pHandler, SVC_CreateStringTable* pMsg);
	static bool ProcessUpdateStringTable(IServerMessageHandler* pHandler, SVC_UpdateStringTable* pMsg);
public:

	// If 'insimulation', returns the time (in seconds) at the client's current tick.
	// Otherwise, returns the exact client clock.
	float				GetTime() const;
	
	
	bool				IsPaused() const;

	float				GetFrameTime( void ) const;
	void				SetFrameTime( float dt );

	float				GetClientInterpAmount();		// Formerly cl_interp, now based on cl_interp_ratio and cl_updaterate.
		
	void				Clear( void );

	void				DumpPrecacheStats(  const char * name );

	// Public API to models
	model_t				*GetModel( int index );
	void				SetModel( int tableIndex );
	int					LookupModelIndex( char const *name );

	// Public API to generic
	char const			*GetGeneric( int index );
	void				SetGeneric( int tableIndex );
	int					LookupGenericIndex( char const *name );

	// Public API to sounds
	CSfxTable			*GetSound( int index );
	char const			*GetSoundName( int index );
	void				SetSound( int tableIndex );
	int					LookupSoundIndex( char const *name );
	void				ClearSounds();

	// Public API to decals
	char const			*GetDecalName( int index );
	void				SetDecal( int tableIndex );

	// customization files code
	void				CheckOwnCustomFiles(); // load own custom file
	void				CheckOthersCustomFile(CRC32_t crc); // check if we have to download custom files from server
	void				AddCustomFile( int slot, const char *resourceFile);

public:
	// Recovered from the native entity-frame publication in engine + 0xAA050.
	// The complete native allocation remains 0x19910 bytes; unrelated fields
	// keep their opaque storage rather than adopting another build's layout.
	byte m_Unknown10FF8[0x10];
	Snapshot* m_pPredictionFrame; // +0x11008, accepted entity baseline
	byte m_Unknown11010[0x20];
	uint32 m_nLastCommandAck; // +0x11030, promoted before PostNetworkDataReceived
	byte m_Unknown11034[0x88DC];

};  //CClientState
static_assert(offsetof(CClientState, m_pPredictionFrame) == 0x11008);
static_assert(offsetof(CClientState, m_nLastCommandAck) == 0x11030);
static_assert(sizeof(CClientState) == 0x19910);

#ifndef DEDICATED
extern	CClientState	&GetLocalClient( int nSlot = -1 );
extern CClientState		&GetBaseLocalClient(); // The player in the first slot (all split users depend on this one)
#endif


#ifndef DEDICATED
extern CGlobalVarsBase g_ClientGlobalVariables;
#endif

extern bool g_bClientGameDLLGreaterThanV13;

inline bool(*CClientState__ProcessCreateStringTable)(IServerMessageHandler*, SVC_CreateStringTable*);
inline bool(*CClientState__ProcessVoiceData)(IServerMessageHandler*, SVC_VoiceData*);
inline bool(*CClientState__ProcessUpdateStringTable)(IServerMessageHandler*, SVC_UpdateStringTable*);
#endif // CLIENT_H
