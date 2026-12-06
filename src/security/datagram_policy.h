//=============================================================================//
//
// Purpose: SDK datagram framing, source validation and bounded split reassembly; engine-free.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"
#include <cstring>
#include <vector>
#include <bitset>
#include "tier1/netadr.h"
#include "common/protocol.h"

//
// Purpose: Field readers and checks of connectionless packets (header
//          0xFFFFFFFF), used by the guards in front of the server's and the
//          client's ProcessConnectionlessPacket. Engine-free (unit tests).
//

// Connectionless packet types (first byte after the header).

// Bytes before the type byte.

// C2S_CONNECT (client writer SendConnectPacket engine+0x5E950, server reader
// in ProcessConnectionlessPacket engine+0x134F30): type, five 32-bit fields
// (protocol, version, challenge, two more), 64-bit platform user id, then
// three strings read with bf_read::ReadString into 256 bytes: name, password,
// platform user id as text (converted with std::stoull at +0x135C69).
// Longest decimal id that std::stoull can return without ERANGE (2^64-1).

// Level names in S2C_CONNACCEPT are formatted into 'maps/%s%s.bsp' (64 bytes).

// Type byte of a connectionless datagram; -1 when the datagram is too short.
int Sec_ConnectionlessType(const uint8* pData, size_t nSize);

// Reads a NUL-terminated string as bf_read::ReadString(buf, 256) does (keeps
// the first 255 characters). Returns false when the string is not terminated
// inside the datagram; nOffset moves past the terminator.
bool Sec_ReadConnectionlessString(const uint8* pData, size_t nSize, size_t& nOffset, char* pszOut, size_t nOutSize);

// The C2S_CONNECT platform user id text; false when a string before it or
// the id itself is not terminated inside the datagram.
bool Sec_ReadConnectPlatformUserId(const uint8* pData, size_t nSize, char* pszOut, size_t nOutSize);

// True for 1..20 decimal digits whose value fits 64 bits: the text
// std::stoull converts without throwing (and without skipping or wrapping).
bool Sec_IsValidPlatformUserId(const char* pszId);

// True for a level name made of letters, digits, '_', '-' and single '.'s,
// 1..63 characters, no path separators, drive letters or '..'.
bool Sec_IsPlainLevelName(const char* pszName);

// Native addresses use the recovered netadr_t directly; these are not wire
// byte arrays. NET_GetLoopPacket (+0x200330) stamps NA_LOOPBACK; socket receive
// never produces that type. IP bytes retain their network representation.
// True when a packet from 'pFrom' comes from the address 'pTarget' names:
// the in-process loopback queue counts as any local target (type 1, ::1 or
// ::ffff:127.0.0.1, as NET_IsLocalAddress engine+0x279020 classifies them;
// the listen server's own client connects to 'localhost:<port>' = ::1 and
// gets its answers through the queue), IP addresses compare address and
// port, with ::1 and ::ffff:127.0.0.1 the same machine.
bool Sec_IsFromNetAdr(const netadr_t& from, const netadr_t& target);

// Copies the native address and places mapped IPv4 bytes where the native
// connectionless limiter reads its first address dword. False if unchanged.
bool Sec_NormalizeRateLimitKey(const netadr_t& from, netadr_t& out);

// Exact back-to-back C2S_CONNECT repeats in one net_time tick must not run
// ConnectClient twice: the native connection operation is not idempotent.
class CSecConnectDuplicateFilter
{
public:
	static constexpr size_t MAX_DATAGRAM_BYTES = NET_RECEIVE_BUFFER_SIZE;
	bool IsDuplicate(const netadr_t& from, double flReceived, const void* pData, size_t nLength);
	void Reset() { m_bValid = false; }

private:
	bool m_bValid = false;
	double m_flReceived = 0.0;
	size_t m_nLength = 0;
	netadr_t m_From = {};
	uint8 m_Data[MAX_DATAGRAM_BYTES] = {};
};

//
// Purpose: Framing check of a received datagram, applied before
//          NET_ReceiveDatagram (engine.dll+0x200430) sees it.
//
// NET_ReceiveDatagram returns false (ending the socket's receive for the
// tick) instead of reading the next datagram when a compressed datagram
// (header 0xFFFFFFFD) lacks the 'LZSS' id, declares a size outside
// 1..0x40000 or fails to decompress; a datagram larger than its 1240-byte
// receive buffer ends the loop the same way (recvfrom fails with
// WSAEMSGSIZE). The check below rejects exactly those datagrams, plus split
// packets (0xFFFFFFFE) whose header no legitimate sender writes, so the
// receive loop drops them and reads the next datagram. Engine-free.
// docs/HARDENING.md row 1.
//

// Datagram headers (first 32 bits, little endian).

// NET_ReceiveDatagram's receive buffer (recvfrom length at +0x200474).
// Largest decompressed datagram the engine accepts (cmp ebx, 40000h at +0x2006A4).
// Header of a compressed datagram: packet header then the LZSS header.

// Split packet header: header, 32-bit sequence, 16-bit (number << 8 | count),
// 16-bit split size (NET_GetLongPacket engine.dll+0x2001C0).
// Packet numbers the engine accepts (unsigned compare with 0x1D0 of a signed
// byte: 0..127).

// Smallest datagram any sender writes: a 32-bit header.
// Nonce plus tag of an encrypted datagram ('net_secure' 1).

enum class ENetFramingVerdict
{
	ACCEPT,
	TOO_SHORT,                 // shorter than any header
	COMPRESSED_BAD_ID,         // 0xFFFFFFFD without 'LZSS'
	COMPRESSED_BAD_SIZE,       // declared size outside 1..0x40000
	COMPRESSED_BAD_BODY,       // does not decompress to the declared size
	SPLIT_BAD_HEADER,          // split fields no sender writes
	ENCRYPTED_TOO_SHORT,       // shorter than nonce and tag
};

// Parsed, validated SDK values, NOT a native packet or serialized header layout.
struct NetSplitHeader_t
{
	int32 m_nSequence;
	int m_nPacketNumber;
	int m_nPacketCount;
	int m_nSplitSize;
	int m_nPayloadSize;
};

// Reads and checks a split packet header the way a legitimate sender writes
// it: split size 564..1188, number < count <= 128, payload no larger than the
// split size and exactly the split size for every packet but the last.
bool Sec_ParseSplitHeader(const uint8* pData, size_t nSize, NetSplitHeader_t& header);

// Checks the framing of one received datagram. 'pScratch' (at least
// NET_MAX_DECOMPRESSED_SIZE bytes) receives the trial decompression of a
// compressed datagram. bEncrypted: the datagram is still encrypted (only its
// length can be checked).
ENetFramingVerdict Sec_CheckDatagramFraming(const uint8* pData, size_t nSize, bool bEncrypted, uint8* pScratch);

// Name of a verdict for logs and tests.
const char* Sec_NetFramingVerdictName(ENetFramingVerdict eVerdict);

//
// Purpose: Split packet reassembly replacing NET_GetLongPacket
//          (engine.dll+0x2001C0). docs/HARDENING.md row 3.
//
// The stock function creates a 264,060-byte entry for every new source
// address and port before checking any field, keeps it 15 s with no limit on
// the number of senders, never compares the packet number with the packet
// count, accepts a count of 0 and does not reset the total size or the
// received flags per sequence, so a reassembly can complete with a stale
// size and deliver bytes of an earlier one. This reassembler tracks at most
// 256 senders (least recently used evicted), drops a sender's state after 2 s
// without a fragment, checks every header field (Sec_ParseSplitHeader), keeps
// one sequence per sender and completes only when every packet number of that
// sequence arrived. A packet number that arrives again with other bytes is
// another packet under the same sequence (a reconnected client's) and starts
// the reassembly over. Engine-free (unit tests).
//

// Senders tracked at once (Source's SPLIT_PACKET_TRACKING_MAX).
constexpr size_t SPLIT_MAX_SENDERS = 256;
// A sender's partial packet is dropped after this long without a fragment.
constexpr double SPLIT_STALE_SECONDS = 2.0;
// Largest reassembled packet (the engine's packet buffer, 0x40010 bytes).
constexpr size_t SPLIT_MAX_PACKET_SIZE = 0x40010;

// Native sender identity, not serialized packet bytes. Keep the full native
// address object representation (including opaque bytes) in the tracking key.
struct SplitSender_t
{
	int m_nSocket;
	netadr_t m_Address;

	bool operator==(const SplitSender_t& other) const
	{
		return m_nSocket == other.m_nSocket && memcmp(&m_Address, &other.m_Address, sizeof(m_Address)) == 0;
	}
};

enum class ESplitResult
{
	INCOMPLETE,   // fragment stored, packet not complete yet
	COMPLETE,     // packet complete and copied out
	REJECTED,     // fragment refused (header, duplicate sequence state)
};

class CSecSplitReassembler
{
public:
	// Adds one split datagram (with its 12-byte header) received at flNow
	// seconds. On COMPLETE the reassembled packet is copied to pOutput
	// (nOutputCapacity bytes) and its size stored in nOutputSize.
	ESplitResult Add(const SplitSender_t& sender, const uint8* pData, size_t nSize, double flNow,
		uint8* pOutput, size_t nOutputCapacity, size_t& nOutputSize);

	// Senders currently tracked, and the bytes their buffers hold.
	size_t GetSenderCount(void) const { return m_Entries.size(); }
	size_t GetBufferedBytes(void) const;

private:
	struct Entry_t
	{
		SplitSender_t m_Sender;
		double m_flLastTime;
		int32 m_nSequence;
		int m_nPacketCount;
		int m_nSplitSize;
		int m_nReceived;
		size_t m_nTotalSize;
		std::bitset<NET_SPLIT_MAX_PACKETS> m_Received;
		std::vector<uint8> m_Buffer;
	};

	Entry_t& FindOrCreate(const SplitSender_t& sender, double flNow);

	std::vector<Entry_t> m_Entries;
};

//
// Purpose: Acceptance rule for UPnP discovery (networksystem/p2p/p2p_upnp.cpp).
//          Any LAN host could answer the SSDP M-SEARCH with a LOCATION of its
//          choice, and the device description's control URL could name any
//          host; the server then sent HTTP GET and SOAP POST requests there
//          (router admin pages, loopback services). A reply is accepted only
//          from the default gateway, with a LOCATION (and control URL) whose
//          host is that gateway's IPv4 address literal. Guard 'upnp_source'.
//          Engine-free (the unit tests compile it). docs/HARDENING.md row 17.
//

// Parses a dotted-quad IPv4 literal into host order; false for anything else
// (names, leading zeros, missing or extra parts).
bool SecUpnp_ParseIpv4(const char* pszHost, uint32& nIp);

// True when a reply from 'nSourceIp' (host order) pointing at 'pszHost' may
// be used, given the default gateway 'nGatewayIp' (host order, 0 if none).
bool SecUpnp_AcceptReply(uint32 nSourceIp, uint32 nGatewayIp, const char* pszHost);

