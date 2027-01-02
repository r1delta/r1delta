//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef BASECLIENT_H
#define BASECLIENT_H
#ifdef _WIN32
#pragma once
#endif

#include <const.h>
#include "tier1/checksum_crc.h"
#include <iclient.h>
#include "common/protocol.h"
#include <iservernetworkable.h>
#include "tier1/keyvalues.h"
#include <bitvec.h>
#include <igameevents.h>
#include "common/userid.h"
#include "tier1/bitbuf.h"
#include "common/netmessages.h"
#include "engine/client/clientframe.h"
#include "engine/net_datablock.h"

class CBaseServer;
class CSteamID;
typedef struct player_info_s player_info_t;
class CFrameSnapshot;
class CEventInfo;
class CCommand;
struct NetMessageCvar_t;
class CHLTVServer;

struct Spike_t
{
public:
	Spike_t() : 
		m_nBits( 0 )
	{
		m_szDesc[ 0 ] = 0;
	}
	char	m_szDesc[ 64 ];
	int		m_nBits;
};

class CNetworkStatTrace
{
public:
	CNetworkStatTrace() : 
		m_nMinWarningBytes( 0 ), m_nStartBit( 0 ), m_nCurBit( 0 )
	{
	}
	int						m_nMinWarningBytes;
	int						m_nStartBit;
	int						m_nCurBit;
	CUtlVector< Spike_t >	m_Records;
};


struct ClientSteamID_t
{
	uint32 m_nAccountID;
	uint32 m_nAccountInstance : 20;
	uint32 m_nAccountType : 4;
	uint32 m_nUniverse : 8;
};
static_assert(sizeof(ClientSteamID_t) == 8);
static_assert(alignof(ClientSteamID_t) == 4);
class CBaseClient : public IGameEventListener2, public IClient,
	public IClientMessageHandler, public CServerClientFrameManager
{
	typedef struct CustomFile_s
	{
		CRC32_t			crc;	//file CRC
		unsigned int	reqID;	// download request ID
	} CustomFile_t;

public:
	static constexpr ptrdiff_t ICLIENT_SUBOBJECT_OFFSET = 8;
	static constexpr size_t NAME_CAPACITY = 256;
	static constexpr ptrdiff_t MESSAGE_HANDLER_SUBOBJECT_OFFSET = 0x10;
	static constexpr size_t ENTITY_CAPACITY = 4096;
	static constexpr size_t SNAPSHOT_BUFFER_BYTES = 160000;

	virtual ~CBaseClient();
	void FireGameEvent(IGameEvent* pEvent) override;
	int GetEventDebugID() override;
	virtual bool GetServerData() = 0;
	virtual void WriteGameSounds(bf_write& buffer, int nMaxSounds);
	virtual bool IsInChangeLevel() const;
	virtual int GetViewEntity() const;
	virtual bool IsReplayPlayback() const;
	virtual bool UpdateAcknowledgedFramecount(int nTick, int nStringTableTick);
	virtual bool ShouldSendMessages();
	virtual void UpdateSendState(int nBytesSent);
	virtual bool FillUserInfo(player_info_t& info);
	virtual void UpdateUserSettings();
	virtual CServerClientFrame* GetDeltaFrame(int nTick);
	virtual int SendSnapshot(CServerClientFrame* pFrame);
	virtual bool SendServerInfo();
	virtual bool SendSignonData();
	virtual void SpawnPlayer();
	virtual void PrepareForPlayer();
	virtual void ActivatePlayer();
	virtual void SetName(const char* pszName);
	virtual void SetUserCVar(const char* pszName, const char* pszValue);
	virtual void FreeBaselines();
	virtual bool IgnoreTempEntity(CEventInfo* pEvent);
	virtual bool ProcessSignonStateMsg(int nSignonState, int nSpawnCount);
	virtual void PerformDisconnection(const char* pszReason, uint8 nFlags);

	void ConnectionStart(INetChannel* pChannel) override;
	void ConnectionClosing(const char* pszReason, unsigned char nFlags) override = 0;
	void ConnectionCrashed(const char* pszReason) override = 0;
	void PacketStart(int nIncomingSequence, int nOutgoingAcknowledged) override = 0;
	void PacketEnd() override = 0;
	void FileRequested(const char* pszName, unsigned int nTransferID, bool bReplayFile) override = 0;
	void FileReceived(const char* pszName, unsigned int nTransferID, bool bReplayFile) override = 0;
	void FileDenied(const char* pszName, unsigned int nTransferID, bool bReplayFile) override = 0;
	void FileSent(const char* pszName, unsigned int nTransferID, bool bReplayFile) override = 0;
	bool Connect(const char* pszName, int nUserID, void* pIdentity, INetChannel* pChannel,
		bool bFakePlayer, int nChallenge, CUtlVector<NET_SetConVar::cvar_t>* pConVars,
		char* pszRejectReason, int nRejectReasonLength) override;
	void Inactivate() override;
	void Reconnect() override;
	void Disconnect(uint8 nReason, const char* pszFormat, ...) override;
	int GetPlayerSlot() const override;
	int GetUserID() const override;
	const USERID_t GetNetworkID() const override;
	const char* GetClientName() const override;
	INetChannel* GetNetChannel() override;
	IServer* GetServer() override;
	const char* GetUserSetting(const char* pszName) const override;
	const char* GetNetworkIDString() const override;
	void SetRate(int nRate, bool bForce) override;
	int GetRate() const override;
	void SetUpdateRate(int nUpdateRate, bool bForce) override;
	void Clear() override;
	int GetMaxAckTickCount() const override;
	bool ExecuteStringCommand(const char* pszCommand) override;
	bool SendNetMsg(INetMessage& message, bool bSuppressReplay = false,
		bool bForceReliable = false, bool bVoice = false) override = 0;
	void ClientPrintf(const char* pszFormat, ...) override;
	bool IsConnected() const override;
	bool IsSpawned() const override;
	bool IsActive() const override;
	bool IsFakeClient() const override;
	bool IsHLTV() const override;
	bool IsReplay() const override;
	bool IsHearingClient(int nSlot) const override;
	void SetMaxRoutablePayloadSize(int nBytes) override;
	bool IsSplitScreenUser() const override;
	bool CheckConnect() override;
	bool IsLowViolenceClient() const override;
	IClient* GetSplitScreenOwner() override;
	int GetNumPlayers() override;
	bool IsHumanPlayer() const override;
	float GetSkillFirstParameter() const override;
	float GetSkill() const override;
	void SetSkill(float flFirstParameter, float flSkill, int nParameter) override;
	int GetClientPlatform() const override;

	bool ProcessStringCmd(NET_StringCmd* pMessage) override;
	bool ProcessSetConVar(NET_SetConVar* pMessage) override;
	bool ProcessSignonState(NET_SignonState* pMessage) override;
	bool ProcessSplitScreenUser(NET_SplitScreenUser* pMessage) override;
	bool ProcessClientInfo(CLC_ClientInfo* pMessage) override;
	bool ProcessMove(CLC_Move* pMessage) override = 0;
	bool ProcessVoiceData(CLC_VoiceData* pMessage) override = 0;
	bool ProcessDurangoVoiceData(CLC_DurangoVoiceData* pMessage) override = 0;
	bool ProcessBaselineAck(CLC_BaselineAck* pMessage) override;
	bool ProcessListenEvents(CLC_ListenEvents* pMessage) override;
	bool ProcessRespondCvarValue(CLC_RespondCvarValue* pMessage) override = 0;
	bool ProcessSplitPlayerConnect(CLC_SplitPlayerConnect* pMessage) override;
	bool ProcessFileCRCCheck(CLC_FileCRCCheck* pMessage) override = 0;
	bool ProcessLoadingProgress(CLC_LoadingProgress* pMessage) override;
	bool ProcessCmdKeyValues(CLC_CmdKeyValues* pMessage) override;
	bool ProcessClientTick(CLC_ClientTick* pMessage) override;
	bool ProcessClientSayText(CLC_ClientSayText* pMessage) override = 0;
	bool ProcessScreenshot(CLC_Screenshot* pMessage) override;
	bool ProcessSaveReplay(CLC_SaveReplay* pMessage) override;

	CHLTVServer		*GetHltvServer();
	CHLTVServer		*GetAnyConnectedHltvServer();
	uint64			GetClientXuid() const;
	const char		*GetFriendsName() const { return m_FriendsName; }
	void			UpdateName( const char *pszDefault );
	void			ForceFullUpdate( void ) { UpdateAcknowledgedFramecount(-1, -1); }
	
	void			SetSteamID( const CSteamID &steamID );

	SIGNONSTATE		GetSignonState() const { return m_nSignonState; }
	void			SetSignonState( int nState );

	bool			IsTracing() const;
	void			SetTraceThreshold( int nThreshold );
	void			TraceNetworkData( bf_write &msg, PRINTF_FORMAT_STRING char const *fmt, ... ) FMTFUNCTION( 3, 4 );
	void			TraceNetworkMsg( int nBits, PRINTF_FORMAT_STRING char const *fmt, ... ) FMTFUNCTION( 3, 4 );

	bool			IsFullyAuthenticated( void ) { return m_bFullyAuthenticated; }
	void			SetFullyAuthenticated( void ) { m_bFullyAuthenticated = true; }

	void			SplitScreenDisconnect( const CCommand &args );

	void			DisconnectSplitScreenUser( CBaseClient *pSplitClient );

	bool			IsSplitScreenPartner( const CBaseClient *pOther ) const;
	void			OverrideSignonStateTransparent( int nState ){ m_nSignonState = static_cast<SIGNONSTATE>(nState); }

private:	
	void			OnRequestFullUpdate( char const *pchReason );
	int				GetAvailableSplitScreenSlot() const;
	void			SendFullConnectEvent();

public:

	bool IsFakePlayer() const { return m_bFakePlayer; }
	bool IsSplitScreenLinkExcluded() const { return m_bSplitScreenLinkExcluded; }
	IClient* GetIClient() { return this; }
	static CBaseClient* FromIClient(IClient* pClient)
	{
		return static_cast<CBaseClient*>(pClient);
	}
	static IClient* ClientFromMessageHandler(IClientMessageHandler* pHandler)
	{
		return static_cast<CBaseClient*>(pHandler);
	}

	CBaseClient() = delete;
	CBaseClient(const CBaseClient&) = delete;
	CBaseClient& operator=(const CBaseClient&) = delete;

	static bool Connect(IClient* pClient, const char* pszName, int nUserID, void* pUnknown, INetChannel* pNetChannel,
		bool bFakePlayer, int nUnknown, CUtlVector<NET_SetConVar::cvar_t>* pConVars, char* pszRejectReason, int nRejectReasonLength);
	static const char* GetNetworkIDString(IClient* pClient);
	static void Clear(IClient* pClient);
	static void SetName(CBaseClient* pClient, const char* pszName);
	static int SendSnapshot(CBaseClient* pClient, CServerClientFrame* pFrame);

	int m_nEventDebugID;
	edict_t* m_pEdict;
	bool m_bSplitScreenUser;
	bool m_bSplitAllowFastDisconnect;
	int m_nSplitScreenPlayerSlot;
	CBaseClient* m_SplitScreenUsers[1];
	CBaseClient* m_pAttachedTo; // If this is a split screen user, this is the "master"
	bool m_bSplitPlayerDisconnecting;
	int m_nClientSlot;
	int m_nEntityIndex;
	uint64 m_ConnectionIdentity;
	int m_UserID; // identifying number on server
	char m_Name[NAME_CAPACITY]; // for printing to other people
	char m_NameBeforeCollisionCheck[NAME_CAPACITY];
	uint8 m_UnknownIdentityState[66];
	int m_nMatchAge;
	bool m_bMatchGoodReputation;
	uint32 m_UnknownMatchState[6];
	int m_nTeamNumber;
	ClientSteamID_t m_SteamID; // This is valid when the client is authenticated
	uint32 m_UnknownFriendState;
	char m_FriendsName[NAME_CAPACITY];
	KeyValues* m_ConVars; // stores all client side convars
	bool m_bConVarsChanged; // true if convars updated and not changes process yet
	bool m_bSendServerInfo; // true if we need to send server info packet to start connect
	bool m_bSendSignonData;
	bool m_UnknownConVarFlag;
	uint32 m_UnknownConVarState;
	CBaseServer* m_Server; // pointer to server object
	bool m_bIsHLTV; // if this a HLTV proxy ?
	float m_flReplayDelay;
	void* m_pHltvSlaveServer;
	bool m_bIsReplay; // if this is a Replay proxy ?
	uint8 m_UnknownReplayFlags[6];
	bool m_bSplitScreenLinkExcluded;
	uint32 m_nSendtableCRC;
	uint32 m_nFriendsID; // client's friends' ID
	CustomFile_t m_nCustomFiles[4];
	int m_nFilesDownloaded; // counter of how many files we downloaded from this client
	uint32 m_UnknownDownloadState;
	CNetChan* m_NetChannel; // The client's net connection.
	uint32 m_UnknownChannelState[2];
	SIGNONSTATE m_nSignonState; // connection state
	bool m_bFullStateAchieved;
	uint32 m_UnknownSignonState;
	int m_nDeltaTick; // -1 = no compression.  This is where the server is creating the
	int m_nStringTableAckTick; // Highest tick acked for string tables (usually m_nDeltaTick, except when it's -1)
	int m_nLastStringTableAckTick;
	int m_nSignonTick; // tick the client got his signon data
	CFrameSnapshot* m_pLastSnapshot; // last send snapshot
	int m_nLoadingProgress; // 0..100 progress, only valid during loading
	CFrameSnapshot* m_pBaseline; // current entity baselines as a snapshot
	int m_nBaselineFrameTick;
	int m_nBaselineUpdateTick; // last tick we send client a update baseline signal or -1
	CBitVec<ENTITY_CAPACITY> m_BaselinesSent; // baselines sent with last update
	int32 m_EntitySerialNumbers[ENTITY_CAPACITY];
	int m_nBaselineUsed; // 0/1 toggling flag, singaling client what baseline to use
	char m_MatchDataCenter[64];
	// This is used when we send out a nodelta packet to put the client in a state where we wait 
	// until we get an ack from them on this packet.
	// This is for 3 reasons:
	// 1. A client requesting a nodelta packet means they're screwed so no point in deluging them with data.
	//    Better to send the uncompressed data at a slow rate until we hear back from them (if at all).
	// 2. Since the nodelta packet deletes all client entities, we can't ever delta from a packet previous to it.
	// 3. It can eat up a lot of CPU on the server to keep building nodelta packets while waiting for
	//    a client to get back on its feet.
	int m_nForceWaitForTick;
	bool m_bFakePlayer; // JAC: This client is a fake player controlled by the game DLL
	bool m_bReceivedPacket; // true, if client received a packet after the last send packet
	bool m_bLowViolence; // true if client is in low-violence mode (L4D server needs to know)
	bool m_bFullyAuthenticated;
	int m_nNextMessageTick;
	float m_fNextMessageTime;
	int m_nSnapshotIntervalTicks;
	float m_flSkillFirstParameter;
	float m_flSkill;
	int m_nSkillIntegerParameter;
	int m_nInitialTeam;
	uint32 m_UnknownSkillState[2];
	float m_flUnknownSkillTime;
	uint32 m_UnknownSkillRequestState;
	int m_nClientPlatform;
	uint8 m_SnapshotBuffer[SNAPSHOT_BUFFER_BYTES];
	uint32 m_UnknownSnapshotState;
	int m_nDlcMask;
	uint32 m_UnknownSnapshotTail[15];
	CNetworkStatTrace m_Trace;
	bool m_bSplitScreenPending;
	uint64 m_platformUserId;
	uint64 m_parentPlatformUserId;
	uint32 m_nPlaylistHash;
	ServerDataBlockSender m_DataBlockSender;
};

static_assert(offsetof(CBaseClient, m_nEventDebugID) == 0x58);
static_assert(offsetof(CBaseClient, m_pEdict) == 0x60);
static_assert(offsetof(CBaseClient, m_bSplitScreenUser) == 0x68);
static_assert(offsetof(CBaseClient, m_pAttachedTo) == 0x78);
static_assert(offsetof(CBaseClient, m_nClientSlot) == 0x84);
static_assert(offsetof(CBaseClient, m_UserID) == 0x98);
static_assert(offsetof(CBaseClient, m_Name) == 0x9C);
static_assert(offsetof(CBaseClient, m_NameBeforeCollisionCheck) == 0x19C);
static_assert(offsetof(CBaseClient, m_nTeamNumber) == 0x300);
static_assert(offsetof(CBaseClient, m_SteamID) == 0x304);
static_assert(offsetof(CBaseClient, m_ConVars) == 0x410);
static_assert(offsetof(CBaseClient, m_Server) == 0x420);
static_assert(offsetof(CBaseClient, m_bSplitScreenLinkExcluded) == 0x43F);
static_assert(offsetof(CBaseClient, m_NetChannel) == 0x470);
static_assert(offsetof(CBaseClient, m_nSignonState) == 0x480);
static_assert(offsetof(CBaseClient, m_nDeltaTick) == 0x48C);
static_assert(offsetof(CBaseClient, m_pLastSnapshot) == 0x4A0);
static_assert(offsetof(CBaseClient, m_pBaseline) == 0x4B0);
static_assert(offsetof(CBaseClient, m_BaselinesSent) == 0x4C0);
static_assert(offsetof(CBaseClient, m_EntitySerialNumbers) == 0x6C0);
static_assert(offsetof(CBaseClient, m_nBaselineUsed) == 0x46C0);
static_assert(offsetof(CBaseClient, m_nForceWaitForTick) == 0x4704);
static_assert(offsetof(CBaseClient, m_bFakePlayer) == 0x4708);
static_assert(offsetof(CBaseClient, m_nNextMessageTick) == 0x470C);
static_assert(offsetof(CBaseClient, m_flSkill) == 0x471C);
static_assert(offsetof(CBaseClient, m_SnapshotBuffer) == 0x473C);
static_assert(offsetof(CBaseClient, m_Trace) == 0x2B880);
static_assert(offsetof(CBaseClient, m_bSplitScreenPending) == 0x2B8B0);
static_assert(offsetof(CBaseClient, m_platformUserId) == 0x2B8B8);
static_assert(offsetof(CBaseClient, m_parentPlatformUserId) == 0x2B8C0);
static_assert(offsetof(CBaseClient, m_DataBlockSender) == 0x2B8D0);
static_assert(sizeof(CBaseClient) == 0x2B928);

inline bool(*CBaseClient__Connect)(IClient*, const char*, int, void*, INetChannel*, bool, int,
	CUtlVector<NET_SetConVar::cvar_t>*, char*, int);
inline void(*CBaseClient__SetName)(CBaseClient*, const char*);
inline const char*(*CBaseClient__GetNetworkIDString)(IClient*);
inline void(*CBaseClient__Clear)(IClient*);
inline int(*v_CBaseClient__SendSnapshot)(CBaseClient*, CServerClientFrame*);
inline const int32* g_pSnapshotBufferBytes;



#endif // BASECLIENT_H
