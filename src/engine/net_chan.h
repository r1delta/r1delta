//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: net_chan.h
//
//=============================================================================//

#ifndef NET_CHAN_H
#define NET_CHAN_H
#ifdef _WIN32
#pragma once
#endif

#include "tier1/netadr.h"
#include "common/qlimits.h"
#include "tier1/bitbuf.h"
#include <inetmessage.h>
#include <filesystem.h>
#include "tier1/utlvector.h"
#include "tier1/utlbuffer.h"
#include "tier1/utlrbtree.h"
#include "const.h"
#include "inetchannel.h"
#include "common/netmessages.h"

// How fast to converge flow estimates
#define FLOW_AVG ( 3.0 / 4.0 )
 // Don't compute more often than this
#define FLOW_INTERVAL 0.25


#define NET_FRAMES_BACKUP	128		// must be power of 2
#define NET_FRAMES_MASK		(NET_FRAMES_BACKUP-1)
#define MAX_SUBCHANNELS		8		// we have 8 alternative send&wait bits

#define SUBCHANNEL_FREE		0	// subchannel is free to use
#define SUBCHANNEL_TOSEND	1	// subchannel has data, but not send yet
#define SUBCHANNEL_WAITING	2   // sbuchannel sent data, waiting for ACK
#define SUBCHANNEL_DIRTY	3	// subchannel is marked as dirty during changelevel

class IDemoRecorder;
struct ns_address;

constexpr size_t NET_CHANNELNAME_MAXLEN = 32;

class CNetChan;
inline bool(*CNetChan__ProcessMessages)(CNetChan* pChan, bf_read* pMsg);
inline void(*CNetChan__ProcessPacket)(CNetChan* pChan, netpacket_t* pPacket, bool bHasHeader);
inline int(*CNetChan__ProcessPacketHeader)(CNetChan* pChan, netpacket_t* pPacket);
inline void(*CNetChan__Destructor)(CNetChan* pChan);

class CNetChan : public INetChannel
{

public: // netchan structurs
	enum class Stream : int
	{
		NORMAL = 0,
		FILE = 1,
	};
	enum class SubChannelState : int
	{
		FREE = 0,
		TO_SEND = 1,
		WAITING = 2,
		DIRTY = 3,
	};
	enum class StreamCommand : int
	{
		NONE = 0,
		AUTH = 1,
		DATA = 2,
		FILE = 3,
		ACKNOWLEDGE = 4,
	};
	static constexpr int STREAM_COUNT = 2;
	static constexpr int SUBCHANNEL_COUNT = 8;
	static constexpr int FRAME_HISTORY_COUNT = 128;
	static constexpr int MESSAGE_GROUP_COUNT = 15;

	typedef struct dataFragments_s
	{
		FileHandle_t file; // open file handle
		char filename[260]; // deny a file request
		char* buffer; // if NULL it's a file
		uint64 bytes; // size in bytes
		unsigned int transferID; // only for files
		bool isCompressed; // true if data is bzip compressed
		uint64 nUncompressedSize; // full size in bytes
		bool isReplayDemo; // if it's a file, is it a replay .dem file?
		bool firstFragment;
		bool lastFragment;
		bool sent;
		int firstSentSequenceNumber;
		int totalBytes;
		int bytesRead;
	} dataFragments_t;

	struct subChannel_s
	{
		int				startFraggment[STREAM_COUNT];
		int				numFragments[STREAM_COUNT];
		int				sendSeqNr;
		SubChannelState	state; // 0 = free, 1 = scheduled to send, 2 = send & waiting, 3 = dirty
		int				index; // index in m_SubChannels[]

		void Free()
		{
			state = SubChannelState::FREE;
			sendSeqNr = -1;
			for ( int i = 0; i < STREAM_COUNT; i++ )
			{
				numFragments[i] = 0;
				startFraggment[i] = -1;
			}
		}
	};

	// Client's now store the command they sent to the server and the entire results set of
	//  that command. 
	typedef struct netframe_header_s
	{
		// Data received from server
		float			time;			// net_time received/send
		int				size;			// total size in bytes
		short			choked;			// number of previously chocked packets
		bool			valid;			// false if dropped, lost, flushed
		float			latency;		// raw ping for this packet, not cleaned. set when acknowledged otherwise -1.
	} netframe_header_t;

	typedef struct netframe_s
	{
		// Data received from server
		int				dropped;
		float			avg_latency;	// averaged ping for this packet
		unsigned short	msggroups[MESSAGE_GROUP_COUNT];	// received bytes for each message group
	} netframe_t;

	typedef struct
	{
		float		nextcompute;	// Time when we should recompute k/sec data
		float		avgbytespersec;	// average bytes/sec
		float		avgpacketspersec;// average packets/sec
		float		avgloss;		// average packet loss [0..1]
		float		avgchoke;		// average packet choke [0..1]
		float		avglatency;		// average ping, not cleaned
		float		latency;		// current ping, more accurate also more jittering
		int			totalpackets;	// total processed packets
		int			totalbytes;		// total processed bytes
		int			currentindex;		// current frame index
		netframe_header_t frame_headers[ NET_FRAMES_BACKUP ]; // frame history
		netframe_t	frames[ NET_FRAMES_BACKUP ]; // frame history
		netframe_t	*currentframe;	// current frame
	} netflow_t;

public: 
	CNetChan() = delete;
protected:
	~CNetChan() override;
public:
	CNetChan(const CNetChan&) = delete;
	CNetChan& operator=(const CNetChan&) = delete;

	inline int GetPacketDrop() const { return m_PacketDrop; }
	inline int GetOutgoingSequenceNr() const { return m_nOutSequenceNr; }
	inline int GetIncomingSequenceNr() const { return m_nInSequenceNr; }
	inline int GetAcknowledgedSequenceNr() const { return m_nOutSequenceNrAck; }
	inline int GetChokedPackets() const { return m_nChokedPackets; }
	inline const bf_write& GetStreamReliable() const { return m_StreamReliable; }
	inline const bf_write& GetStreamUnreliable() const { return m_StreamUnreliable; }
	inline const bf_write& GetStreamVoice() const { return m_StreamVoice; }
	inline bf_write& GetStreamReliable() { return m_StreamReliable; }
	inline bf_write& GetStreamUnreliable() { return m_StreamUnreliable; }
	inline bf_write& GetStreamVoice() { return m_StreamVoice; }
	inline int GetRegisteredMessageCount() const { return m_NetMessages.Count(); }

	bool ProcessMessages(bf_read* pMsg);
	using INetChannel::ProcessPacket;
	static void ProcessPacket(CNetChan* pChannel, netpacket_t* pPacket, bool bHasHeader);
	int ProcessPacketHeader(netpacket_t* pPacket);
	void Destruct();

	// SDK-owned refusal path; only safe while the native message loop owns deletion.
	bool AbortMessageProcessing(const char* pszReason);

public:

	static bool	IsValidFileForTransfer( const char *pFilename );

	void		Setup( int sock, const ns_address &adr, const char * name, INetChannelHandler * handler, const byte *pbEncryptionKey );
	// Send queue management
	void		IncrementQueuedPackets();
	void		DecrementQueuedPackets();
	bool		HasQueuedPackets() const;

	enum EBufType
	{
		BUF_RELIABLE = 0,
		BUF_UNRELIABLE,
		BUF_VOICE
	};

	bf_write &GetBuffer( EBufType eBufType ) { return GetStream(eBufType); }

public:
	struct SplitPlayer_t
	{
		SplitPlayer_t() : m_nSlot( -1 ), m_pChannel( NULL ) {}
		int			m_nSlot;
		CNetChan *m_pChannel;

		static bool Less( const SplitPlayer_t &lhs, const SplitPlayer_t &rhs )
		{
			return lhs.m_nSlot < rhs.m_nSlot;
		}
	};
	
	void	FlowReset( void );
	void	FlowUpdate( int flow, int addbytes  );
	void	FlowNewPacket(int flow, int seqnr, int acknr, int nChoked, int nDropped, int nSize );
	
	bool	_ProcessMessages( bf_read &buf, bool wasReliable );

	bool	SendReliableViaStream( dataFragments_t *data);
	bool	SendReliableAcknowledge( int seqnr );
	void	AcknowledgeSubChannel(int seqnr, int list );

	bool	CreateFragmentsFromBuffer( bf_write *buffer, int stream );
	bool	CreateFragmentsFromFile( const char *filename, int stream, unsigned int transferID, bool isReplayDemoFile );

	void	CompressFragments();
	void	UncompressFragments( dataFragments_t *data );

	bool	SendSubChannelData( bf_write &buf );
	bool	ReadSubChannelData( bf_read &buf, int stream );
	void	AcknowledgeSeqNr( int seqnr );
	void	CheckWaitingList(int nList);
	bool	CheckReceivingList(int nList);
	void	RemoveHeadInWaitingList( int nList );
	bool	IsFileInWaitingList( const char *filename );
	subChannel_s *GetFreeSubChannel(); // NULL == all subchannels in use
	void	UpdateSubChannels( void );
	void	SendTCPData( void );
	
	
	char const *GetBufferDebugName( EBufType eBufType );

	// If we have "slave" channels with data, this adds the appropriate NET_SplitScreenUser guards and combines the payloads
	void	SplitUserCombineForSending();
	void	MergeSplitUserBuffers( EBufType eBufType, bf_write &outbuf );
	void	MaybeAppendBuffer( EBufType eBufType, bf_write &out, SplitPlayer_t &sp, bf_write &src, int *pnCurrentSlot );
	void	ChangeSplitUser( bf_write &out, int slot );


public:

	bool m_bProcessingMessages;
	bool m_bShouldDelete;
	bool m_bStopProcessing;
	bool m_bShuttingDown;
	int m_nOutSequenceNr;
	int m_nInSequenceNr;
	int m_nOutSequenceNrAck;
	int m_nChokedPackets; // number of choked packets
	int m_nRealTimePackets;
	int m_nHitches;
	int m_nLastRecvFlags;
	unsigned int m_nCachedFlags;
	bf_write m_StreamReliable;
	CUtlMemory<uint8> m_ReliableDataBuffer;
	bf_write m_StreamUnreliable;
	CUtlMemory<uint8> m_UnreliableDataBuffer;
	bf_write m_StreamVoice;
	CUtlMemory<uint8> m_VoiceDataBuffer;
	int m_Socket; // NS_SERVER or NS_CLIENT index, depending on channel.
	int m_StreamSocket; // TCP socket handle
	unsigned int m_MaxReliablePayloadSize; // max size of reliable payload in a single packet
	netadr_t remote_address;
	float last_received;
	double connect_time;
	int m_Rate;
	double m_fClearTime;
	CUtlVector<dataFragments_t*> m_WaitingList[STREAM_COUNT]; // waiting list for reliable data and file transfer
	dataFragments_t m_ReceiveList[STREAM_COUNT]; // receive buffers for streams
	subChannel_s m_SubChannels[SUBCHANNEL_COUNT];
	int m_nSubOutFragmentsAck;
	int m_nSubInFragments;
	unsigned int m_nNonceHost;
	unsigned int m_nNonceRemote;
	bool m_bReceivedRemoteNonce;
	bool m_bInReliableState;
	bool m_bPendingRemoteNonceAck;
	int m_nSubOutSequenceNr;
	unsigned int m_nLastRecvNonce;
	unsigned int m_FileRequestCounter; // increasing counter with each file request
	bool m_bFileBackgroundTranmission; // if true, only send 1 fragment per packet
	bool m_bUseCompression; // if true, larger reliable data will be bzip compressed
	bool m_StreamActive; // true if TCP is active
	StreamCommand m_StreamType;
	int m_StreamSeqNr; // each blob send of TCP as an increasing ID
	int m_StreamLength; // total length of current stream blob
	int m_StreamReceived; // length of already received bytes
	char m_StreamFile[260];
	CUtlMemory<uint8> m_StreamData; // Here goes the stream data (if not file). Only allocated if we're going to use it.
	netflow_t m_DataFlow[static_cast<int>(NetFlow_e::COUNT)];
	int m_MsgStats[MESSAGE_GROUP_COUNT]; // total bytes for each message group
	int m_PacketDrop; // packets lost before getting last update (was global net_drop)
	char m_Name[NET_CHANNELNAME_MAXLEN]; // channel name
	unsigned int m_ChallengeNr; // unique, random challenge number
	float m_Timeout; // in seconds
	INetChannelHandler* m_MessageHandler; // who registers and processes messages
	CUtlVector<INetMessage*> m_NetMessages; // list of registered message
	IDemoRecorder* m_DemoRecorder; // if != NULL points to a recording/playback demo object
	int m_nQueuedPackets;
	float m_flRemoteFrameTime;
	float m_flRemoteFrameTimeStdDeviation;
	uint8 m_nServerCPU;
	int m_nMaxRoutablePayloadSize;
	int m_nSplitPacketSequence;
	CNetChan* m_pActiveChannel;
	CUtlRBTree<SplitPlayer_t> m_SplitPlayers;
	int m_nQueuedSendHandle;
	bool m_bUseQueuedPacketSender;
	uint8 m_nLastSendFlags;
	uint8* m_pSendBuf;
	bf_write m_SendWrite;
	bool m_bLogSendPackets;
};

static_assert(offsetof(CNetChan, m_bProcessingMessages) == 0x08);
static_assert(offsetof(CNetChan, m_nInSequenceNr) == 0x10);
static_assert(offsetof(CNetChan, m_StreamReliable) == 0x30);
static_assert(offsetof(CNetChan, m_StreamUnreliable) == 0x68);
static_assert(offsetof(CNetChan, m_StreamVoice) == 0xA0);
static_assert(offsetof(CNetChan, m_Socket) == 0xD8);
static_assert(offsetof(CNetChan, remote_address) == 0xE4);
static_assert(offsetof(CNetChan, last_received) == 0xFC);
static_assert(offsetof(CNetChan, connect_time) == 0x100);
static_assert(offsetof(CNetChan, m_Rate) == 0x108);
static_assert(offsetof(CNetChan, m_fClearTime) == 0x110);
static_assert(offsetof(CNetChan, m_PacketDrop) == 0x3EA4);
static_assert(offsetof(CNetChan, m_Name) == 0x3EA8);
static_assert(offsetof(CNetChan, m_MessageHandler) == 0x3ED0);
static_assert(offsetof(CNetChan, m_Timeout) == 0x3ECC);
static_assert(offsetof(CNetChan, m_DemoRecorder) == 0x3EF8);
static_assert(offsetof(CNetChan, m_pSendBuf) == 0x3F58);
static_assert(offsetof(CNetChan, m_SendWrite) == 0x3F60);
static_assert(sizeof(CNetChan::dataFragments_t) == 0x140);
static_assert(offsetof(CNetChan::dataFragments_t, buffer) == 0x110);
static_assert(offsetof(CNetChan::dataFragments_t, bytes) == 0x118);
static_assert(offsetof(CNetChan::dataFragments_t, isCompressed) == 0x124);
static_assert(offsetof(CNetChan::dataFragments_t, nUncompressedSize) == 0x128);
static_assert(offsetof(CNetChan::dataFragments_t, firstFragment) == 0x131);
static_assert(offsetof(CNetChan::dataFragments_t, firstSentSequenceNumber) == 0x134);
static_assert(offsetof(CNetChan::dataFragments_t, totalBytes) == 0x138);
static_assert(offsetof(CNetChan::dataFragments_t, bytesRead) == 0x13C);
static_assert(sizeof(CNetChan::subChannel_s) == 0x1C);
static_assert(sizeof(CNetChan::netframe_header_t) == 0x10);
static_assert(sizeof(CNetChan::netframe_t) == 0x28);
static_assert(sizeof(CNetChan::netflow_t) == 0x1C30);
static_assert(offsetof(CNetChan::netflow_t, frame_headers) == 0x28);
static_assert(offsetof(CNetChan::netflow_t, frames) == 0x828);
static_assert(offsetof(CNetChan::netflow_t, currentframe) == 0x1C28);
static_assert(offsetof(CNetChan, m_WaitingList) == 0x118);
static_assert(offsetof(CNetChan, m_ReceiveList) == 0x158);
static_assert(offsetof(CNetChan, m_SubChannels) == 0x3D8);
static_assert(offsetof(CNetChan, m_nSubOutFragmentsAck) == 0x4B8);
static_assert(offsetof(CNetChan, m_StreamType) == 0x4DC);
static_assert(offsetof(CNetChan, m_StreamFile) == 0x4EC);
static_assert(offsetof(CNetChan, m_StreamData) == 0x5F0);
static_assert(offsetof(CNetChan, m_DataFlow) == 0x608);
static_assert(offsetof(CNetChan, m_MsgStats) == 0x3E68);
static_assert(offsetof(CNetChan, m_SplitPlayers) == 0x3F20);
static_assert(offsetof(CNetChan, m_nQueuedSendHandle) == 0x3F50);
static_assert(offsetof(CNetChan, m_bLogSendPackets) == 0x3F80);
static_assert(sizeof(CNetChan) == 0x3F88);


#endif // NET_CHAN_H
