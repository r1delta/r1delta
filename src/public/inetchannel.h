//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef INETCHANNEL_H
#define INETCHANNEL_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "inetchannelinfo.h"
#include "tier1/bitbuf.h"
#include "tier1/netadr.h"

class	IDemoRecorder;
class	INetMessage;
class	INetChannelHandler;
class	INetChannelInfo;
typedef struct netpacket_s netpacket_t;

abstract_class INetChannel : public INetChannelInfo
{
protected:
	virtual	~INetChannel( void );
public:

	virtual void	SetDataRate(float rate) = 0;
	virtual bool	RegisterMessage(INetMessage *msg) = 0;
	virtual bool	StartStreaming(unsigned int challengeNr) = 0;
	virtual void	ResetStreaming() = 0;
	virtual void	SetTimeout(float seconds, bool forceExact = false) = 0;
	virtual void	SetDemoRecorder(IDemoRecorder *recorder) = 0;
	virtual void	SetChallengeNr(unsigned int chnr) = 0;
	
	virtual void	Reset( void ) = 0;
	virtual void	Clear( void ) = 0;
	virtual void	Shutdown(const char *reason, uint8 badReputation = 0) = 0;
	
	virtual void	ProcessPlayback( void ) = 0;
	virtual bool	ProcessStream() = 0;
	virtual void	ProcessPacket( struct netpacket_s* packet, bool bHasHeader ) = 0;
	virtual bool	ProcessRawPacket(const void *data, int length) = 0;
			
	virtual bool	SendNetMsg(INetMessage &msg, bool bForceReliable = false, bool bVoice = false ) = 0;
#ifdef POSIX
	FORCEINLINE bool SendNetMsg(INetMessage const &msg, bool bForceReliable = false, bool bVoice = false ) { return SendNetMsg( *( (INetMessage *) &msg ), bForceReliable, bVoice ); }
#endif
	virtual bool	SendData(bf_write &msg, bool bReliable = true) = 0;
	virtual bool	SendFile(const char *filename, unsigned int transferID, bool replayDemoFile) = 0;
	virtual void	DenyFile(const char *filename, unsigned int transferID, bool replayDemoFile) = 0;
	virtual void	RequestFile_OLD(const char *filename, unsigned int transferID) = 0;	// get rid of this function when we version the 
	virtual void	SetChoked( void ) = 0;
	virtual void	SetRealTimePacket() = 0;
	virtual void	SetHitches(int hitches) = 0;
	virtual int		GetLastReceivedFlags() const = 0;
	virtual unsigned int GetAndClearCachedFlags() = 0;
	virtual void	AddClearTime(double seconds) = 0;
	virtual int		SendDatagram(bf_write *data) = 0;		
	virtual void	WaitForQueuedSend() = 0;
	virtual bool	Transmit(bool onlyReliable = false) = 0;

	virtual const netadr_t	&GetRemoteAddress( void ) const = 0;
	virtual INetChannelHandler *GetMsgHandler( void ) const = 0;
	virtual int				GetDropNumber( void ) const = 0;
	virtual int				GetSocket( void ) const = 0;
	virtual unsigned int	GetChallengeNr( void ) const = 0;
	virtual void			GetSequenceData( int &nOutSequenceNr, int &nInSequenceNr, int &nOutSequenceNrAck ) = 0;
	virtual void			SetSequenceData( int nOutSequenceNr, int nInSequenceNr, int nOutSequenceNrAck ) = 0;
		
	virtual void	UpdateMessageStats( int msggroup, int bits) = 0;
	virtual bool	CanPacket( void ) const = 0;
	virtual bool	IsOverflowed( void ) const = 0;
	virtual bool	IsTimedOut( void ) const  = 0;
	virtual bool	HasPendingReliableData( void ) = 0;

	virtual void	SetFileTransmissionMode(bool bBackgroundMode) = 0;
	virtual void	SetCompressionMode( bool bUseCompression ) = 0;
	virtual unsigned int RequestFile(const char *filename, bool replayDemoFile) = 0;

	virtual void	SetMaxBufferSize(bool bReliable, int nBytes, bool bVoice = false ) = 0;

	virtual bool	IsNull() const = 0;
	virtual int		GetNumBitsWritten( bool bReliable ) = 0;
	virtual void	SetRemoteFramerate( float flFrameTime, float flFrameTimeStdDeviation, uint8 cpuUsage ) = 0;

	// Max # of payload bytes before we must split/fragment the packet
	virtual void	SetMaxRoutablePayloadSize( int nSplitSize ) = 0;
	virtual int		GetMaxRoutablePayloadSize() = 0;

	virtual bool	SetActiveChannel(INetChannel *channel) = 0;
	virtual void	AttachSplitPlayer(int slot, INetChannel *channel) = 0;
	virtual void	DetachSplitPlayer(int slot) = 0;
	virtual bool	IsRemoteDisconnected() const = 0;
	virtual bf_write &GetStream(int bufferType) = 0;
	virtual void	SetName(const char *name) = 0;
	virtual void	SetLogSendPackets(bool enabled) = 0;
};
static_assert(sizeof(INetChannel) == sizeof(void*));

typedef struct netpacket_s
{
	netadr_t from;
	int source;
	double received;
	uint8 *data;
	bf_read message;
	int size;
	int wiresize;
} netpacket_t;
static_assert(offsetof(netpacket_t, source) == 0x18);
static_assert(offsetof(netpacket_t, received) == 0x20);
static_assert(offsetof(netpacket_t, data) == 0x28);
static_assert(offsetof(netpacket_t, message) == 0x30);
static_assert(offsetof(netpacket_t, message) + offsetof(bf_read, m_nDataBytes) == 0x48);
static_assert(offsetof(netpacket_t, message) + offsetof(bf_read, m_pData) == 0x68);
static_assert(offsetof(netpacket_t, size) == 0x70);
static_assert(offsetof(netpacket_t, wiresize) == 0x74);


#endif // INETCHANNEL_H
