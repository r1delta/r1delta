//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// CGameClient: represents a player client in a game server
//
//===========================================================================//

#ifndef SV_CLIENT_H
#define SV_CLIENT_H

#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "public/const.h"
#include "tier1/bitbuf.h"
#include "tier1/checksum_crc.h"
#include "tier1/utlvector.h"
#include "tier1/strtools.h"
#include "public/bitvec.h"
#include "public/engine/maxplayers.h"
#include "common/protocol.h"
#include "public/inetmsghandler.h"
#include "engine/baseclient.h"

struct HltvReplayStats_t
{
	enum FailEnum_t
	{
		FAILURE_ALREADY_IN_REPLAY,
		FAILURE_TOO_FREQUENT,
		FAILURE_NO_FRAME,
		FAILURE_NO_FRAME2,
		FAILURE_CANNOT_MATCH_DELAY,
		FAILURE_FRAME_NOT_READY,
		NUM_FAILURES
	};
	uint nClients;
	uint nStartRequests;
	uint nSuccessfulStarts;
	uint nStopRequests;
	uint nAbortStopRequests;
	uint nUserCancels;
	uint nFullReplays;
	uint nNetAbortReplays;
	uint nFailedReplays[NUM_FAILURES];
	HltvReplayStats_t()
	{
		Reset();
	}

	void Reset()
	{
		V_memset( this, 0, sizeof( *this ) );
		nClients = 1;
	}
	void operator += ( const HltvReplayStats_t &other )
	{
		this->nClients			+= other.nClients;
		this->nStartRequests	+= other.nStartRequests;
		this->nSuccessfulStarts	+= other.nSuccessfulStarts;
		this->nStopRequests		+= other.nStopRequests;
		this->nUserCancels		+= other.nUserCancels;
		this->nAbortStopRequests += other.nAbortStopRequests;
		this->nFullReplays		+= other.nFullReplays;
		this->nNetAbortReplays += other.nNetAbortReplays;
		for ( int i = 0; i < NUM_FAILURES; ++i )
			this->nFailedReplays[i] += other.nFailedReplays[i];
	}
	const char *AsString()const;
};

//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------
class	INetChannel;
class CServerClientFrame;
class	CFrameSnapshot;
class	CClientMsgHandler;
struct	edict_t;
struct	SoundInfo_t;
class	KeyValues;
class	CHLTVServer;
class	CReplayServer;
class	CPerClientLogoInfo;
class	CCommand;
class SVC_Sounds;
class	CHLTVClient;

//-----------------------------------------------------------------------------
// CGameClient: represents a player client in a game server
//-----------------------------------------------------------------------------
inline constexpr uint8 SV_CLIENT_DISCONNECT_REASON_ADMIN = 1;

struct CCheckTransmitInfo
{
	edict_t* m_pClientEnt;
	CBitVec<4096>* m_pTransmitEdict;
	// The engine passes these words through to the game DLL; their native
	// semantics are not established by the recovered setup/copy/getter paths.
	uint64 m_UnknownGameDllState[3];
};
static_assert(sizeof(CCheckTransmitInfo) == 0x28);
static_assert(offsetof(CCheckTransmitInfo, m_pTransmitEdict) == 8);

static_assert(CBaseClient::ICLIENT_SUBOBJECT_OFFSET == GAMECLIENT_ICLIENT_SUBOBJECT);
static_assert(sizeof(CBaseClient) == 0x2B928);

class CGameClient : public CBaseClient
{
	typedef CBaseClient BaseClass;

public:
	CGameClient() = delete;
	~CGameClient() override;
	CGameClient(const CGameClient&) = delete;
	CGameClient& operator=(const CGameClient&) = delete;
	bool GetServerData() override;
	int GetViewEntity() const override;
	bool IsReplayPlayback() const override;
	void PrepareForPlayer() override;

	// INetMsgHandler interface
	void ConnectionClosing( const char *reason, unsigned char flags ) override;
	void ConnectionCrashed(const char *reason);
	
	void PacketStart	(int incoming_sequence, int outgoing_acknowledged);
	void PacketEnd( void );
	
	void FileReceived( const char *fileName, unsigned int transferID, bool bIsReplayDemoFile = false );
	void FileRequested(const char *fileName, unsigned int transferID, bool bIsReplayDemoFile = false );
	void FileDenied( const char *fileName, unsigned int transferID, bool bIsReplayDemoFile = false );
	void FileSent( const char *fileName, unsigned int transferID, bool bIsReplayDemoFile = false );
	
	bool ProcessConnectionlessPacket( netpacket_t *packet );

	// IClient interface
	bool Connect(const char* name, int userId, void* identity, INetChannel* channel,
		bool fakePlayer, int challenge, CUtlVector<NET_SetConVar::cvar_t>* convars,
		char* rejectReason, int rejectReasonLength) override;
	void	Inactivate( void );
	void	Reconnect( void );
	void Disconnect(uint8 reason, const char* format, ...) override;
	bool	CheckConnect( void );
	
	void	SetRate( int nRate, bool bForce );
	void SetUpdateRate( int updateRate, bool force ) override;
	
	virtual	bool	IsHearingClient( int index ) const;

	void	Clear( void );

	bool SendNetMsg( INetMessage &msg, bool suppressReplay = false, bool forceReliable = false, bool voice = false ) override;
	bool	ExecuteStringCommand( const char *s );
	// IGameEventListener
	void	FireGameEvent( IGameEvent *event ) OVERRIDE;

public: // IClientMessageHandlers
	
	bool ProcessClientInfo(CLC_ClientInfo* pMessage) override;
	bool ProcessMove(CLC_Move* pMessage) override;
	bool ProcessVoiceData(CLC_VoiceData* pMessage) override;
	bool ProcessDurangoVoiceData(CLC_DurangoVoiceData* pMessage) override;
	bool ProcessRespondCvarValue(CLC_RespondCvarValue* pMessage) override;
	bool ProcessFileCRCCheck(CLC_FileCRCCheck* pMessage) override;
	bool ProcessCmdKeyValues(CLC_CmdKeyValues* pMessage) override;
	bool ProcessClientSayText(CLC_ClientSayText* pMessage) override;
	bool ProcessScreenshot(CLC_Screenshot* pMessage) override;
	
public:

	void	UpdateUserSettings( void );
	bool UpdateAcknowledgedFramecount(int tick, int stringTableTick) override;

	void	WriteGameSounds( bf_write &buf, int nMaxSounds );
	virtual bool	ProcessSignonStateMsg(int state, int spawncount);
	int SendSnapshot( CServerClientFrame *pFrame ) override;
	bool	ShouldSendMessages( void );
	void	SpawnPlayer( void );
	bool	SendSignonData( void );
	void	ActivatePlayer( void );
	
	void	SetupHltvFrame( int nServerTick );
	void	SetupPackInfo( CFrameSnapshot *pSnapshot );
	void	SetupPrevPackInfo();
	
	void	DownloadCustomizations();
	void	WriteViewAngleUpdate( void );
	CServerClientFrame *GetDeltaFrame( int nTick ) override;
	CServerClientFrame *GetSendFrame();
	void	SendSound( SoundInfo_t &sound, bool isReliable );
	void	GetReplayData( int& ticks, int& entity);
	bool	IgnoreTempEntity( CEventInfo *event );
	const CCheckTransmitInfo* GetPrevPackInfo();

private:
	bool	IsEngineClientCommand( const CCommand &args ) const;
	int FillSoundsMessage( SVC_Sounds &msg, int nMaxSounds );
			
public:

	static CGameClient* FromIClient(IClient* pClient)
	{
		return static_cast<CGameClient*>(CBaseClient::FromIClient(pClient));
	}
	uint64 GetPlatformUserId() const { return m_platformUserId; }
	uint64 GetParentPlatformUserId() const { return m_parentPlatformUserId; }
	void SetParentPlatformUserId(uint64 nId) { m_parentPlatformUserId = nId; }
	bool IsSplitScreenPending() const { return m_bSplitScreenPending; }
	bool GetVoiceLoopback() const { return m_bVoiceLoopback; }
	void SetVoiceStreams(uint32 nMask) { m_VoiceStreams.SetDWord(0, nMask); }
	int GetTeamNumber() const { return m_nTeamNumber; }

	void LinkSplitScreenClients();
	static bool ExecuteStringCommand(IClient* pClient, const char* pszCommand);
	int64 ReadPlatformUserId();
	static bool IsHearingClient(IClient* pClient, int nSlot);
	static void Inactivate(IClient* pClient);
	static void Clear(IClient* pClient);
	static bool ProcessVoiceData(IClientMessageHandler* pHandler, CLC_VoiceData* pMsg);
	static bool ProcessDurangoVoiceData(IClientMessageHandler* pHandler, CLC_DurangoVoiceData* pMsg);
	static bool SendSignonData(CGameClient* pClient);

	bool m_bVoiceLoopback;                    // if true, client wants own voice loopback
	CBitVec<32> m_VoiceStreams;                // Which other clients does this guy's voice stream go to?
	int m_LastMovementTick;                   // for move commands
	float m_LastCommandTime;                  // 0x2B934
	int m_nSoundSequence;                     // increases with each reliable sound
	int m_viewEntityIndex;                    // 0x2B93C
	CServerClientFrame* m_pCurrentFrame;       // last added frame
	CCheckTransmitInfo m_PackInfo;             // 0x2B948
	CCheckTransmitInfo m_PrevPackInfo;         // Used to speed up CheckTransmit.
	CBitVec<4096> m_PrevTransmitEdict;          // 0x2B998
};

static_assert(offsetof(CGameClient, m_bVoiceLoopback) == 0x2B928);
static_assert(offsetof(CGameClient, m_VoiceStreams) == 0x2B92C);
static_assert(offsetof(CGameClient, m_LastMovementTick) == 0x2B930);
static_assert(offsetof(CGameClient, m_LastCommandTime) == 0x2B934);
static_assert(offsetof(CGameClient, m_nSoundSequence) == 0x2B938);
static_assert(offsetof(CGameClient, m_viewEntityIndex) == 0x2B93C);
static_assert(offsetof(CGameClient, m_pCurrentFrame) == 0x2B940);
static_assert(offsetof(CGameClient, m_PackInfo) == 0x2B948);
static_assert(offsetof(CGameClient, m_PrevPackInfo) == 0x2B970);
static_assert(offsetof(CGameClient, m_PrevTransmitEdict) == 0x2B998);
static_assert(sizeof(CGameClient) == 0x2BB98);



// The client that ran the command being executed (the engine's host_client),
// null when no client is current.
IClient* SV_GetHostClient();

// Who issued the command being executed: "Console" for a command from a
// command buffer, otherwise the name of the host client. Same rule as the
// engine's ban and kick commands.
const char* SV_GetCommandIssuerName();


inline uint8** g_ppSvHostClient;   // host_client: CGameClient* (full object).
inline int* g_pnSvCmdSource;         // cmd_source of the command being executed.
inline int64(*CGameClient__ReadPlatformUserId)(CGameClient*);
inline bool(*CGameClient__ExecuteStringCommand)(IClient*, const char*);
inline void(*CGameClient__LinkSplitScreenClients)(CGameClient*);
inline const char* const* g_ppszEngineClientCommands;
inline bool(*CGameClient__IsHearingClient)(IClient* pClient, int nSlot);
inline void(*CGameClient__Inactivate)(IClient* pClient);
inline void(*CGameClient__Clear)(IClient* pClient);
inline bool(*CGameClient__ProcessVoiceData)(IClientMessageHandler* pHandler, CLC_VoiceData* pMsg);
inline bool(*CGameClient__ProcessDurangoVoiceData)(IClientMessageHandler* pHandler, CLC_DurangoVoiceData* pMsg);


///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////
#endif // SV_CLIENT_H
