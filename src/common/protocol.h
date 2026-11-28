//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//
// protocol.h -- communications protocols
#ifndef PROTOCOL_H
#define PROTOCOL_H

#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "proto_oob.h"

enum class SIGNONSTATE : int
{
	SIGNONSTATE_NONE         = 0, // no state yet; about to connect.
	SIGNONSTATE_CHALLENGE    = 1, // client challenging server; all OOB packets.
	SIGNONSTATE_CONNECTED    = 2, // client is connected to server; netchans ready.
	SIGNONSTATE_NEW          = 3, // just got serverinfo and string tables.
	SIGNONSTATE_PRESPAWN     = 4, // received signon buffers.
	SIGNONSTATE_GETTING_DATA = 5, // getting persistence data.
	SIGNONSTATE_SPAWN        = 6, // ready to receive entity packets.
	SIGNONSTATE_FIRST_SNAP   = 7, // received baseline snapshot.
	SIGNONSTATE_FULL         = 8, // we are fully connected; first non-delta packet received.
	SIGNONSTATE_CHANGELEVEL  = 9, // server is changing level; please wait.
};

// Pinned TFO wire tags used by SDK-constructed messages and message guards.
constexpr int net_StringCmd = 4;
constexpr int svc_VoiceData = 14;
constexpr int clc_CmdKeyValues = 50;


#define INSTANCE_BASELINE_TABLENAME	"instancebaseline"
#define LIGHT_STYLES_TABLENAME		"lightstyles"
#define USER_INFO_TABLENAME			"userinfo"
#define SERVER_STARTUP_DATA_TABLENAME	"server_query_info"	// the name is a remnant...
#define DYNAMIC_MODEL_TABLENAME		"dynamicmodel"


//#define CURRENT_PROTOCOL    1


#define DELTA_OFFSET_BITS 5
#define DELTA_OFFSET_MAX ( ( 1 << DELTA_OFFSET_BITS ) - 1 )

#define DELTASIZE_BITS		20	// must be: 2^DELTASIZE_BITS > (NET_MAX_PAYLOAD * 8)

// Largest # of commands to send in a packet
#define NUM_NEW_COMMAND_BITS		4
#define MAX_NEW_COMMANDS			((1 << NUM_NEW_COMMAND_BITS)-1)

// Max number of history commands to send ( 2 by default ) in case of dropped packets
#define NUM_BACKUP_COMMAND_BITS		3
#define MAX_BACKUP_COMMANDS			((1 << NUM_BACKUP_COMMAND_BITS)-1)


#define PROTOCOL_AUTHCERTIFICATE 0x01   // Connection from client is using a WON authenticated certificate
#define PROTOCOL_HASHEDCDKEY     0x02	// Connection from client is using hashed CD key because WON comm. channel was unreachable
#define PROTOCOL_STEAM			 0x03	// Steam certificates
#define PROTOCOL_LASTVALID       0x03    // Last valid protocol

#define CONNECTIONLESS_HEADER			0xFFFFFFFF	// all OOB packet start with this sequence
#define STEAM_KEYSIZE				2048  // max size needed to contain a steam authentication key (both server and client)

// each channel packet has 1 byte of FLAG bits
#define PACKET_FLAG_RELIABLE			(1<<0)	// packet contains subchannel stream data
#define PACKET_FLAG_COMPRESSED			(1<<1)	// packet is compressed
#define PACKET_FLAG_ENCRYPTED			(1<<2)  // packet is encrypted
#define PACKET_FLAG_SPLIT				(1<<3)  // packet is split
#define PACKET_FLAG_CHOKED				(1<<4)  // packet was choked by sender

#define PACKET_FLAG_PRESCALED			(1<<5)  // packet was sent by sender with prescaled frame time
#define PACKET_FLAG_LOOPBACK			(1<<6)  // packet was sent from loopback connection

//
// client to server
//

#define RES_FATALIFMISSING	(1<<0)   // Disconnect if we can't get this file.
#define RES_PRELOAD			(1<<1)  // Load on client rather than just reserving name

// Some day we may want to integrate Zoid's CL 1295766 - Rewrite of Source networking to be protobuf based.


constexpr int32 NET_HEADER_CONNECTIONLESS = -1;
constexpr int32 NET_HEADER_SPLITPACKET = -2;
constexpr int32 NET_HEADER_COMPRESSEDPACKET = -3;
constexpr size_t CONNECTIONLESS_HEADER_SIZE = sizeof(int32);
constexpr size_t CONNECT_FIXED_FIELDS_SIZE = 1 + 5 * sizeof(int32) + sizeof(int64);
constexpr size_t CONNECT_STRING_BUFFER = 256;
constexpr int CONNECT_PLATFORM_ID_STRING_INDEX = 2;
constexpr size_t PLATFORM_USER_ID_MAX_DIGITS = 20;
constexpr size_t CONNACCEPT_LEVEL_NAME_MAX = 63;

// Serialized little-endian record only. Copy individual fields from untrusted
// bytes; do not cast a possibly unaligned datagram to this type.
struct SplitPacketWireHeader_t
{
	int32 m_nHeader;
	int32 m_nSequence;
	int16 m_nNumberAndCount;
	int16 m_nSplitSize;
};
static_assert(offsetof(SplitPacketWireHeader_t, m_nSequence) == 4);
static_assert(offsetof(SplitPacketWireHeader_t, m_nNumberAndCount) == 8);
static_assert(offsetof(SplitPacketWireHeader_t, m_nSplitSize) == 10);
static_assert(sizeof(SplitPacketWireHeader_t) == 12);

constexpr size_t NET_RECEIVE_BUFFER_SIZE = 1240;
constexpr uint32 NET_MAX_DECOMPRESSED_SIZE = 0x40000;
constexpr size_t NET_COMPRESSED_HEADER_SIZE = sizeof(int32);
constexpr size_t NET_SPLIT_HEADER_SIZE = sizeof(SplitPacketWireHeader_t);
constexpr int NET_SPLIT_MIN_SIZE = 564;
constexpr int NET_SPLIT_MAX_SIZE = 1188;
constexpr int NET_SPLIT_MAX_PACKETS = 128;
constexpr size_t NET_MIN_DATAGRAM_SIZE = sizeof(int32);
constexpr size_t NET_ENCRYPTION_OVERHEAD = 28;

#endif // PROTOCOL_H


