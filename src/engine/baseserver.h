//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef BASESERVER_H
#define BASESERVER_H
#ifdef _WIN32
#pragma once
#endif

#include <iserver.h>
#include "tier1/netadr.h"
#include "tier1/bitbuf.h"
#include "tier1/utlvector.h"
#include "baseclient.h"
#include "common/netmessages.h"
#include "engine/server/sv_client.h"
#include "tier1/utlmap.h"
#include "tier1/utlstring.h"
#include "tier0/threadtools.h"
#include "public/engine/maxteams.h"

class ConVar;
class CNetworkStringTableContainer;
class PackedEntity;
class ServerClass;
class INetworkStringTable;	
typedef intp SerializedEntityHandle_t;

enum server_state_t
{
	ss_dead = 0,	// Dead
	ss_loading,		// Spawning
	ss_active,		// Running
	ss_paused,		// Running, but paused
};

// MAX_CHALLENGES is made large to prevent a denial
//  of service attack that could cycle all of them
//  out before legitimate users connected
#define MAX_CHALLENGES 16384

// time a challenge is valid for, in seconds
#define CHALLENGE_LIFETIME 60*60.0f

// MAX_DELTA_TICKS defines the maximum delta difference allowed 
// for delta compression, if clients request on older tick as
// delta baseline, send a full update. 
#define MAX_DELTA_TICKS	192		// this is about 3 seconds

typedef struct
{
	netadr_t  adr;       // Address where challenge value was sent to.
	int			challenge; // To connect, adr IP address must respond with this #
	float		time;      // # is valid for only a short duration.
} challenge_t;


enum LobbyType : int32
{
    PARTY_LOBBY = 0,
    GAME_LOBBY = 1,
    NUM_LOBBY_TYPES = 2,
};
static_assert(sizeof(netadr_t) == 0x18);
static_assert(offsetof(challenge_t, challenge) == 0x18);
static_assert(offsetof(challenge_t, time) == 0x1C);
static_assert(sizeof(challenge_t) == 0x20);
class CBaseServer  : public IServer
{
friend class CMaster;

public:
    static constexpr size_t STATE_OFFSET = 0x08;
    static constexpr size_t MAP_NAME_OFFSET = 0x14;
    static constexpr size_t MAX_CLIENTS_OFFSET = 0x1CC;
    static constexpr size_t STOCK_CLIENT_COUNT = 19;

    CBaseServer() = delete;
    ~CBaseServer() override;
    CBaseServer(const CBaseServer&) = delete;
    CBaseServer& operator=(const CBaseServer&) = delete;

    server_state_t GetState() const volatile { return m_State; }
    bool ProcessConnectionlessPacket(netpacket_t* pPacket) override;
    int GetNumClients() const override;
    int GetNumProxies() const override;
    int GetNumFakeClients() const override;
    int GetMaxClients() const override;
    IClient* FindClientByName(const char* pszName) override;
    IClient* GetClient(int nIndex) override;
    int GetUDPPort() const override;
    float GetTime() const override;
    int GetTick() const override;
    float GetTickInterval() const override;
    float GetTimescale() const override;
    const char* GetName() const override;
    const char* GetMapName() const override;
    int GetSpawnCount() const override;
    int GetNumClasses() const override;
    int GetClassBits() const override;
    void GetNetStats(float& flAverageIn, float& flAverageOut) override;
    int GetNumPlayers() override;
    bool GetPlayerInfo(int nClientIndex, player_info_t* pInfo) override;
    bool IsActive() const override;
    bool IsLoading() const override;
    bool IsDedicated() const override;
    bool IsPaused() const override;
    bool IsMultiplayer() const override;
    bool IsPausable() const override;
    bool IsHLTV() const override;
    bool IsReplay() const override;
    const char* GetPassword() const override;
    void SetPaused(bool bPaused) override;
    void SetTimescale(float flTimescale) override;
    void SetPassword(const char* pszPassword) override;
    void BroadcastMessageToFilter(INetMessage& message, IRecipientFilter& filter) override;
    void BroadcastMessage(INetMessage& message, bool bOnlyActive = false, bool bReliable = false) override;
    void DisconnectClient(IClient* pClient, const char* pszReason) override;

    virtual float GetCPUUsage();
    virtual void BroadcastPrintf(const char* pszFormat, ...);
    virtual void SetMaxClients(int nMaxClients);
    virtual void PauseOnNextFrame();
    virtual void SetMasterServerRulesDirty();
    virtual int WriteDeltaEntities(CBaseClient* pClient, CServerClientFrame* pTo,
        CServerClientFrame* pFrom, bf_write& buffer, int nBaselineTick, uint32 nBaselineSequence);
    virtual void WriteTempEntities(CBaseClient* pClient, int nFromSequence,
        int nToSequence, bf_write& buffer, int nMaxEvents);
    virtual void Init(bool bDedicated);
    virtual void Clear();
    virtual void Shutdown();
    virtual void RemoveClientFromGame(CBaseClient* pClient);
    virtual void SendClientMessages(bool bSendSnapshots);
    virtual void FillServerInfo(SVC_ServerInfo& info);
    virtual void UserInfoChanged(int nClientIndex);
    virtual void RejectConnection(int nSocket, const netadr_t& address, const char* pszFormat, ...);
    virtual CBaseClient* CreateNewClient(int nSlot);
    virtual bool FinishCertificateCheck(const netadr_t& address, int nAuthProtocol, const char* pszCertificate);
    virtual int GetChallengeNr(const netadr_t& address);
    virtual bool CheckProtocol(const netadr_t& address, int nProtocol);
    virtual bool CheckChallengeNr(const netadr_t& address, int nChallenge);
    virtual bool CheckChallengeType(CBaseClient* pClient, int nNewUserID, const netadr_t& address,
        int nAuthProtocol, const char* pszCookie, int nCookieBytes);
    virtual bool CheckPassword(const netadr_t& address, const char* pszPassword, const char* pszName);
    virtual void ReplyChallenge(int nSocket, const netadr_t& address, bf_read& request, bool bLobbyChallenge);
    virtual void CalculateCPUUsage();

    static bool ProcessConnectionlessPacket(CBaseServer* pServer, netpacket_t* pPacket);
    static int WriteDeltaEntities(CBaseServer* pServer, CBaseClient* pClient,
        CServerClientFrame* pTo, CServerClientFrame* pFrom, bf_write* pBuffer,
        int nBaselineTick, uint32 nBaselineSequence);
    void UpdateSplitScreenLinks();

	bool RestartOnLevelChange();
	FORCEINLINE bool IsDedicatedForXbox( void ) const { return m_bIsDedicatedForXbox; }

	void	RunFrame( void );
	void	ProcessVoice( void );
	void	InactivateClients( void );
	void	ReconnectClients( void );
	void	CheckTimeouts (void);
	void	UpdateUserSettings(void);
	void	SendPendingServerInfo(void);
	void	OnSteamServerLogonSuccess( uint32 externalIP );

	INetworkStringTable *GetInstanceBaselineTable( void );
	INetworkStringTable *GetLightStyleTable( void );
	INetworkStringTable *GetUserInfoTable( void );


	float	GetFinalTickTime( void ) const;

	void	SendQueryPortToClient( netadr_t &adr );

	void	RecalculateTags( void );
	void	AddTag( const char *pszTag, const char *pszSubTagValue = NULL );
	void	RemoveTag( const char *pszTag, bool bSubTag = false );

	CBaseClient *GetBaseUserForSplitClient( CBaseClient *pSplitUser );

	void QueueSplitScreenDisconnect( CBaseClient *pSplitHost, CBaseClient *pSplitUser );
	void ProcessSplitScreenDisconnects();

	void		UpdateGameType();
	void		UpdateGameData();
	
	char const  *GetGameType() const;
	char const *GetGameData() const;
	int GetGameDataVersion() const;

	bool IsPlayingSoloAgainstBots() const;
	bool ShouldHideServer() const;
	bool ShouldHideFromMasterServer() const;
	int  GetMaxHumanPlayers() const;
	int  GetNumHumanPlayers() const;

	void GetMasterServerPlayerCounts( int &nHumans, int &nMaxHumanSlots, int &nBots );

	void OnPasswordChanged();

	void ShowTags() const;
	uint64 GetMatchId()const;
protected:
	CBaseClient *GetFreeClient( const netadr_t &adr );

	// Keep the master server data updated.
	bool	ShouldUpdateMasterServer();
	
	void			CheckMasterServerRequestRestart();
	void			UpdateMasterServer();
	void			UpdateMasterServerRules();
	void			ForwardPacketsFromMasterServerUpdater();

	void SetRestartOnLevelChange(bool state);

	bool RequireValidChallenge( const netadr_t &adr );
	bool ValidChallenge( const netadr_t &adr, int challengeNr );
	bool ValidInfoChallenge( const netadr_t &adr, const char *nugget );

	void ClearBaselineHandles( void );

	// Data
public:

	struct SplitDisconnect_t
	{
		CBaseClient *m_pUser;
		CBaseClient *m_pSplit;
	};

    server_state_t m_State; // some actions are only valid during load
    int32 m_Socket; // network socket
    int32 m_nTickCount; // current server tick
    char m_szMapname[64]; // map name and path without extension
    char m_szMapGroupName[64]; // map group name
    char m_Password[32]; // server password
    LobbyType m_lobbyType;
    uint32 worldmapCRC; // For detecting that client has a hacked local copy of map, the client will be dropped if this occurs.
    uint32 clientDllCRC; // The dll that this server is expecting clients to be using.
    uint32 stringTableCRC;
    CNetworkStringTableContainer* m_StringTables; // newtork string table container
    INetworkStringTable* m_pInstanceBaselineTable;
    INetworkStringTable* m_pLightStyleTable;
    INetworkStringTable* m_pUserInfoTable;
    INetworkStringTable* m_pServerQueryTable;
    INetworkStringTable* m_pDownloadableFileTable;
    bool m_bPauseOnNextFrame;
    bool m_final_tick;
    bool m_playlistIsLockedIn;
    bool m_isSimulatingThisFrame;
    bf_write m_Signon;
    CUtlMemory<unsigned char> m_SignonBuffer;
    int32 serverclasses; // number of unique server classes
    int32 serverclassbits; // log2 of serverclasses
    char m_uniqueServerId[128];
    bool m_bUnknownServerFlag1C0;
    float m_latestJoinTime;
    int32 m_nUserid; // increases by one with every new client
    int32 m_nMaxClients;
    int32 m_nSpawnCount; // Number of servers spawned since start,
    float m_flTickInterval; // time for 1 tick in seconds
    float m_flTimescale; // the game time scale (multiplied in conjunction with host_timescale)
    CGameClient m_Clients[STOCK_CLIENT_COUNT]; // array of up to [maxclients] client slots.
    bool m_bIsDedicated;
    bool m_bIsDedicatedForXbox;
    CUtlVector<challenge_t> m_ServerQueryChallenges; // prevent spoofed IP's from server queries/connecting
    float m_fCPUPercent;
    float m_fStartTime;
    float m_fLastCPUCheckTime;
    // Per-team storage, indexed by team number and sized by the stock slot
    // count (docs/re/teams.md). engine/maxteams_engine.cpp moves both arrays
    // to SDK storage for TEAM_COUNT_SDK teams; these stock copies are unused.
    int32 m_nTeamJoinValues[TEAM_ARRAY_ENGINE_STOCK];       // [INFERENCE] ConnectClient (+0x134D32) stores the joining client's +0x2E0 value when the game DLL's vfunc +0x1C8(team) returns 0; never read
    bool m_bTeamHasNoActiveClient[TEAM_ARRAY_ENGINE_STOCK]; // [INFERENCE] +0x134E20: no connected client with m_nInitialTeam == team (sv_useReputation)
    bool m_bUnknown33EEBB;                                  // set by ConnectClient (+0x134DCF) and CreateFakeClient (+0x1395FE); not per-team
    CUtlVector<SplitDisconnect_t> m_QueuedForDisconnect;

	bool	IsReserved() const;
	void	Unreserve();	// clear reservation if there is one
	void	UpdateReservedState();

	uint64	GetReservationCookie() const;
	void	SetReservationCookie( uint64 uiCookie, PRINTF_FORMAT_STRING char const *pchReasonFormat, ... ) FMTFUNCTION( 3, 4 );
	bool ReserveServerForQueuedGame( char const *szReservationPayload );
	
	bool	IsExclusiveToLobbyConnections() const;
	bool	IsSinglePlayerGame() const; // won't allow external connections, no heartbeat to master server, etc.
	int		GetNumGameSlots() const;

	enum EReservationStatus_t
	{
		kEReservationStatusRejected = 0,		// Reservation is reject, client should go away
		kEReservationStatusSuccess = 1,			// Reservation is fully completed, client can connect
		kEReservationStatusPending = 2,			// Reservation is pending, client should wait and might get success packet later
	};
	void	SendReservationStatus( EReservationStatus_t kEReservationStatus );
	void	ClearReservationStatus();

	void	FlagForSteamIDReuseAfterShutdown();

private:

	// Gets the next user ID mod SHRT_MAX and unique (not used by any active clients).
	int			GetNextUserID();


	void		ClearTagStrings();
	void		AddTagString( CUtlString &dest, char const *pchString );

protected:
	CBaseClient *GetFreeClientInternal( const netadr_t &adr );

	struct QueueMatchPlayer_t
	{
		uint32 m_uiAccountID;
		netadr_t m_adr;
		uint32 m_uiToken;
		uint32 m_uiReservationStage;
	};
	bool CanAcceptChallengesFrom( const netadr_t &adrFrom ) const;
	struct ReservationStatus_t
	{
		ReservationStatus_t() : m_bActive( false ), m_bSuccess( false )
		{
		}

		bool		m_bActive;
		bool		m_bSuccess;
		netadr_t	m_Remote;
	};
};

static_assert(sizeof(CGameClient) == 0x2BB98);
static_assert(offsetof(CBaseServer, m_State) == 0x08);
static_assert(offsetof(CBaseServer, m_Socket) == 0x0C);
static_assert(offsetof(CBaseServer, m_nTickCount) == 0x10);
static_assert(offsetof(CBaseServer, m_szMapname) == 0x14);
static_assert(offsetof(CBaseServer, m_szMapGroupName) == 0x54);
static_assert(offsetof(CBaseServer, m_Password) == 0x94);
static_assert(offsetof(CBaseServer, m_lobbyType) == 0xB4);
static_assert(offsetof(CBaseServer, m_StringTables) == 0xC8);
static_assert(offsetof(CBaseServer, m_pServerQueryTable) == 0xE8);
static_assert(offsetof(CBaseServer, m_Signon) == 0x100);
static_assert(offsetof(CBaseServer, m_SignonBuffer) == 0x120);
static_assert(offsetof(CBaseServer, serverclasses) == 0x138);
static_assert(offsetof(CBaseServer, m_uniqueServerId) == 0x140);
static_assert(offsetof(CBaseServer, m_latestJoinTime) == 0x1C4);
static_assert(offsetof(CBaseServer, m_nUserid) == 0x1C8);
static_assert(offsetof(CBaseServer, m_nMaxClients) == 0x1CC);
static_assert(offsetof(CBaseServer, m_nSpawnCount) == 0x1D0);
static_assert(offsetof(CBaseServer, m_flTickInterval) == 0x1D4);
static_assert(offsetof(CBaseServer, m_flTimescale) == 0x1D8);
static_assert(offsetof(CBaseServer, m_Clients) == 0x1E0);
static_assert(offsetof(CBaseServer, m_bIsDedicated) == 0x33EE28);
static_assert(offsetof(CBaseServer, m_ServerQueryChallenges) == 0x33EE30);
static_assert(offsetof(CBaseServer, m_fCPUPercent) == 0x33EE50);
static_assert(offsetof(CBaseServer, m_nTeamJoinValues) == 0x33EE5C);
static_assert(offsetof(CBaseServer, m_bTeamHasNoActiveClient) == 0x33EEA8);
static_assert(offsetof(CBaseServer, m_bUnknown33EEBB) == 0x33EEBB);
static_assert(offsetof(CBaseServer, m_QueuedForDisconnect) == 0x33EEC0);
static_assert(sizeof(CBaseServer) == 0x33EEE0);

inline void(*CBaseServer__UpdateSplitScreenLinks)(CBaseServer*);
inline CBaseServer* g_pServer;
class CGameServer;

extern CThreadFastMutex g_svInstanceBaselineMutex;

const ConVar &GetIndexedConVar( const ConVar &cv, int nIndex );



#endif // BASESERVER_H
