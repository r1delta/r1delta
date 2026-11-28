//=============================================================================//
//
// Purpose: Transport multiplexer under the engine socket calls.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_MUX_H
#define NETWORKSYSTEM_P2P_P2P_MUX_H

// Transport multiplexer: sits behind engine.dll's Winsock sendto/recvfrom
// imports (networksystem/p2p/p2p_socket.cpp) and routes engine datagrams
// addressed to fake 3ffd::/16 addresses through overlay backends (iroh,
// tailcat, TURN). It also filters R1NX control packets out of the engine's
// UDP traffic.

#include "tier0/platform.h"
#include <functional>
#include <string>
#include <vector>

#include "networksystem/p2p/p2p_protocol.h"

namespace p2p
{

enum class Route : uint8
{
	Unknown = 0,
	Client = 1,
	Server = 2,
};

const char* RouteName(Route route);

// ---------------------------------------------------------------------------
// Raw socket access. Only engine.dll's imports are hooked, so ws2_32's own
// sendto/recvfrom never pass through the P2P layer.
// ---------------------------------------------------------------------------
int RealSendTo(SOCKET s, const void* data, int len, const sockaddr* to, int tolen);
int RealRecvFrom(SOCKET s, void* buf, int len, sockaddr* from, int* fromlen);
int RealSendTo(SOCKET s, const std::vector<uint8>& data, const Ipv4Endpoint& to);

sockaddr_in ToSockaddr(const Ipv4Endpoint& ep);
bool FromSockaddr(const sockaddr* sa, int len, Ipv4Endpoint& out);

// ---------------------------------------------------------------------------
// Engine sockets
// ---------------------------------------------------------------------------
void NoteEngineSocket(SOCKET s, Route route);
void ForgetSocket(SOCKET s);
SOCKET GetEngineSocket(Route route); // INVALID_SOCKET if not seen yet

// ---------------------------------------------------------------------------
// Overlay backends
// ---------------------------------------------------------------------------
constexpr uint32 kPeerIncoming = 0x1;
constexpr uint32 kPeerClosed = 0x2;

using BackendSink = std::function<void(uint64 handle, uint32 flags, const uint8* data, size_t size)>;

class OverlayBackend
{
public:
	virtual ~OverlayBackend() = default;
	virtual Backend Kind() const = 0;
	// Plugin backends carry our fragmentation framing; TURN carries raw
	// engine datagrams to plain UDP clients.
	virtual bool UsesFraming() const = 0;
	virtual bool Send(uint64 handle, const uint8* data, size_t size) = 0;
	virtual size_t MaxDatagram(uint64 handle) = 0;
	virtual void Pump(const BackendSink& sink) = 0;
	virtual void Close(uint64 handle) = 0;
	// Real IPv4 of a peer as observed by trusted infrastructure (the TURN
	// relay); such peers need no identity token.
	virtual bool TrustedPeerIpv4(uint64 /*handle*/, uint32& /*ip*/) { return false; }
};

// Backends live for the whole process; the mux does not own them.
void RegisterBackend(OverlayBackend* backend);

// Registers an outgoing (client-route) overlay connection; returns the mux
// peer id used in its fake address.
uint64 AddOutgoingPeer(Backend backend, uint64 handle, uint16 port);
void ClosePeer(uint64 muxId);
bool SendToPeer(uint64 muxId, const uint8* data, size_t size);
bool PeerAddress(uint64 muxId, Ipv6Bytes& addr, uint16& port);
// Portable Discord invite target associated with a live outgoing peer.
// The backend/address/port must still match; closing the peer removes it.
void SetPeerInviteTarget(uint64 muxId, std::string target);
std::string PeerInviteTarget(const Ipv6Bytes& address, uint16 port);
size_t PeerCount();

// ---------------------------------------------------------------------------
// Control packets
// ---------------------------------------------------------------------------
struct ControlContext
{
	Route route = Route::Unknown;
	const char* via = "udp";  // transport the packet arrived on
	bool viaEngineUdp = false; // arrived on an engine UDP socket
	Ipv4Endpoint udpFrom;      // sender when viaEngineUdp && IPv4
	Ipv6Bytes source{};        // sender as the engine sees it (fake or ::ffff:v4)
	bool haveSource = false;
	std::function<void(const std::vector<uint8>&)> reply;
};

// Implemented in p2p_control.cpp.
void HandleControl(const ParsedControl& pkt, const ControlContext& ctx);

// Parses data and, if it is a control packet, handles it. Returns true when
// the packet was consumed and must not reach the engine.
bool TryConsumeControl(const uint8* data, size_t size, const ControlContext& ctx);

// ---------------------------------------------------------------------------
// Hook entry points (called from networksystem/p2p/p2p_socket.cpp)
// ---------------------------------------------------------------------------

// sendto: handles datagrams addressed to 3ffd::/16. Returns true if handled.
bool HandleSendTo(const char* buf, int len, const sockaddr* to, int tolen, int* result);

// recvfrom: pops a datagram queued for the engine socket of `route`
// (overlay traffic, or packets read by PollEngineSocket).
bool PopQueued(Route route, char* buf, int len, sockaddr* from, int* fromlen, int* result);

// recvfrom: called with a datagram the engine socket really received.
// Returns true if it was a control packet (already handled).
bool ConsumeUdpControl(SOCKET s, Route route, const uint8* data, int len, const sockaddr* from, int fromlen);

// Queue a datagram for the engine as if it had arrived on its socket.
void InjectForEngine(Route route, const sockaddr* from, int fromlen, const uint8* data, size_t size);

// Pulls pending datagrams out of every backend.
void PumpBackends();

// Reads whatever is waiting on the engine socket of `route` (used while the
// client is probing and the engine may not be polling). Control packets are
// handled, everything else is re-queued for the engine.
void PollEngineSocket(Route route);

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_MUX_H
