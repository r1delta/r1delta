//=============================================================================//
//
// Purpose: Transport multiplexer under the engine socket calls.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/p2p/p2p_mux.h"

#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace p2p
{
namespace
{

constexpr size_t kMaxQueuedPerRoute = 4096;
constexpr uint16 kIncomingPeerPort = 37005;
// Overlay connections keep themselves alive (QUIC / WireGuard keep-alives),
// so peers that stopped carrying game traffic are closed explicitly.
constexpr auto kPeerIdleTimeout = std::chrono::seconds(120);
constexpr auto kReapInterval = std::chrono::seconds(5);
// Overlay addresses are public: bound what strangers can make us hold.
constexpr size_t kMaxIncomingPeersPerBackend = 256;
constexpr auto kIdentifyGrace = std::chrono::seconds(20);

std::atomic<SOCKET> g_engineSockets[3] = { INVALID_SOCKET, INVALID_SOCKET, INVALID_SOCKET };

struct Peer
{
	uint64 id = 0;
	OverlayBackend* backend = nullptr;
	uint64 handle = 0;
	Route route = Route::Unknown;
	uint16 port = 0;
	std::string inviteTarget;
	uint16 nextMessageId = 1;
	Reassembler reassembler;
	std::chrono::steady_clock::time_point lastActivity = std::chrono::steady_clock::now();
	std::chrono::steady_clock::time_point created = std::chrono::steady_clock::now();
};

struct Queued
{
	sockaddr_storage from{};
	int fromLen = 0;
	std::vector<uint8> data;
};

std::mutex g_muxMutex; // guards everything below
std::unordered_map<uint64, Peer> g_peers;
std::map<std::pair<Backend, uint64>, uint64> g_byHandle;
std::deque<Queued> g_queues[3];
std::vector<OverlayBackend*> g_backends;
uint64 g_nextPeerId = 1;

std::mutex g_pumpMutex;
std::chrono::steady_clock::time_point g_lastReap{};

// Plugin teardown (QUIC close, WireGuard/magicsock shutdown) can block; never
// do it on the engine thread.
void CloseAsync(OverlayBackend* backend, uint64 handle)
{
	std::thread([backend, handle] { backend->Close(handle); }).detach();
}

size_t IncomingPeerCountLocked(Backend kind)
{
	size_t n = 0;
	for (const auto& [id, peer] : g_peers)
		if (peer.route == Route::Server && peer.backend->Kind() == kind)
			++n;
	return n;
}

size_t RouteIndex(Route route)
{
	return static_cast<size_t>(route) < 3 ? static_cast<size_t>(route) : 0;
}

OverlayBackend* FindBackendLocked(Backend kind)
{
	for (auto* b : g_backends)
		if (b->Kind() == kind)
			return b;
	return nullptr;
}

sockaddr_in6 MakeFakeSockaddr(Backend backend, uint64 id, uint16 port)
{
	sockaddr_in6 sa{};
	sa.sin6_family = AF_INET6;
	sa.sin6_port = htons(port);
	const Ipv6Bytes bytes = EncodeOverlayAddress(backend, id);
	std::memcpy(&sa.sin6_addr, bytes.data(), bytes.size());
	return sa;
}

void PushLocked(Route route, const sockaddr* from, int fromLen, const uint8* data, size_t size)
{
	auto& q = g_queues[RouteIndex(route)];
	if (q.size() >= kMaxQueuedPerRoute)
		q.pop_front();
	Queued item;
	const int copyLen = std::min<int>(fromLen, static_cast<int>(sizeof(item.from)));
	if (from && copyLen > 0)
		std::memcpy(&item.from, from, copyLen);
	item.fromLen = copyLen;
	item.data.assign(data, data + size);
	q.push_back(std::move(item));
}

// Writes `src` into the caller's sockaddr buffer, degrading an IPv6 address
// to 0.0.0.0 when the caller only provided room for sockaddr_in (same
// behaviour as the EOS path).
void WriteFrom(const sockaddr_storage& src, int srcLen, sockaddr* out, int* outLen)
{
	if (!out || !outLen)
		return;
	if (*outLen >= srcLen)
	{
		std::memcpy(out, &src, srcLen);
		*outLen = srcLen;
		return;
	}
	if (*outLen >= static_cast<int>(sizeof(sockaddr_in)))
	{
		sockaddr_in v4{};
		v4.sin_family = AF_INET;
		if (src.ss_family == AF_INET6)
			v4.sin_port = reinterpret_cast<const sockaddr_in6*>(&src)->sin6_port;
		std::memcpy(out, &v4, sizeof(v4));
		*outLen = sizeof(v4);
	}
}

} // namespace

const char* RouteName(Route route)
{
	switch (route)
	{
	case Route::Client: return "client";
	case Route::Server: return "server";
	default: return "unknown";
	}
}

// ---------------------------------------------------------------------------
// Raw sockets
// ---------------------------------------------------------------------------
int RealSendTo(SOCKET s, const void* data, int len, const sockaddr* to, int tolen)
{
	return ::sendto(s, static_cast<const char*>(data), len, 0, to, tolen);
}

int RealRecvFrom(SOCKET s, void* buf, int len, sockaddr* from, int* fromlen)
{
	return ::recvfrom(s, static_cast<char*>(buf), len, 0, from, fromlen);
}

int RealSendTo(SOCKET s, const std::vector<uint8>& data, const Ipv4Endpoint& to)
{
	if (s == INVALID_SOCKET || !to.Valid())
		return SOCKET_ERROR;
	sockaddr_storage local{};
	int localLength = sizeof(local);
	if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &localLength) == SOCKET_ERROR)
		return SOCKET_ERROR;
	if (local.ss_family == AF_INET6)
	{
		sockaddr_in6 sa{};
		sa.sin6_family = AF_INET6;
		sa.sin6_port = htons(to.port);
		auto* bytes = reinterpret_cast<uint8*>(&sa.sin6_addr);
		bytes[10] = 0xFF;
		bytes[11] = 0xFF;
		const uint32 address = htonl(to.ip);
		std::memcpy(bytes + 12, &address, sizeof(address));
		return RealSendTo(s, data.data(), static_cast<int>(data.size()), reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
	}
	const sockaddr_in sa = ToSockaddr(to);
	return RealSendTo(s, data.data(), static_cast<int>(data.size()), reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
}

sockaddr_in ToSockaddr(const Ipv4Endpoint& ep)
{
	sockaddr_in sa{};
	sa.sin_family = AF_INET;
	sa.sin_port = htons(ep.port);
	sa.sin_addr.s_addr = htonl(ep.ip);
	return sa;
}

bool FromSockaddr(const sockaddr* sa, int len, Ipv4Endpoint& out)
{
	if (!sa)
		return false;
	if (sa->sa_family == AF_INET && len >= static_cast<int>(sizeof(sockaddr_in)))
	{
		const auto* v4 = reinterpret_cast<const sockaddr_in*>(sa);
		out.ip = ntohl(v4->sin_addr.s_addr);
		out.port = ntohs(v4->sin_port);
		return true;
	}
	if (sa->sa_family == AF_INET6 && len >= static_cast<int>(sizeof(sockaddr_in6)))
	{
		// IPv4-mapped IPv6 (::ffff:a.b.c.d) from dual-stack sockets.
		const auto* v6 = reinterpret_cast<const sockaddr_in6*>(sa);
		const uint8* b = reinterpret_cast<const uint8*>(&v6->sin6_addr);
		static const uint8 kMapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF };
		if (std::memcmp(b, kMapped, sizeof(kMapped)) != 0)
			return false;
		out.ip = (static_cast<uint32>(b[12]) << 24) | (static_cast<uint32>(b[13]) << 16) |
				 (static_cast<uint32>(b[14]) << 8) | b[15];
		out.port = ntohs(v6->sin6_port);
		return true;
	}
	return false;
}

// ---------------------------------------------------------------------------
// Engine sockets
// ---------------------------------------------------------------------------
void NoteEngineSocket(SOCKET s, Route route)
{
	if (route == Route::Unknown || s == INVALID_SOCKET)
		return;
	g_engineSockets[RouteIndex(route)].store(s, std::memory_order_relaxed);
}

void ForgetSocket(SOCKET s)
{
	for (auto& slot : g_engineSockets)
	{
		SOCKET expected = s;
		slot.compare_exchange_strong(expected, INVALID_SOCKET);
	}
}

SOCKET GetEngineSocket(Route route)
{
	return g_engineSockets[RouteIndex(route)].load(std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Peers
// ---------------------------------------------------------------------------
void RegisterBackend(OverlayBackend* backend)
{
	std::lock_guard lock(g_muxMutex);
	if (std::find(g_backends.begin(), g_backends.end(), backend) == g_backends.end())
		g_backends.push_back(backend);
}

uint64 AddOutgoingPeer(Backend backend, uint64 handle, uint16 port)
{
	std::lock_guard lock(g_muxMutex);
	OverlayBackend* impl = FindBackendLocked(backend);
	if (!impl)
		return 0;
	auto existing = g_byHandle.find({ backend, handle });
	if (existing != g_byHandle.end())
		return existing->second;
	Peer peer;
	peer.id = g_nextPeerId++;
	peer.backend = impl;
	peer.handle = handle;
	peer.route = Route::Client;
	peer.port = port;
	g_byHandle[{ backend, handle }] = peer.id;
	const uint64 id = peer.id;
	g_peers.emplace(id, std::move(peer));
	return id;
}

void ClosePeer(uint64 muxId)
{
	OverlayBackend* backend = nullptr;
	uint64 handle = 0;
	{
		std::lock_guard lock(g_muxMutex);
		auto it = g_peers.find(muxId);
		if (it == g_peers.end())
			return;
		backend = it->second.backend;
		handle = it->second.handle;
		g_byHandle.erase({ backend->Kind(), handle });
		g_peers.erase(it);
	}
	Identities().Forget(EncodeOverlayAddress(backend->Kind(), muxId));
	CloseAsync(backend, handle);
}

bool PeerAddress(uint64 muxId, Ipv6Bytes& addr, uint16& port)
{
	std::lock_guard lock(g_muxMutex);
	auto it = g_peers.find(muxId);
	if (it == g_peers.end())
		return false;
	addr = EncodeOverlayAddress(it->second.backend->Kind(), muxId);
	port = it->second.port;
	return true;
}

void SetPeerInviteTarget(uint64 muxId, std::string target)
{
	std::lock_guard lock(g_muxMutex);
	auto it = g_peers.find(muxId);
	if (it != g_peers.end() && it->second.route == Route::Client)
		it->second.inviteTarget = std::move(target);
}

std::string PeerInviteTarget(const Ipv6Bytes& address, uint16 port)
{
	Backend backend;
	uint64 id;
	if (!DecodeOverlayAddress(address, backend, id))
		return {};
	std::lock_guard lock(g_muxMutex);
	auto it = g_peers.find(id);
	if (it == g_peers.end() || it->second.route != Route::Client
		|| it->second.backend->Kind() != backend || it->second.port != port)
		return {};
	return it->second.inviteTarget;
}

size_t PeerCount()
{
	std::lock_guard lock(g_muxMutex);
	return g_peers.size();
}

bool SendToPeer(uint64 muxId, const uint8* data, size_t size)
{
	OverlayBackend* backend = nullptr;
	uint64 handle = 0;
	uint16 messageId = 0;
	{
		std::lock_guard lock(g_muxMutex);
		auto it = g_peers.find(muxId);
		if (it == g_peers.end())
			return false;
		backend = it->second.backend;
		handle = it->second.handle;
		it->second.lastActivity = std::chrono::steady_clock::now();
		if (backend->UsesFraming())
		{
			messageId = it->second.nextMessageId;
			// Reserve enough ids for this datagram's fragments.
			it->second.nextMessageId = static_cast<uint16>(it->second.nextMessageId + 1);
		}
	}

	if (!backend->UsesFraming())
		return backend->Send(handle, data, size);

	size_t mtu = backend->MaxDatagram(handle);
	if (mtu < 256)
		mtu = 1024;
	auto frames = FrameDatagram(data, size, mtu, messageId);
	if (frames.empty())
		return false;
	bool ok = true;
	for (const auto& f : frames)
		ok &= backend->Send(handle, f.data(), f.size());
	return ok;
}

// ---------------------------------------------------------------------------
// Control
// ---------------------------------------------------------------------------
bool TryConsumeControl(const uint8* data, size_t size, const ControlContext& ctx)
{
	ParsedControl pkt;
	if (!ParseControl(data, size, pkt))
		return false;
	HandleControl(pkt, ctx);
	return true;
}

// ---------------------------------------------------------------------------
// Hook entry points
// ---------------------------------------------------------------------------
bool HandleSendTo(const char* buf, int len, const sockaddr* to, int tolen, int* result)
{
	if (!to || to->sa_family != AF_INET6 || tolen < static_cast<int>(sizeof(sockaddr_in6)))
		return false;
	const auto* v6 = reinterpret_cast<const sockaddr_in6*>(to);
	Ipv6Bytes addr;
	std::memcpy(addr.data(), &v6->sin6_addr, addr.size());
	if (!IsOverlayAddress(addr.data()))
		return false;

	Backend backend;
	uint64 id;
	if (!DecodeOverlayAddress(addr, backend, id) || !buf || len <= 0)
	{
		WSASetLastError(WSAEHOSTUNREACH);
		*result = SOCKET_ERROR;
		return true;
	}
	if (!SendToPeer(id, reinterpret_cast<const uint8*>(buf), static_cast<size_t>(len)))
	{
		WSASetLastError(WSAEHOSTUNREACH);
		*result = SOCKET_ERROR;
		return true;
	}
	*result = len;
	return true;
}

void InjectForEngine(Route route, const sockaddr* from, int fromlen, const uint8* data, size_t size)
{
	if (route == Route::Unknown)
		return;
	std::lock_guard lock(g_muxMutex);
	PushLocked(route, from, fromlen, data, size);
}

void PumpBackends()
{
	std::unique_lock pumpLock(g_pumpMutex, std::try_to_lock);
	if (!pumpLock.owns_lock())
		return; // another thread is already draining the backends

	std::vector<OverlayBackend*> backends;
	{
		std::lock_guard lock(g_muxMutex);
		backends = g_backends;
	}

	for (OverlayBackend* backend : backends)
	{
		const Backend kind = backend->Kind();
		backend->Pump([&](uint64 handle, uint32 flags, const uint8* data, size_t size) {
			uint64 muxId = 0;
			Route route = Route::Unknown;
			std::vector<uint8> payload;
			{
				std::lock_guard lock(g_muxMutex);
				auto found = g_byHandle.find({ kind, handle });
				if (flags & kPeerClosed)
				{
					if (found != g_byHandle.end())
					{
						Identities().Forget(EncodeOverlayAddress(kind, found->second));
						g_peers.erase(found->second);
						g_byHandle.erase(found);
					}
					return;
				}
				if (found == g_byHandle.end())
				{
					if (!(flags & kPeerIncoming))
						return; // stale outgoing peer we already closed
					if (IncomingPeerCountLocked(kind) >= kMaxIncomingPeersPerBackend)
					{
						CloseAsync(backend, handle);
						return;
					}
					Peer peer;
					peer.id = g_nextPeerId++;
					peer.backend = backend;
					peer.handle = handle;
					peer.route = Route::Server;
					peer.port = kIncomingPeerPort;
					found = g_byHandle.emplace(std::make_pair(kind, handle), peer.id).first;
					uint32 trustedIp = 0;
					if (backend->TrustedPeerIpv4(handle, trustedIp))
						Identities().Trust(EncodeOverlayAddress(kind, peer.id), trustedIp);
					g_peers.emplace(peer.id, std::move(peer));
				}
				Peer& peer = g_peers[found->second];
				peer.lastActivity = std::chrono::steady_clock::now();
				muxId = peer.id;
				route = peer.route;
				if (backend->UsesFraming())
				{
					if (!peer.reassembler.Push(data, size, payload))
						return;
				}
				else
				{
					payload.assign(data, data + size);
				}
			}

			const Ipv6Bytes fakeAddress = EncodeOverlayAddress(kind, muxId);
			ControlContext ctx;
			ctx.route = route;
			ctx.via = BackendName(kind);
			ctx.source = fakeAddress;
			ctx.haveSource = true;
			ctx.reply = [muxId](const std::vector<uint8>& reply) { SendToPeer(muxId, reply.data(), reply.size()); };
			Debug("overlay datagram: %zu bytes from peer %llu (%s route), head %02x %02x %02x %02x %02x\n", payload.size(),
				static_cast<unsigned long long>(muxId), RouteName(route), payload.size() > 0 ? payload[0] : 0,
				payload.size() > 1 ? payload[1] : 0, payload.size() > 2 ? payload[2] : 0, payload.size() > 3 ? payload[3] : 0,
				payload.size() > 4 ? payload[4] : 0);
			if (TryConsumeControl(payload.data(), payload.size(), ctx))
				return;

			// Game traffic from a peer that connected to us must carry a
			// master-attested identity (IDENTIFY) first, so bans cannot be
			// dodged by switching transport.
			if (route == Route::Server && ShouldDropUnidentified(fakeAddress.data()))
			{
				Debug("dropping unidentified datagram from peer %llu\n", static_cast<unsigned long long>(muxId));
				return;
			}

			std::lock_guard lock(g_muxMutex);
			auto it = g_peers.find(muxId);
			if (it == g_peers.end())
				return;
			const sockaddr_in6 from = MakeFakeSockaddr(kind, muxId, it->second.port);
			PushLocked(route, reinterpret_cast<const sockaddr*>(&from), sizeof(from), payload.data(), payload.size());
		});
	}

	const auto now = std::chrono::steady_clock::now();
	if (now - g_lastReap < kReapInterval)
		return;
	g_lastReap = now;
	std::vector<uint64> idle;
	{
		std::lock_guard lock(g_muxMutex);
		for (auto& [id, peer] : g_peers)
		{
			peer.reassembler.Expire(now);
			const bool neverIdentified = peer.route == Route::Server && now - peer.created > kIdentifyGrace &&
										 ShouldDropUnidentified(EncodeOverlayAddress(peer.backend->Kind(), id).data());
			if (now - peer.lastActivity > kPeerIdleTimeout || neverIdentified)
				idle.push_back(id);
		}
	}
	for (uint64 id : idle)
		ClosePeer(id);
}

bool PopQueued(Route route, char* buf, int len, sockaddr* from, int* fromlen, int* result)
{
	if (route == Route::Unknown)
		return false;
	auto& q = g_queues[RouteIndex(route)];
	{
		std::lock_guard lock(g_muxMutex);
		if (q.empty() && g_backends.empty())
			return false;
	}

	auto tryPop = [&]() -> bool {
		std::lock_guard lock(g_muxMutex);
		if (q.empty())
			return false;
		Queued item = std::move(q.front());
		q.pop_front();
		const int copy = std::min<int>(len, static_cast<int>(item.data.size()));
		if (buf && copy > 0)
			std::memcpy(buf, item.data.data(), copy);
		Debug("to engine (%s): %d of %zu bytes, caller from room %d, from len %d\n", RouteName(route), copy, item.data.size(),
			fromlen ? *fromlen : -1, item.fromLen);
		WriteFrom(item.from, item.fromLen, from, fromlen);
		*result = copy;
		return true;
	};

	if (tryPop())
		return true;
	PumpBackends();
	return tryPop();
}

bool ConsumeUdpControl(SOCKET s, Route route, const uint8* data, int len, const sockaddr* from, int fromlen)
{
	if (len < static_cast<int>(kNatHeaderSize) || !data || data[0] != 0xFF)
		return false;
	ParsedControl pkt;
	if (!ParseControl(data, static_cast<size_t>(len), pkt))
		return false;

	ControlContext ctx;
	ctx.route = route;
	ctx.via = "udp";
	ctx.viaEngineUdp = true;
	if (FromSockaddr(from, fromlen, ctx.udpFrom))
	{
		ctx.source = MappedIpv4(ctx.udpFrom.ip);
		ctx.haveSource = true;
	}
	else if (from && from->sa_family == AF_INET6 && fromlen >= static_cast<int>(sizeof(sockaddr_in6)))
	{
		std::memcpy(ctx.source.data(), &reinterpret_cast<const sockaddr_in6*>(from)->sin6_addr, ctx.source.size());
		ctx.haveSource = true;
	}

	sockaddr_storage replyTo{};
	const int replyLen = std::min<int>(fromlen, static_cast<int>(sizeof(replyTo)));
	if (from && replyLen > 0)
		std::memcpy(&replyTo, from, replyLen);
	ctx.reply = [s, replyTo, replyLen](const std::vector<uint8>& reply) {
		RealSendTo(s, reply.data(), static_cast<int>(reply.size()), reinterpret_cast<const sockaddr*>(&replyTo), replyLen);
	};
	HandleControl(pkt, ctx);
	return true;
}

void PollEngineSocket(Route route)
{
	const SOCKET s = GetEngineSocket(route);
	if (s == INVALID_SOCKET)
		return;
	std::vector<uint8> buf(65536);
	for (int i = 0; i < 256; ++i)
	{
		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(s, &readSet);
		timeval tv{ 0, 0 };
		if (select(0, &readSet, nullptr, nullptr, &tv) <= 0)
			return;
		// The engine may have closed this socket and Windows may have reused
		// the handle for something else; don't steal that socket's datagrams.
		if (GetEngineSocket(route) != s)
			return;
		sockaddr_storage from{};
		int fromLen = sizeof(from);
		const int n = RealRecvFrom(s, buf.data(), static_cast<int>(buf.size()), reinterpret_cast<sockaddr*>(&from), &fromLen);
		if (n <= 0)
			return;
		if (ConsumeUdpControl(s, route, buf.data(), n, reinterpret_cast<sockaddr*>(&from), fromLen))
			continue;
		InjectForEngine(route, reinterpret_cast<sockaddr*>(&from), fromLen, buf.data(), static_cast<size_t>(n));
	}
}

} // namespace p2p
