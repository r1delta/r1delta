//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef BASECLIENTSTATE_H
#define BASECLIENTSTATE_H
#ifdef _WIN32
#pragma once
#endif

#include "inetmsghandler.h"
#include "common/protocol.h"
#include "client_class.h"
#include "cdll_int.h"
#include "tier1/netadr.h"
#include "common.h"
#include "clockdriftmgr.h"
#include "tier1/convar.h"
#include "engine/net_datablock.h"
#include "tier1/utlstring.h"
#include "common/netmessages.h"
#include "tier1/utlmap.h"
#include "tier1/utlvector.h"

#include "matchmaking/imatchasync.h"

 // Only send this many requests before timing out.
#define CL_CONNECTION_RETRIES		4 

// Mininum time gap (in seconds) before a subsequent connection request is sent.
#define CL_MIN_RESEND_TIME			1.5f   
// Max time.  The cvar cl_resend is bounded by these.
#define CL_MAX_RESEND_TIME			20.0f   

// In release, send commands at least this many times per second
#define MIN_CMD_RATE				10.0f
#define MAX_CMD_RATE				128.0f

typedef intp SerializedEntityHandle_t;

extern ConVar cl_name;

class CNetChan;
abstract_class CBaseClientState;

// This represents a server's 
class C_ServerClassInfo
{
public:
				C_ServerClassInfo() = delete;
				~C_ServerClassInfo() = delete;

public:

	ClientClass	*m_pClientClass;
	char		*m_ClassName;
	char		*m_DatatableName;

	// This is an index into the network string table (GetBaseLocalClient().GetInstanceBaselineTable()).
	int			m_InstanceBaselineIndex; // INVALID_STRING_INDEX if not initialized yet.
};
static_assert(offsetof(C_ServerClassInfo, m_pClientClass) == 0x00);
static_assert(offsetof(C_ServerClassInfo, m_ClassName) == 0x08);
static_assert(offsetof(C_ServerClassInfo, m_DatatableName) == 0x10);
static_assert(offsetof(C_ServerClassInfo, m_InstanceBaselineIndex) == 0x18);
static_assert(sizeof(C_ServerClassInfo) == 0x20);

#define EndGameAssertMsg( assertion, msg ) \
	if ( !(assertion) )\
		Host_EndGame msg


class CNetworkStringTableContainer;
class PackedEntity;
class INetworkStringTable;
class CEntityReadInfo;	

struct DeferredConnection_t
{
	DeferredConnection_t()
	{
		m_bActive = false;
		m_nChallenge = 0;
		m_unGSSteamID = 0ull;;
		m_unLobbyID = 0ull;
		m_bGSSecure = false;
		m_bRequiresPassword = false;
		memset( m_chLobbyType, 0, sizeof( m_chLobbyType ) );
	}

	bool	m_bActive;
	bool	m_bGSSecure;
	bool	m_bRequiresPassword;
	char	m_chLobbyType[16];

	int		m_nChallenge;
	uint64	m_unGSSteamID;
	uint64	m_unLobbyID;
	netadr_t m_adrServerAddress;
};
static_assert(offsetof(DeferredConnection_t, m_nChallenge) == 0x14);
static_assert(offsetof(DeferredConnection_t, m_adrServerAddress) == 0x28);
static_assert(sizeof(DeferredConnection_t) == 0x40);

// 0 == public, 1 == private, 2 == double NAT'd private (for  direct connection)
struct Remote_t
{
	bool Resolve();

	CUtlString	m_szAlias; // debugging: "public", "private", "direct"
	CUtlString	m_szRetryAddress;
	// Address for actual packets (may  differ from m_szRetryAddress)
	netadr_t	m_adrRemote;
};
static_assert(offsetof(Remote_t, m_adrRemote) == 0x40);
static_assert(sizeof(Remote_t) == 0x58);

class CAddressList
{
public:

	CAddressList() {}

	void RemoveAll();
	bool IsRemoteInList( char const *pchAdrCheck ) const;
	bool IsAddressInList( const netadr_t &adr ) const;

	// Only adds if not in list already
	void AddRemote( char const *pchAddress, char const *pchAlias );

	void Describe( CUtlString &str );

	int	Count() const;
	Remote_t &Get( int index );
	const Remote_t &Get( int index ) const;
	const Remote_t *Base() const { return m_List.Base(); }

private:

	CUtlVector< Remote_t > m_List;
};
static_assert(sizeof(CAddressList) == 0x20);

// Classes to help with sending messages to server, with retries and timeouts

// Start by sending the message immediately. Wait for timeout before
// sending message again. 
// If maxAttempts exceeded with no response set state to AOS_FAILED and call callback.
// If a response is received set state to AOS_SUCCEEDED and call callback. 
// Result is only valid if state == AOS_SUCCEEDED
class CServerMsg : public IMatchAsyncOperation
{
public:

	// Methods of IMatchAsyncOperation
	bool IsFinished() { return m_eState > AOS_ABORTING; }
	AsyncOperationState_t GetState() { return m_eState; }
	uint64 GetResult() { return m_result; }
	void Abort() { m_eState = AOS_ABORTED; }

	// Timeout in seconds
	explicit CServerMsg( CBaseClientState *pParent, IMatchAsyncOperationCallback *pCallback, 
		const netadr_t& serverAdr, int socket, uint32 maxAttempts, double timeout );

	// Per frame update, check for timeout etc if state == AOS_RUNNING
	void Update( void );

	// Call this function to check if it is ok to process a msg
	bool IsValidResponse( const netadr_t &from, uint32 token );

	// Called by derived class when response received. Sets state to AOS_SUCCEEDED
	// and calls callback
	void ResponseReceived( uint64 result );

	// Methods derived class must implement. Token is a random number that can be 
	// used to match up a message-response pair. A new token is generated for each
	// SendMsg call; the last token generated can be queried using GetLastToken()
	virtual void SendMsg( const netadr_t& serverAdr, int socket, uint32 token ) = 0;

	// See comment for SendMsg()
	uint32 GetLastToken() { return m_lastToken; }

	const netadr_t& GetServerAddr() { return m_serverAdr; }

	// base client state parent
	CBaseClientState *m_pParent;

	// Data members
	AsyncOperationState_t m_eState;

	IMatchAsyncOperationCallback *m_pCallback;
	netadr_t m_serverAdr;
	int m_socket;

	double m_lastMsgSendTime;
	double m_timeOut;

	uint32 m_maxAttempts;
	uint32 m_numAttempts;

	uint64 m_result;

	uint32 m_lastToken;	// See comment for SendMsg()
};

class CServerMsg_CheckReservation : public CServerMsg
{
public:

	explicit CServerMsg_CheckReservation( CBaseClientState *pParent, IMatchAsyncOperationCallback *pCallback, 
		const netadr_t &serverAdr, int socket, uint64 reservationCookie, uint32 uiReservationStage );

	void Release();
	void SendMsg( const netadr_t& serverAdr, int socket, uint32 token );
	void ResponseReceived( const netadr_t& from, bf_read &msg, int32 hostVersion, uint32 token );

	uint64 m_reservationCookie;
	uint32 m_uiReservationStage;
};

class CServerMsg_Ping : public CServerMsg
{
public:

	explicit CServerMsg_Ping( CBaseClientState *pParent, IMatchAsyncOperationCallback *pCallback, 
		const netadr_t &serverAdr, int socket );

	void Release();
	void SendMsg( const netadr_t& serverAdrserverAdr, int socket, uint32 token );
	void ResponseReceived( const netadr_t& from, bf_read &msg, int32 hostVersion, uint32 token );

	double m_timeLastMsgSent;
};

// CBaseClientState
abstract_class CBaseClientState :
	public INetChannelHandler,
	public IConnectionlessPacketHandler,
	public IServerMessageHandler
{
	
public:
	static constexpr QWORD NATIVE_RVA = 0x24979E0;
	static constexpr size_t MAX_BASELINE_ENTITIES = 4096;
	static constexpr size_t ENCRYPTION_KEY_BYTES = 2048;
	static constexpr size_t LEVEL_NAME_BYTES = 64;
	static constexpr size_t RETRY_ADDRESS_BYTES = 1024;

	CBaseClientState() = delete;
	~CBaseClientState() override;
	CBaseClientState(const CBaseClientState&) = delete;
	CBaseClientState& operator=(const CBaseClientState&) = delete;

	void ConnectionStart(INetChannel* chan) override;
	void ConnectionClosing(const char* reason, unsigned char disconnectFlags) override;
	void ConnectionCrashed(const char* reason) override;
	void PacketStart(int incoming_sequence, int outgoing_acknowledged) override;
	void PacketEnd() override;
	void FileRequested(const char* fileName, unsigned int transferID, bool isReplayDemoFile) override;
	void FileReceived(const char* fileName, unsigned int transferID, bool isReplayDemoFile) override;
	void FileDenied(const char* fileName, unsigned int transferID, bool isReplayDemoFile) override;
	void FileSent(const char* fileName, unsigned int transferID, bool isReplayDemoFile) override;
	bool ProcessConnectionlessPacket(netpacket_t* packet) override;

	virtual void OnEvent(KeyValues* pEvent);
	virtual void Clear();
	virtual void Reset();
	virtual void FullConnect(const netadr_t& address);
	virtual void ConnectWithGameInfo(const char* publicAddress, bool deferred,
		int connectionType, const char* encryptionKey, int authProtocol, const char* gameName);
	virtual void Connect(const char* publicAddress, const char* encryptionKey);
	virtual void ConnectWithInvite(const char* publicAddress, const char* encryptionKey,
		const uint64* inviteIds, int inviteCount);
	virtual void ConnectWithPrivateAddress(const char* publicAddress, const char* privateAddress);
	virtual void ConnectSplitScreen(const char* publicAddress, const char* privateAddress, int numPlayers);
	virtual bool SetSignonState(int state, int count, NET_SignonState* msg);
	virtual void Disconnect(bool showMainMenu, const char* reason);
	virtual void SuppressNextDisconnect();
	virtual void SendConnectPacket(const netadr_t& address, int challengeNr);
	virtual const char* GetCDKeyHash();
	virtual void RunFrame();
	virtual void CheckForResend(bool forceResendNow);
	virtual void InstallStringTableCallback(const char* tableName);
	virtual bool HookClientStringTable(const char* tableName);
	virtual bool LinkClasses();
	virtual int GetConnectionRetryNumber() const;
	virtual const char* GetClientName();
	virtual void ReadPacketEntities(CEntityReadInfo& info) = 0;

	bool ProcessGetCvarValue(SVC_GetCvarValue* msg) override;
	bool ProcessStringCmd(NET_StringCmd* msg) override;
	bool ProcessSetConVar(NET_SetConVar* msg) override;
	bool ProcessSignonState(NET_SignonState* msg) override;
	bool ProcessSplitScreenUser(NET_SplitScreenUser* msg) override;
	bool ProcessPrint(SVC_Print* msg) override;
	bool ProcessServerInfo(SVC_ServerInfo* msg) override;
	bool ProcessSendTable(SVC_SendTable* msg) override;
	bool ProcessClassInfo(SVC_ClassInfo* msg) override;
	bool ProcessSetPause(SVC_SetPause* msg) override;
	bool ProcessPlaylists(SVC_Playlists* msg) override;
	bool ProcessCreateStringTable(SVC_CreateStringTable* msg) override;
	bool ProcessUpdateStringTable(SVC_UpdateStringTable* msg) override;
	bool ProcessSnapshot(SVC_Snapshot* msg) override;
	bool ProcessMenu(SVC_Menu* msg) override;
	bool ProcessGameEventList(SVC_GameEventList* msg) override;
	bool ProcessSplitScreen(SVC_SplitScreen* msg) override;
	bool ProcessCmdKeyValues(SVC_CmdKeyValues* msg) override;
	bool ProcessServerTick(SVC_ServerTick* msg) override;
	bool ProcessDLCNotifyOwnership(SVC_DLCNotifyOwnership* msg) override;
	bool ProcessPlaylistChange(SVC_PlaylistChange* msg) override;
	bool ProcessSetTeam(SVC_SetTeam* msg) override;
	bool ProcessPlaylistOverrides(SVC_PlaylistOverrides* msg) override;
	bool ProcessPlaylistPlayerCounts(SVC_PlaylistPlayerCounts* msg) override;

	inline	bool IsActive( void ) const { return m_nSignonState == SIGNONSTATE::SIGNONSTATE_FULL; };
	inline	bool IsConnected( void ) const { return m_nSignonState >= SIGNONSTATE::SIGNONSTATE_CONNECTED; };
	inline	bool IsConnecting( void ) const { return m_nSignonState >= SIGNONSTATE::SIGNONSTATE_NONE; }

	struct ReservationResponseReply_t
	{
		ReservationResponseReply_t() { m_uiResponse = 0; m_bValveDS = false; m_numGameSlots = 0; }
		netadr_t m_adrFrom;
		uint8 m_uiResponse;
		bool m_bValveDS;
		uint32 m_numGameSlots;
	};

	static ClientClass* FindClientClass(const char *pClassName);

	CClockDriftMgr& GetClockDriftMgr();
	
	int GetClientTickCount() const;	// Get the client tick count.
	void SetClientTickCount( int tick );

	int GetServerTickCount() const;
	void SetServerTickCount( int tick );

	void SetClientAndServerTickCount( int tick );

	INetworkStringTable *GetStringTable( const char * name ) const;
	
	PackedEntity *GetEntityBaseline( int iBaseline, int nEntityIndex );
	void SetEntityBaseline(int iBaseline, ClientClass *pClientClass, int index, SerializedEntityHandle_t handle);
	void CopyEntityBaseline( int iFrom, int iTo );
	void FreeEntityBaselines();
	bool GetClassBaseline( int iClass, SerializedEntityHandle_t *pHandle );
	void UpdateInstanceBaseline( int nStringNumber );
	ClientClass *GetClientClass( int i );

	void ForceFullUpdate( char const *pchReason );
	void SendStringCmd(const char * command);
	

	int				GetViewEntity();
	void			HandleDeferredConnection();
	void			SetConnectionPassword( char const *pchCurrentPW );
	void			ResetConnectionRetries();

	CNetChan* GetNetChannel() const { return m_NetChannel; }
	SIGNONSTATE GetSignonState() const volatile { return m_nSignonState; }
	bool& RestrictServerCommands() { return m_bRestrictServerCommands; }
	CNetworkStringTableContainer* GetStringTableContainer() const { return m_StringTableContainer; }
	void EnforceServerCommandRestriction();
	char InternalProcessStringCmd(NET_StringCmd* pMsg, char bIsHLTV);

	static CBaseClientState* FromConnectionlessHandler(IConnectionlessPacketHandler* pHandler)
	{
		return static_cast<CBaseClientState*>(pHandler);
	}
	static CBaseClientState* FromMessageHandler(IServerMessageHandler* pHandler)
	{
		return static_cast<CBaseClientState*>(pHandler);
	}

	static bool ProcessConnectionlessPacket(IConnectionlessPacketHandler* pHandler, netpacket_t* pPacket);
	static bool ProcessGetCvarValue(IServerMessageHandler* pHandler, SVC_GetCvarValue* pMsg);
	static bool ProcessServerInfo(IServerMessageHandler* pHandler, SVC_ServerInfo* pMsg);
	static void SendConnectPacket(CBaseClientState* pState, const netadr_t& target, int challenge);


private:
	bool PrepareSteamConnectResponse( uint64 unGSSteamID, bool bGSSecure, const netadr_t &adr, bf_write &msg );
	void SendReserveServerMsg();	
	void SendReserveServerChallenge();
	void BuildReserveServerPayload( bf_write &msg, int nChallengeNr );

	void SendReservationCheckMsg( const netadr_t &netAdrPublic, uint64 nServerReservationCookie );

	int FindSplitPlayerSlot( int nPlayerIndex );

	void ConnectInternal( const char *pchPublicAddress, char const *pchPrivateAddress, int numPlayers, const char* szJoinType );

	void RememberIPAddressForLobby( uint64 unLobbyID, const netadr_t &adrRemote );
	bool IsRemoteInList( char const *pchAdrCheck ) const;
	bool ShouldUseDirectConnectAddress( const CAddressList &list ) const;

public:
	// Connection to server.			
	struct DirectConnectLobby_t
	{
		DirectConnectLobby_t() : m_flEndTime( -1 ), m_unLobbyID( 0ull ) {}

		float		m_flEndTime;
		netadr_t	m_adrRemote;
		uint64		m_unLobbyID;
	};

	int m_Socket; // network socket
	CNetChan* m_NetChannel; // Our sequenced channel to the remote server.
	bool m_bSplitScreenUser;
	unsigned int m_nChallengeNr; // connection challenge number
	double m_flConnectTime; // If gap of connect_time to net_time > 3000, then resend connect packet
	int m_nRetryNumber; // number of retry connection attempts
	int m_nRetryMax; // max # of retry attempts allowed
	bool m_bUnknownConnectionFlag;
	CAddressList m_Remote;
	uint64 m_UnknownConnectionId;
	bool m_bUnknownJoinFlag;
	SIGNONSTATE m_nSignonState; // see SIGNONSTATE_* definitions
	double m_flNextCmdTime; // When can we send the next command packet?
	int m_nServerCount; // server identification for prespawns, must match the svs.spawncount which
	int m_nCurrentSequence; // this is the sequence number of the current incoming packet
	CClockDriftMgr m_ClockDriftMgr;
	int m_nDeltaTick; // last valid received snapshot (server) tick
	int m_nStringTableAckTick;
	bool m_bPaused; // send over by server
	int m_nViewEntity; // player point of view override
	int m_nPlayerSlot; // own player entity index-1. skips world. Add 1 to get cl_entitites index;
	int m_nSplitScreenSlot;
	char m_szLevelName[LEVEL_NAME_BYTES]; // for display on solo scoreboard
	char m_szLevelNameShort[LEVEL_NAME_BYTES]; // removes maps/ and .bsp extension
	char m_szLastLevelNameShort[LEVEL_NAME_BYTES]; // stores the previous value of m_szLevelNameShort when that gets cleared
	int m_nLevelType; // 0 = normal, 1 = lobby (mp_lobby), 2 = training (mp_npe)
	uint8 m_UnknownLevelMetadata[0x44];
	int m_nMaxClients; // max clients on server
	int m_nNumPlayersToConnect; // number of clients to connect to server.
	int m_UnknownConnectionWords[2];
	uint8 m_UnknownConnectionData[0x104];
	int m_UnknownAuthWord;
	float m_UnknownConnectTimes[2];
	bool m_bUnknownChallengeFlag;
	DeferredConnection_t m_DeferredConnection;
	PackedEntity* m_pEntityBaselines[2][MAX_BASELINE_ENTITIES]; // storing entity baselines
	C_ServerClassInfo* m_pServerClasses;
	int m_nServerClasses;
	int m_nServerClassBits;
	char m_szEncryptionKey[ENCRYPTION_KEY_BYTES];
	unsigned int m_iEncryptionKeySize;
	CNetworkStringTableContainer* m_StringTableContainer;
	bool m_bRestrictServerCommands; // If true, then the server is only allowed to execute commands marked with FCVAR_SERVER_CAN_EXECUTE on the client.
	bool m_bRestrictClientCommands; // If true, then IVEngineClient::ClientCmd is only allowed to execute commands marked with FCVAR_CLIENTCMD_CAN_EXECUTE on the client.
	bool m_bServerInfoProcessed;
	char m_szRetryAddress[RETRY_ADDRESS_BYTES];
	bool m_bUnknownInviteConnect;
	bool m_bUnknownConnectionTail;
	ClientDataBlockReceiver m_DataBlockReceiver;
private:
	static void ForwardStringCmdToServer(const char* pszCommand);
};

static_assert(offsetof(CBaseClientState, m_Socket) == 0x18);
static_assert(offsetof(CBaseClientState, m_NetChannel) == 0x20);
static_assert(offsetof(CBaseClientState, m_Remote) == 0x48);
static_assert(offsetof(CBaseClientState, m_nSignonState) == 0x74);
static_assert(offsetof(CBaseClientState, m_ClockDriftMgr) == 0x88);
static_assert(offsetof(CBaseClientState, m_szLevelName) == 0xEC);
static_assert(offsetof(CBaseClientState, m_szLevelNameShort) == 0x12C);
static_assert(offsetof(CBaseClientState, m_nLevelType) == 0x1AC);
static_assert(offsetof(CBaseClientState, m_nMaxClients) == 0x1F4);
static_assert(offsetof(CBaseClientState, m_DeferredConnection) == 0x318);
static_assert(offsetof(CBaseClientState, m_pEntityBaselines) == 0x358);
static_assert(offsetof(CBaseClientState, m_pServerClasses) == 0x10358);
static_assert(offsetof(CBaseClientState, m_nServerClasses) == 0x10360);
static_assert(offsetof(CBaseClientState, m_nServerClassBits) == 0x10364);
static_assert(offsetof(CBaseClientState, m_StringTableContainer) == 0x10B70);
static_assert(offsetof(CBaseClientState, m_bRestrictServerCommands) == 0x10B78);
static_assert(offsetof(CBaseClientState, m_szRetryAddress) == 0x10B7B);
static_assert(offsetof(CBaseClientState, m_DataBlockReceiver) == 0x10F80);
static_assert(sizeof(CBaseClientState) == 0x10FB8);

inline CBaseClientState* g_pClientState;
inline bool(*CBaseClientState__ProcessConnectionlessPacket)(IConnectionlessPacketHandler* pHandler, netpacket_t* pPacket);
inline bool(*CBaseClientState__ProcessGetCvarValue)(IServerMessageHandler* pHandler, SVC_GetCvarValue* pMsg);
inline char(*CBaseClientState__InternalProcessStringCmd)(CBaseClientState*, NET_StringCmd*, char bIsHLTV);
inline ClientClass*(*CBaseClientState__FindClientClass)(const char* pszName);
inline void(*CBaseClientState__SendConnectPacket)(CBaseClientState* pState, const netadr_t& target, int challenge);
inline bool(*CBaseClientState__ProcessServerInfo)(IServerMessageHandler* pHandler, SVC_ServerInfo* pMsg);


inline CClockDriftMgr& CBaseClientState::GetClockDriftMgr()
{
	return m_ClockDriftMgr;
}


inline void CBaseClientState::SetClientTickCount( int tick )
{
	m_ClockDriftMgr.m_nClientTick = tick;
}

inline int CBaseClientState::GetClientTickCount() const
{
	return m_ClockDriftMgr.m_nClientTick;
}

inline int CBaseClientState::GetServerTickCount() const
{
	return m_ClockDriftMgr.m_nServerTick;
}

inline void CBaseClientState::SetServerTickCount( int tick )
{
	m_ClockDriftMgr.m_nServerTick = tick;
}

inline void CBaseClientState::SetClientAndServerTickCount( int tick )
{
	m_ClockDriftMgr.m_nServerTick = m_ClockDriftMgr.m_nClientTick = tick;
}

#endif // BASECLIENTSTATE_H
