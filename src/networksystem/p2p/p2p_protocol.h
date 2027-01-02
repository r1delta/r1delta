//=============================================================================//
//
// Purpose: R1NX control packets, overlay fake addresses and overlay framing.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_PROTOCOL_H
#define NETWORKSYSTEM_P2P_P2P_PROTOCOL_H

// Portable wire formats shared by all R1Delta NAT-traversal transports.
// Nothing in here touches sockets or Windows APIs so it can be unit tested
// on any platform (see tests/p2p_codec_tests.cpp).
//
// Control packets ("R1NX") travel over the game's own UDP socket and inside
// overlay transports (EOS, iroh, tailcat, TURN). They start with the
// connectionless marker FF FF FF FF so an engine that does not understand them
// simply drops them. The same format is implemented by the master server
// (masterserver2/nat.go). All integers are big-endian.

#include <array>
#include <chrono>
#include "tier0/platform.h"
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace p2p
{

// The port the engine's own "connect <ip>" uses when the address has none:
// CL_Connect adds the address with port 27015 (docs/re/network.md).
constexpr uint16 kDefaultServerPort = 27015;

// ---------------------------------------------------------------------------
// Control packets
// ---------------------------------------------------------------------------

constexpr uint8 kNatMagic[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 'R', '1', 'N', 'X' };
constexpr uint8 kNatVersion = 1;
constexpr size_t kNatHeaderSize = sizeof(kNatMagic) + 2;
// Stay below the smallest overlay datagram limit (1170 bytes on EOS).
constexpr size_t kRouteProbeBytes = 1100;
constexpr size_t kRouteProbePadding = kRouteProbeBytes - kNatHeaderSize - 2 * sizeof(uint64);

enum class PacketType : uint8
{
	SrvRegister = 0x01,  // server -> master: token[16]
	RegisterAck = 0x02,  // master -> peer: observed addr, flags, [server addr]
	CliRegister = 0x03,  // client -> master: ticket[16]
	PunchRequest = 0x04, // master -> server: ticket[16], client addr, mac[16]
	Punch = 0x05,        // peer <-> peer: ticket[16], role
	Ping = 0x06,         // client -> server: probe id, timestamp
	Pong = 0x07,         // server -> client: probe id, timestamp, flags, server tag
	PunchReqAck = 0x08,  // server -> master: ticket[16], client addr
	Identify = 0x09,     // client -> server (any route): identity token (p2p_identity.h)
	IdentifyAck = 0x0A,  // server -> client: token nonce[16], verdict
};

using Id16 = std::array<uint8, 16>;

struct Ipv4Endpoint
{
	uint32 ip = 0; // host order, e.g. 0x7F000001 for 127.0.0.1
	uint16 port = 0;

	bool Valid() const { return ip != 0; }
	bool operator==(const Ipv4Endpoint& o) const { return ip == o.ip && port == o.port; }
	bool operator!=(const Ipv4Endpoint& o) const { return !(*this == o); }
	std::string ToString() const;
	static std::optional<Ipv4Endpoint> Parse(const std::string& text); // "a.b.c.d:port"
	// Same, but a bare "a.b.c.d" (no ':') gets defaultPort, as the engine's "connect" does.
	static std::optional<Ipv4Endpoint> ParseWithDefaultPort(const std::string& text, uint16 defaultPort);
};

struct ParsedControl
{
	PacketType type{};
	const uint8* payload = nullptr;
	size_t payloadSize = 0;
};

// True if data is an R1NX control packet of a version we understand.
bool ParseControl(const uint8* data, size_t size, ParsedControl& out);
inline bool IsControlPacket(const uint8* data, size_t size)
{
	ParsedControl ignored;
	return ParseControl(data, size, ignored);
}

std::vector<uint8> BuildSrvRegister(const Id16& token);
std::vector<uint8> BuildCliRegister(const Id16& ticket);
std::vector<uint8> BuildPunch(const Id16& ticket, uint8 role);
std::vector<uint8> BuildPunchReqAck(const Id16& ticket, const Ipv4Endpoint& client);
std::vector<uint8> BuildPing(uint64 probeId, uint64 timestampUs, size_t padBytes = 0);
// serverTag: first 8 bytes of SHA-256 of the server's list key ("ip:port"),
// so a client can tell which server answered (0 = unknown).
std::vector<uint8> BuildPong(uint64 probeId, uint64 timestampUs, uint8 flags, uint64 serverTag = 0,
							 size_t requestPayloadSize = 0);
uint64 ServerTagFor(const std::string& listKey);

struct RegisterAck
{
	Ipv4Endpoint observed;
	std::optional<Ipv4Endpoint> server;
};
bool ParseRegisterAck(const ParsedControl& pkt, RegisterAck& out);

struct PunchRequest
{
	Id16 ticket{};
	Ipv4Endpoint client; // port 0 == "permission only"
	// HMAC-SHA256(server token, first 22 payload bytes), truncated. Proves the
	// request comes from the master server, not a spoofed source address.
	std::array<uint8, 16> mac{};
	bool haveMac = false;
	std::array<uint8, 22> signedPart{};
};
bool ParsePunchRequest(const ParsedControl& pkt, PunchRequest& out);
bool ParseTicket(const ParsedControl& pkt, Id16& out); // Punch / PunchReqAck / CliRegister

struct PingPong
{
	uint64 probeId = 0;
	uint64 timestampUs = 0;
	uint8 flags = 0;      // pong only
	uint64 serverTag = 0; // pong only
};
bool ParsePingPong(const ParsedControl& pkt, PingPong& out);

bool HexToId16(const std::string& hex, Id16& out);
std::string Id16ToHex(const Id16& id);

// ---------------------------------------------------------------------------
// Fake IPv6 addresses for overlay peers
// ---------------------------------------------------------------------------
//
// The engine only knows sockaddrs, so every peer reached through an overlay
// transport gets a fake IPv6 address in 3ffd::/16 (EOS keeps using 3ffe::/16):
//   3ffd:00BB:0000:0000:<64-bit peer id>   (BB = Backend)

enum class Backend : uint8
{
	None = 0,
	Iroh = 1,
	Tailcat = 2,
	Turn = 3,
};

const char* BackendName(Backend backend);

using Ipv6Bytes = std::array<uint8, 16>;

Ipv6Bytes EncodeOverlayAddress(Backend backend, uint64 peerId);
bool DecodeOverlayAddress(const Ipv6Bytes& addr, Backend& backend, uint64& peerId);
bool IsOverlayAddress(const uint8* addr16);
bool IsEosFakeAddress(const uint8* addr16);

// ---------------------------------------------------------------------------
// Overlay framing (fragmentation for transports with a small datagram MTU)
// ---------------------------------------------------------------------------
//
//   00 <payload>                                    whole datagram
//   01 <msgid:u16> <index:u8> <count:u8> <chunk>    fragment

constexpr uint8 kFrameWhole = 0x00;
constexpr uint8 kFrameFragment = 0x01;
constexpr size_t kFragmentHeaderSize = 5;
constexpr size_t kMaxFragments = 32;

// Splits payload into frames of at most maxFrameSize bytes each.
std::vector<std::vector<uint8>> FrameDatagram(const uint8* data,
												size_t size,
												size_t maxFrameSize,
												uint16& nextMessageId);

// Reassembles frames of a single peer.
class Reassembler
{
public:
	using Clock = std::chrono::steady_clock;

	// Returns true and fills out when a full datagram is available.
	bool Push(const uint8* frame, size_t size, std::vector<uint8>& out, Clock::time_point now = Clock::now());
	size_t PendingCount() const { return m_pending.size(); }
	void Expire(Clock::time_point now);

private:
	struct Pending
	{
		Clock::time_point firstSeen;
		uint8 count = 0;
		uint8 received = 0;
		std::vector<std::vector<uint8>> chunks;
		std::vector<bool> have;
	};
	std::map<uint16, Pending> m_pending;
};

// ---------------------------------------------------------------------------
// Misc helpers
// ---------------------------------------------------------------------------

// Formats an address for the engine's "connect" command.
std::string FormatIpv6Connect(const Ipv6Bytes& addr, uint16 port);

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_PROTOCOL_H
