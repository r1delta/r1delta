//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef NETMESSAGES_H
#define NETMESSAGES_H

#ifdef _WIN32
#pragma once
#pragma warning(disable : 4100)	// unreferenced formal parameter
#endif

#include "tier0/platform.h"
#include <inetmessage.h>
#include "tier1/checksum_crc.h"
#include "tier1/checksum_md5.h"
#include <const.h>
#include "tier1/utlvector.h"
#include "qlimits.h"
#include "mathlib/vector.h"
#include <soundflags.h>
#include "tier1/bitbuf.h"
#include <inetchannel.h>
#include "protocol.h"
#include <inetmsghandler.h>
#include <igameevents.h>
#include <bitvec.h>
#include <engine/iserverplugin.h>
#include <Color.h>

class CNetChan;
class SendTable;
class KeyValue;
class KeyValues;
class INetMessageHandler;
class IServerMessageHandler;
class IClientMessageHandler;

#define DECLARE_BASE_MESSAGE( msgtype ) \
	public: \
		bool ReadFromBuffer( bf_read *buffer ) override; \
		bool WriteToBuffer( bf_write *buffer ) override; \
		const char *ToString() const override; \
		int GetType() const override; \
		const char *GetName() const override; \
		size_t GetSize() const override;

#define DECLARE_NET_MESSAGE( name ) \
	DECLARE_BASE_MESSAGE( net_##name ); \
	INetMessageHandler *m_pMessageHandler; \
	~NET_##name() override; \
	bool Process() override;

#define DECLARE_SVC_MESSAGE( name ) \
	DECLARE_BASE_MESSAGE( svc_##name ); \
	IServerMessageHandler *m_pMessageHandler; \
	~SVC_##name() override; \
	bool Process() override;

#define DECLARE_CLC_MESSAGE( name ) \
	DECLARE_BASE_MESSAGE( clc_##name ); \
	IClientMessageHandler *m_pMessageHandler; \
	~CLC_##name() override; \
	bool Process() override;

class CNetMessage : public INetMessage
{
public:
	CNetMessage() : m_bReplayRecorded(true), m_bReliable(true), m_NetChannel(nullptr) {}

	virtual ~CNetMessage();
	CNetMessage(const CNetMessage&) = delete;
	CNetMessage& operator=(const CNetMessage&) = delete;
	bool IsReplayRecorded() const override;
	int GetHeaderBits() const;

	virtual int		GetGroup() const { return INetChannelInfo::GENERIC; }
	CNetChan		*GetNetChannel() const { return m_NetChannel; }
		
	virtual void	SetReliable( bool state) {m_bReliable = state;};
	virtual bool	IsReliable() const { return m_bReliable; };
	virtual void    SetNetChannel(CNetChan * netchan) { m_NetChannel = netchan; }
	virtual bool	Process();

public:
	bool				m_bReplayRecorded;
	bool				m_bReliable;	// true if message should be send reliable
	CNetChan			*m_NetChannel;	// netchannel this message is from/for
};


///////////////////////////////////////////////////////////////////////////////////////
// bidirectional net messages:
///////////////////////////////////////////////////////////////////////////////////////


class NET_SetConVar : public CNetMessage
{
	DECLARE_NET_MESSAGE( SetConVar );

	int	GetGroup() const { return INetChannelInfo::STRINGCMD; }

	NET_SetConVar() {}
	NET_SetConVar( const char * name, const char * value );

public:	
	static bool ReadFromBuffer(NET_SetConVar *pMessage, bf_read *pBuffer);
	static bool WriteToBuffer(NET_SetConVar *pMessage, bf_write *pBuffer);
	
	typedef struct cvar_s
	{
		char	name[MAX_OSPATH];
		char	value[MAX_OSPATH];
	} cvar_t;

	CUtlVector<cvar_t> m_ConVars;
};

// This recovered instantiation retains the engine's allocator and growth.
template<>
int CUtlVector<NET_SetConVar::cvar_t>::AddToTail(const NET_SetConVar::cvar_t& src);

inline NET_SetConVar::NET_SetConVar( const char * name, const char * value)
{
	cvar_t localCvar;
	Q_strncpy( localCvar.name, name, MAX_OSPATH );
	Q_strncpy( localCvar.value, value, MAX_OSPATH );
	m_ConVars.AddToTail( localCvar );
}

class NET_StringCmd : public CNetMessage
{
	DECLARE_NET_MESSAGE( StringCmd );

	int	GetGroup() const { return INetChannelInfo::STRINGCMD; }

	NET_StringCmd() : NET_StringCmd(nullptr) {}
	NET_StringCmd(const char *cmd) : m_pMessageHandler(nullptr), m_szCommand(cmd) {}

public:	
	const char	*m_szCommand;	// execute this command
private:
	char m_szCommandBuffer[1024];
	friend struct NET_StringCmdLayoutCheck;
};

class NET_Tick : public CNetMessage
{
	DECLARE_NET_MESSAGE( Tick );

	NET_Tick() 
	{ 
		m_bReliable = false; 
		m_flHostFrameTime				= 0;
		m_flHostFrameTimeStdDeviation	= 0;
	};

	NET_Tick( int tick, float hostFrametime, float hostFrametime_stddeviation ) 
	{ 
		m_bReliable = false; 
		m_nTick = tick; 
		m_flHostFrameTime			= hostFrametime;
		m_flHostFrameTimeStdDeviation	= hostFrametime_stddeviation;
	};
	
public:
	int			m_nTick; 
	float		m_flHostFrameTime;
	float		m_flHostFrameTimeStdDeviation;
};

class NET_SignonState : public CNetMessage
{
	DECLARE_NET_MESSAGE( SignonState );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

	NET_SignonState() {};
	NET_SignonState( int state, int spawncount ) { m_nSignonState = state; m_nSpawnCount = spawncount; };

public:
	static bool ReadFromBuffer(NET_SignonState *pMessage, bf_read *pBuffer);
	static bool Process(NET_SignonState *pMessage);

public:
	int			m_nSignonState;			// See SIGNONSTATE_ defines
	int			m_nSpawnCount;			// server spawn count (session number)
};


///////////////////////////////////////////////////////////////////////////////////////
// Client messages:
///////////////////////////////////////////////////////////////////////////////////////

class CLC_ClientInfo : public CNetMessage
{
	DECLARE_CLC_MESSAGE( ClientInfo );

public:
	CRC32_t			m_nSendTableCRC;
	int				m_nServerCount;
	bool			m_bIsHLTV;
#if defined( REPLAY_ENABLED )
	bool			m_bIsReplay;
#endif
	uint32			m_nFriendsID;
	char			m_FriendsName[MAX_PLAYER_NAME_LENGTH];
	CRC32_t			m_nCustomFiles[MAX_CUSTOM_FILES];
};



class CLC_Move : public CNetMessage
{
	DECLARE_CLC_MESSAGE( Move );
	static bool ReadFromBuffer(CLC_Move *pMessage, bf_read *pBuffer);
	static bool WriteToBuffer(CLC_Move *pMessage, bf_write *pBuffer);
	int GetNewCommands() const { return m_nNewCommands; }
	int GetBackupCommands() const { return m_nBackupCommands; }
	int GetLength() const { return m_nLength; }

	int	GetGroup() const { return INetChannelInfo::MOVE; }

	CLC_Move() { m_bReliable = false; }

public:
	int				m_nBackupCommands;
	int				m_nNewCommands;
	int				m_nLength;
	bf_read			m_DataIn;
	bf_write		m_DataOut;
};

class CLC_VoiceData : public CNetMessage
{
	DECLARE_CLC_MESSAGE( VoiceData );

	int	GetGroup() const { return INetChannelInfo::VOICE; }

	CLC_VoiceData() { m_bReliable = false; };

public:
	int				m_nLength;
	bf_read			m_DataIn;
	bf_write		m_DataOut;
	uint64			m_xuid;
};

class CLC_BaselineAck : public CNetMessage
{
	DECLARE_CLC_MESSAGE( BaselineAck );

	CLC_BaselineAck() {};
	CLC_BaselineAck(int tick, int baseline ) { m_nBaselineTick = tick; m_nBaselineNr = baseline; }

	int	GetGroup() const { return INetChannelInfo::ENTITIES; }

public:
	int		m_nBaselineTick;	// sequence number of baseline
	int		m_nBaselineNr;		// 0 or 1 		
};

class CLC_ListenEvents : public CNetMessage
{
	DECLARE_CLC_MESSAGE( ListenEvents );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

public:
	CBitVec<MAX_EVENT_NUMBER> m_EventArray;
};

#if defined( REPLAY_ENABLED )
class CLC_SaveReplay : public CNetMessage
{
	DECLARE_CLC_MESSAGE( SaveReplay );

	CLC_SaveReplay() {}

	int		m_nStartSendByte;
	char	m_szFilename[ MAX_OSPATH ];
	float	m_flPostDeathRecordTime;
};
#endif

class CLC_RespondCvarValue : public CNetMessage
{
public:
	DECLARE_CLC_MESSAGE( RespondCvarValue );

	QueryCvarCookie_t		m_iCookie;
	
	const char				*m_szCvarName;
	const char				*m_szCvarValue;	// The sender sets this, and it automatically points it at m_szCvarNameBuffer when receiving.

	EQueryCvarValueStatus	m_eStatusCode;

private:
	char		m_szCvarNameBuffer[256];
	char		m_szCvarValueBuffer[256];
};

class CLC_FileCRCCheck : public CNetMessage
{
public:
	DECLARE_CLC_MESSAGE( FileCRCCheck );
	char		m_szPathID[MAX_PATH];
	char		m_szFilename[MAX_PATH];
	MD5Value_t	m_MD5;
	CRC32_t		m_CRCIOs;
	int			m_eFileHashType;
	int			m_cbFileLen;
	int			m_nPackFileNumber;
	int			m_PackFileID;
	int			m_nFileFraction;
};

class CLC_FileMD5Check : public CNetMessage
{
public:
	DECLARE_CLC_MESSAGE( FileMD5Check );

	char		m_szPathID[MAX_PATH];
	char		m_szFilename[MAX_PATH];
	MD5Value_t	m_MD5;
};

class Base_CmdKeyValues : public CNetMessage
{
protected:
	explicit Base_CmdKeyValues( KeyValues *pKeyValues = NULL ); // takes ownership
	~Base_CmdKeyValues();

public:
	KeyValues * GetKeyValues() const { return m_pKeyValues; }

public:
	bool ReadFromBuffer( bf_read *buffer ) override;
	bool WriteToBuffer( bf_write *buffer ) override;
	static bool ReadFromBuffer(Base_CmdKeyValues *pMessage, bf_read *pBuffer);
	const char * ToString() const;

public:
	KeyValues *m_pKeyValues;
};

class CLC_CmdKeyValues : public Base_CmdKeyValues
{
public:
	DECLARE_CLC_MESSAGE( CmdKeyValues );
	static bool Process(CLC_CmdKeyValues *pMessage);

public:
	explicit CLC_CmdKeyValues( KeyValues *pKeyValues = NULL );	// takes ownership
};

class SVC_CmdKeyValues : public Base_CmdKeyValues
{
public:
	DECLARE_SVC_MESSAGE( CmdKeyValues );

public:
	explicit SVC_CmdKeyValues( KeyValues *pKeyValues = NULL );	// takes ownership
};

///////////////////////////////////////////////////////////////////////////////////////
// server messages:
///////////////////////////////////////////////////////////////////////////////////////



class SVC_Print : public CNetMessage
{
	DECLARE_SVC_MESSAGE( Print );

	SVC_Print() { m_bReliable = false; m_szText = NULL; };

	SVC_Print(const char * text) { m_bReliable = false; m_szText = text; };

public:	
	const char	*m_szText;	// show this text
	
private:
	char		m_szTextBuffer[2048];	// buffer for received messages
};

class SVC_ServerInfo : public CNetMessage
{
	DECLARE_SVC_MESSAGE( ServerInfo );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

public:	// member vars are public for faster handling
	int			m_nProtocol;	// protocol version
	int			m_nServerCount;	// number of changelevels since server start
	bool		m_bIsDedicated;  // dedicated server ?	
	bool		m_bIsHLTV;		// HLTV server ?
	bool		m_bIsReplay;	// Replay server ?
	char		m_cOS;			// L = linux, W = Win32
	CRC32_t		m_nMapCRC;		// server map CRC
	CRC32_t		m_nClientCRC;	// expected client DLL CRC
	CRC32_t		m_nStringTableCRC;
	int			m_nMaxClients;	// max number of clients on server
	int			m_nMaxClasses;	// max number of server classes
	int			m_nPlayerSlot;	// our client slot number
	float		m_fTickInterval;// server tick interval
	const char	*m_szGameDir;	// game directory eg "tf2"
	const char	*m_szMapName;	// name of current map 
	const char	*m_szGameType;	// mp_gamemode
	const char	*m_szSkyName;	// name of current skybox 
	const char	*m_szHostName;	// server name

private:
	char		m_szGameDirBuffer[MAX_OSPATH];// game directory eg "tf2"
	char		m_szMapNameBuffer[MAX_OSPATH];// name of current map 
	char		m_szGameTypeBuffer[MAX_OSPATH];
	char		m_szSkyNameBuffer[MAX_OSPATH];// name of current skybox 
	char		m_szHostNameBuffer[MAX_OSPATH];// name of current skybox 
};
static_assert(offsetof(SVC_ServerInfo, m_nProtocol) == 0x20);
static_assert(offsetof(SVC_ServerInfo, m_nMapCRC) == 0x2C);
static_assert(offsetof(SVC_ServerInfo, m_nMaxClients) == 0x38);
static_assert(offsetof(SVC_ServerInfo, m_fTickInterval) == 0x44);
static_assert(offsetof(SVC_ServerInfo, m_szGameDir) == 0x48);
static_assert(offsetof(SVC_ServerInfo, m_szMapName) == 0x50);
static_assert(offsetof(SVC_ServerInfo, m_szGameType) == 0x58);
static_assert(offsetof(SVC_ServerInfo, m_szSkyName) == 0x60);
static_assert(offsetof(SVC_ServerInfo, m_szHostName) == 0x68);

class SVC_SendTable : public CNetMessage
{
	DECLARE_SVC_MESSAGE( SendTable );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }
		
public:
	bool			m_bNeedsDecoder;
	int				m_nLength;
	bf_read			m_DataIn;
	bf_write		m_DataOut;
};

class SVC_ClassInfo : public CNetMessage
{
	DECLARE_SVC_MESSAGE( ClassInfo );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

	SVC_ClassInfo() {};
	SVC_ClassInfo( bool createFromSendTables, int numClasses ) 
		{ m_bCreateOnClient = createFromSendTables; 
		  m_nNumServerClasses = numClasses; };

public:
		
	typedef struct class_s
	{
		int		classID;
		char	datatablename[256];
		char	classname[256];
	} class_t;

	bool					m_bCreateOnClient;	// if true, client creates own SendTables & classinfos from game.dll
	CUtlVector<class_t>		m_Classes;			
	int						m_nNumServerClasses;
};
	

class SVC_SetPause : public CNetMessage
{
	DECLARE_SVC_MESSAGE( SetPause );
	
	SVC_SetPause() {}
	SVC_SetPause( bool state, float end = -1.f ) { m_bPaused = state; }
	
public:
	bool		m_bPaused;		// true or false, what else
};

class SVC_SetPauseTimed : public CNetMessage
{
	DECLARE_SVC_MESSAGE( SetPauseTimed );

	SVC_SetPauseTimed() {}
	SVC_SetPauseTimed( bool bState, float flExpireTime = -1.f ) { m_bPaused = bState; m_flExpireTime = flExpireTime; }

public:
	bool		m_bPaused;
	float		m_flExpireTime;
};


class CNetworkStringTable;

class SVC_CreateStringTable : public CNetMessage
{
	DECLARE_SVC_MESSAGE( CreateStringTable );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

public:

	SVC_CreateStringTable();

public:	
	
	const char	*m_pszTableName;
	int			m_nMaxEntries;
	int			m_nNumEntries;
	bool		m_bUserDataFixedSize;
	int			m_nUserDataSize;
	int			m_nUserDataSizeBits;
	int			m_nFlags;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
	bool		m_bDataCompressed;

public:
	char		m_szTableName[256];
};

class SVC_UpdateStringTable : public CNetMessage
{
	DECLARE_SVC_MESSAGE( UpdateStringTable );

	int	GetGroup() const { return INetChannelInfo::STRINGTABLE; }

public:
	int				m_nTableID;	// table to be updated
	int				m_nChangedEntries; // number of how many entries has changed
	int				m_nLength;	// data length in bits
	bf_read			m_DataIn;
	bf_write		m_DataOut;
};

// SVC_VoiceInit
//   v2 - 2017/02/07
//     - Can detect v2 packets by nLegacyQuality == 255 and presence of additional nSampleRate field.
//     - Added nSampleRate field. Previously, nSampleRate was hard-coded per codec type. ::ReadFromBuffer does a
//       one-time conversion of these old types (which can no longer change)
//     - Marked quality field as deprecated. This was already being ignored. v2 clients send 255
//     - Prior to this the sv_use_steam_voice convar was used to switch to steam voice. With this, we properly set
//       szVoiceCodec to "steam".  See ::ReadFromBuffer for shim to fallback to the convar for old streams.
//     - We no longer pass "svc_voiceinit NULL" as szVoiceCodec if it is not selected, just the empty string.  Nothing
//       used this that I could find.
class SVC_VoiceInit : public CNetMessage
{
	DECLARE_SVC_MESSAGE( VoiceInit );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }

	SVC_VoiceInit()
		: m_nSampleRate( 0 )
	{
		V_memset( m_szVoiceCodec, 0, sizeof( m_szVoiceCodec ) );
	}

	SVC_VoiceInit( const char * codec, int nSampleRate )
		: m_nSampleRate( nSampleRate )
	{
		V_strncpy( m_szVoiceCodec, codec ? codec : "", sizeof( m_szVoiceCodec ) );
	}


public:
	// Used voice codec for voice_init.
	//
	// This used to be a DLL name, then became a whitelisted list of codecs.
	char		m_szVoiceCodec[MAX_OSPATH];

	// DEPRECATED:
	//
	// This field used to be a custom quality setting, but it was not honored for a long time: codecs use their own
	// pre-configured quality settings. We never sent anything besides 5, which was then ignored for some codecs.
	//
	// New clients always set 255 here, old clients probably send 5. This could be re-purposed in the future, but beware
	// that very old demos may have non-5 values. It would take more archaeology to determine how to properly interpret
	// those packets -- they're probably using settings we simply don't support any longer.
	//
	// int m_nQuality;

	// The sample rate we are using
	int			m_nSampleRate;
};

class SVC_VoiceData : public CNetMessage
{
	DECLARE_SVC_MESSAGE( VoiceData );

	int	GetGroup() const { return INetChannelInfo::VOICE; }

	SVC_VoiceData()
		: m_pMessageHandler(nullptr), m_nFromClient(0), m_nLength(0),
		  m_xuid(0), m_DataOut(nullptr)
	{
		m_bReplayRecorded = false;
		m_bReliable = false;
	}

public:	
	int GetFixedBits() const;
	int				m_nFromClient;	// client who has spoken
	int				m_nLength;		// data length in bytes
	uint64			m_xuid;			// X360 player ID

	bf_read			m_DataIn;
	const void			*m_DataOut;
};

class SVC_Sounds : public CNetMessage
{
	DECLARE_SVC_MESSAGE( Sounds );

	int	GetGroup() const { return INetChannelInfo::SOUNDS; }

public:	

	bool		m_bReliableSound;
	int			m_nNumSounds;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

class SVC_Prefetch : public CNetMessage
{
	DECLARE_SVC_MESSAGE( Prefetch );

	int	GetGroup() const { return INetChannelInfo::SOUNDS; }

	enum
	{
		SOUND = 0,
	};

public:	

	unsigned short	m_fType;
	unsigned short	m_nSoundIndex;
};

class SVC_SetView : public CNetMessage
{
	DECLARE_SVC_MESSAGE( SetView );

	SVC_SetView() {}
	SVC_SetView( int entity ) { m_nEntityIndex = entity; }

public:	
	int				m_nEntityIndex;
		
};

class SVC_FixAngle: public CNetMessage
{
	DECLARE_SVC_MESSAGE( FixAngle );

	SVC_FixAngle() { m_bReliable = false; };
	SVC_FixAngle( bool bRelative, QAngle angle ) 
		{ m_bReliable = false; m_bRelative = bRelative; m_Angle = angle; }

public:	
	bool			m_bRelative; 
	QAngle			m_Angle;
};

class SVC_CrosshairAngle : public CNetMessage
{
	DECLARE_SVC_MESSAGE( CrosshairAngle );

	SVC_CrosshairAngle() {}
	SVC_CrosshairAngle( QAngle angle ) { m_Angle = angle; }
	
public:
	QAngle			m_Angle;
};

class SVC_BSPDecal : public CNetMessage
{
	DECLARE_SVC_MESSAGE( BSPDecal );
	
public:
	Vector		m_Pos;
	int			m_nDecalTextureIndex;
	int			m_nEntityIndex;
	int			m_nModelIndex;
	bool		m_bLowPriority;
};

class SVC_GameEvent : public CNetMessage
{
	DECLARE_SVC_MESSAGE( GameEvent );

	int	GetGroup() const { return INetChannelInfo::EVENTS; }
	
public:
	int			m_nLength;	// data length in bits
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

class SVC_UserMessage: public CNetMessage
{
	DECLARE_SVC_MESSAGE( UserMessage );

	SVC_UserMessage() { m_bReliable = false; }

	int	GetGroup() const { return INetChannelInfo::USERMESSAGES; }
	
public:
	int			m_nMsgType;
	int			m_nLength;	// data length in bits
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

class SVC_EntityMessage : public CNetMessage
{
	DECLARE_SVC_MESSAGE( EntityMessage );

	SVC_EntityMessage() { m_bReliable = false; }

	int	GetGroup() const { return INetChannelInfo::ENTMESSAGES	; }

public:
	int			m_nEntityIndex;
	int			m_nClassID;
	int			m_nLength;	// data length in bits
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

/* class SVC_SpawnBaseline: public CNetMessage
{
	DECLARE_SVC_MESSAGE( SpawnBaseline );

	int	GetGroup() const { return INetChannelInfo::SIGNON; }
	
public:
	int			m_nEntityIndex;
	int			m_nClassID;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
	
}; */

class SVC_PacketEntities: public CNetMessage
{
	DECLARE_SVC_MESSAGE( PacketEntities );
	
	int	GetGroup() const { return INetChannelInfo::ENTITIES	; }
	
public:

	int			m_nMaxEntries;
	int			m_nUpdatedEntries;
	bool		m_bIsDelta;	
	bool		m_bUpdateBaseline;
	int			m_nBaseline;
	int			m_nDeltaFrom;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

class SVC_TempEntities: public CNetMessage
{
	DECLARE_SVC_MESSAGE( TempEntities );

	SVC_TempEntities() { m_bReliable = false; }

	int	GetGroup() const { return INetChannelInfo::EVENTS; }

	int			m_nNumEntries;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};

class SVC_Menu : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( Menu );
	static bool ReadFromBuffer(SVC_Menu *pMessage, bf_read *pBuffer);

	SVC_Menu() { m_bReliable = true; m_Type = DIALOG_MENU; m_MenuKeyValues = NULL; };
	SVC_Menu( DIALOG_TYPE type, KeyValues *data ); 

	KeyValues	*m_MenuKeyValues;
	DIALOG_TYPE m_Type;
	int			m_iLength;
};

class SVC_GameEventList : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( GameEventList );

	int			m_nNumEvents;
	int			m_nLength;
	bf_read		m_DataIn;
	bf_write	m_DataOut;
};


class SVC_GetCvarValue : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( GetCvarValue );

	QueryCvarCookie_t	m_iCookie;
	const char			*m_szCvarName;	// The sender sets this, and it automatically points it at m_szCvarNameBuffer when receiving.

private:
	char		m_szCvarNameBuffer[256];
};

class SVC_PlaylistOverrides : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( PlaylistOverrides );
	SVC_PlaylistOverrides() = delete;
	int GetGroup() const override;
	int m_nLength;
	bf_read m_DataIn;
	bf_write m_DataOut;
};
static_assert(offsetof(SVC_PlaylistOverrides, m_nLength) == 0x20);
static_assert(offsetof(SVC_PlaylistOverrides, m_DataIn) == 0x28);
static_assert(offsetof(SVC_PlaylistOverrides, m_DataOut) == 0x68);
static_assert(sizeof(SVC_PlaylistOverrides) == 0x88);

class SVC_Playlists : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( Playlists );
	SVC_Playlists() = delete;
	int GetGroup() const override;
	static bool ReadFromBuffer(SVC_Playlists* pMessage, bf_read* pBuffer);

	const char* GetData() const { return m_pData; }
	int GetDataSize() const { return m_nDataSize; }
	bool m_bCompressed;
	uint8 m_Alignment0021[3];
	int m_nDataSize;
	char* m_pData;
	int m_nUncompressedSize;

private:
	bool RefuseRead(bf_read* pBuffer, const char* pszReason, int32 nCompressedSize, int32 nUncompressedSize);
};
static_assert(offsetof(SVC_Playlists, m_nDataSize) == 0x24);
static_assert(offsetof(SVC_Playlists, m_pData) == 0x28);
static_assert(offsetof(SVC_Playlists, m_nUncompressedSize) == 0x30);
static_assert(sizeof(SVC_Playlists) == 0x38);

class SVC_RequestScreenshot : public CNetMessage
{
public:
	DECLARE_SVC_MESSAGE( RequestScreenshot );
	SVC_RequestScreenshot() = delete;
	int GetGroup() const override;
	static bool Process(SVC_RequestScreenshot* pMessage);
	uint16 m_nUnknown0020;
	uint8 m_nUnknown0022;
	bool m_bUnknown0023;
};
static_assert(offsetof(SVC_RequestScreenshot, m_nUnknown0020) == 0x20);
static_assert(offsetof(SVC_RequestScreenshot, m_bUnknown0023) == 0x23);
static_assert(sizeof(SVC_RequestScreenshot) == 0x28);

class CLC_Screenshot : public CNetMessage
{
public:
	DECLARE_CLC_MESSAGE( Screenshot );
	CLC_Screenshot() = delete;
	int GetGroup() const override;
	static bool ReadFromBuffer(CLC_Screenshot* pMessage, bf_read* pBuffer);
	const uint8* m_pData;
	int m_nLength;
	bf_read m_DataIn;
	bf_write m_DataOut;
};

static_assert(offsetof(CLC_Screenshot, m_pData) == 0x20);
static_assert(offsetof(CLC_Screenshot, m_nLength) == 0x28);
static_assert(offsetof(CLC_Screenshot, m_DataIn) == 0x30);
static_assert(offsetof(CLC_Screenshot, m_DataOut) == 0x70);
static_assert(sizeof(CLC_Screenshot) == 0x90);

class CLC_DurangoVoiceData : public CNetMessage
{
public:
	DECLARE_CLC_MESSAGE( DurangoVoiceData );
	CLC_DurangoVoiceData() = delete;
	int GetGroup() const override;
	int m_nLength;
	bf_read m_DataIn;
	bf_write m_DataOut;
	bool m_sendToAllClients;
	bool m_isVoiceData;
	int m_targetClientIndex;
	int m_nPaddingBytes;
};
static_assert(offsetof(CLC_DurangoVoiceData, m_nLength) == 0x20);
static_assert(offsetof(CLC_DurangoVoiceData, m_DataIn) == 0x28);
static_assert(offsetof(CLC_DurangoVoiceData, m_DataOut) == 0x68);
static_assert(offsetof(CLC_DurangoVoiceData, m_sendToAllClients) == 0x88);
static_assert(offsetof(CLC_DurangoVoiceData, m_isVoiceData) == 0x89);
static_assert(offsetof(CLC_DurangoVoiceData, m_targetClientIndex) == 0x8C);
static_assert(offsetof(CLC_DurangoVoiceData, m_nPaddingBytes) == 0x90);
static_assert(sizeof(CLC_DurangoVoiceData) == 0x98);

static_assert(offsetof(CNetMessage, m_NetChannel) == 0x10);
static_assert(offsetof(CNetMessage, m_bReplayRecorded) == 0x8);
static_assert(offsetof(CNetMessage, m_bReliable) == 0x9);
static_assert(sizeof(CNetMessage) == 0x18);
static_assert(offsetof(SVC_CreateStringTable, m_nMaxEntries) == 0x28);
static_assert(offsetof(SVC_CreateStringTable, m_nLength) == 0x40);
static_assert(offsetof(SVC_CreateStringTable, m_DataIn) == 0x48);
static_assert(offsetof(SVC_CreateStringTable, m_bDataCompressed) == 0xA8);
static_assert(offsetof(SVC_CreateStringTable, m_DataOut) == 0x88);
static_assert(offsetof(SVC_CreateStringTable, m_szTableName) == 0xA9);
static_assert(sizeof(SVC_CreateStringTable) == 0x1B0); // native GetSize +0x205BA0
static_assert(offsetof(SVC_UpdateStringTable, m_DataOut) == 0x70);
static_assert(sizeof(SVC_UpdateStringTable) == 0x90); // native GetSize +0x5C430
static_assert(offsetof(SVC_UpdateStringTable, m_nTableID) == 0x20);
static_assert(offsetof(SVC_UpdateStringTable, m_DataIn) == 0x30);
static_assert(offsetof(SVC_VoiceData, m_nFromClient) == 0x20);
static_assert(offsetof(SVC_VoiceData, m_nLength) == 0x24);
static_assert(offsetof(SVC_VoiceData, m_xuid) == 0x28);
static_assert(offsetof(SVC_VoiceData, m_DataIn) == 0x30);
static_assert(offsetof(SVC_VoiceData, m_DataOut) == 0x70);
static_assert(sizeof(SVC_VoiceData) == 0x78);
static_assert(offsetof(SVC_PlaylistOverrides, m_nLength) == 0x20);
static_assert(offsetof(SVC_PlaylistOverrides, m_DataIn) == 0x28);
static_assert(offsetof(SVC_PlaylistOverrides, m_DataOut) == 0x68);
static_assert(sizeof(SVC_PlaylistOverrides) == 0x88); // native GetSize +0x5BFD0
static_assert(offsetof(SVC_Playlists, m_nDataSize) == 0x24);
static_assert(offsetof(SVC_Playlists, m_pData) == 0x28);
static_assert(offsetof(SVC_Playlists, m_nUncompressedSize) == 0x30);
static_assert(sizeof(SVC_Playlists) == 0x38); // native GetSize +0x5C3A0
static_assert(offsetof(SVC_Menu, m_MenuKeyValues) == 0x20);
static_assert(offsetof(SVC_Menu, m_Type) == 0x28);
static_assert(offsetof(SVC_Menu, m_iLength) == 0x2C);
static_assert(sizeof(SVC_Menu) == 0x30);
static_assert(offsetof(SVC_RequestScreenshot, m_nUnknown0020) == 0x20);
static_assert(offsetof(SVC_RequestScreenshot, m_bUnknown0023) == 0x23);
static_assert(sizeof(SVC_RequestScreenshot) == 0x28); // native GetSize +0x5CCD0
static_assert(offsetof(CLC_Move, m_nBackupCommands) == 0x20);
static_assert(offsetof(CLC_Move, m_nLength) == 0x28);
static_assert(offsetof(CLC_Move, m_DataIn) == 0x30);
static_assert(offsetof(CLC_Move, m_DataOut) == 0x70);
static_assert(sizeof(CLC_Move) == 0x90);
static_assert(offsetof(CLC_Screenshot, m_pData) == 0x20);
static_assert(offsetof(CLC_Screenshot, m_nLength) == 0x28);
static_assert(offsetof(CLC_Screenshot, m_DataIn) == 0x30);
static_assert(offsetof(CLC_Screenshot, m_DataOut) == 0x70);
static_assert(sizeof(CLC_Screenshot) == 0x90); // native destructor +0x13C270
static_assert(offsetof(CLC_VoiceData, m_DataIn) == 0x28);
static_assert(offsetof(CLC_VoiceData, m_xuid) == 0x88);
static_assert(offsetof(CLC_DurangoVoiceData, m_nLength) == 0x20);
static_assert(offsetof(CLC_DurangoVoiceData, m_DataIn) == 0x28);
static_assert(offsetof(CLC_DurangoVoiceData, m_DataOut) == 0x68);
static_assert(offsetof(CLC_DurangoVoiceData, m_sendToAllClients) == 0x88);
static_assert(offsetof(CLC_DurangoVoiceData, m_isVoiceData) == 0x89);
static_assert(offsetof(CLC_DurangoVoiceData, m_targetClientIndex) == 0x8C);
static_assert(offsetof(CLC_DurangoVoiceData, m_nPaddingBytes) == 0x90);
static_assert(sizeof(CLC_DurangoVoiceData) == 0x98);
static_assert(offsetof(NET_StringCmd, m_szCommand) == 0x20);
struct NET_StringCmdLayoutCheck
{
	static_assert(offsetof(NET_StringCmd, m_szCommandBuffer) == 0x28);
};
static_assert(sizeof(NET_StringCmd) == 0x428);
static_assert(sizeof(NET_SetConVar::cvar_t) == 0x208);
static_assert(offsetof(NET_SetConVar, m_ConVars) == 0x20);
static_assert(offsetof(NET_SetConVar, m_pMessageHandler) == 0x18);
static_assert(sizeof(NET_SetConVar) == 0x40);
static_assert(offsetof(Base_CmdKeyValues, m_pKeyValues) == 0x18);
static_assert(offsetof(CLC_CmdKeyValues, m_pMessageHandler) == 0x20);
static_assert(sizeof(CLC_CmdKeyValues) == 0x28); // native destructor +0x20CC30
static_assert(offsetof(SVC_CmdKeyValues, m_pMessageHandler) == 0x20);
static_assert(sizeof(SVC_CmdKeyValues) == 0x28);
static_assert(sizeof(CUtlVector<NET_SetConVar::cvar_t>) == 0x20);

#endif // NETMESSAGES_H
