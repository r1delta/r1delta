//=============================================================================//
//
// Purpose: TURN relay client of game servers.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_TURN_H
#define NETWORKSYSTEM_P2P_P2P_TURN_H

// TURN (RFC 5766) client used by game servers that are not directly
// reachable. The server allocates a relayed address on a TURN server
// (Cloudflare TURN, credentials minted by the master server) and advertises
// it; plain game clients send their normal UDP traffic to that address and
// never know a relay is involved. Only the server side speaks TURN.

#include <atomic>
#include <chrono>
#include "tier0/platform.h"
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/stun.h"

namespace p2p
{

struct TurnCredentials
{
	std::string host;
	uint16 port = 3478;
	std::string username;
	std::string password;

	bool operator==(const TurnCredentials& o) const
	{
		return host == o.host && port == o.port && username == o.username && password == o.password;
	}
	bool operator!=(const TurnCredentials& o) const { return !(*this == o); }
};

// Parses "turn:host[:port][?transport=udp]". Returns false for TCP/TLS URLs.
bool ParseTurnUrl(const std::string& url, std::string& host, uint16& port);

class TurnClient final : public OverlayBackend
{
public:
	~TurnClient() override;
	// Starts (or restarts, when credentials changed) the allocation thread.
	void Start(const TurnCredentials& creds);
	void Stop();
	bool Running() const { return m_running.load(); }
	// When relayed peer traffic last arrived (epoch if never).
	std::chrono::steady_clock::time_point LastIncoming() const
	{
		return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(m_lastIncoming.load()));
	}

	// Installs a permission so the given IPv4 address may send to us.
	void Permit(uint32 ip);

	std::optional<Ipv4Endpoint> Relayed() const;
	std::string Describe() const;

	// OverlayBackend
	Backend Kind() const override { return Backend::Turn; }
	bool UsesFraming() const override { return false; }
	bool Send(uint64 handle, const uint8* data, size_t size) override;
	size_t MaxDatagram(uint64) override { return 1400; }
	void Pump(const BackendSink& sink) override;
	void Close(uint64) override {}
	bool TrustedPeerIpv4(uint64 handle, uint32& ip) override
	{
		ip = PeerFor(handle).ip;
		return ip != 0;
	}

	static uint64 HandleFor(const Ipv4Endpoint& peer) { return (static_cast<uint64>(peer.ip) << 16) | peer.port; }
	static Ipv4Endpoint PeerFor(uint64 handle)
	{
		return Ipv4Endpoint{ static_cast<uint32>(handle >> 16), static_cast<uint16>(handle & 0xFFFF) };
	}

private:
	enum class State
	{
		Idle,
		Resolving,
		Allocating,
		Allocated,
		Failed,
	};

	struct Pending
	{
		uint16 method = 0;
		std::vector<uint8> bytes;
		std::chrono::steady_clock::time_point sentAt;
		int attempts = 0;
		bool authenticated = false;
		uint32 lifetime = 0;
		uint32 permitIp = 0;
		Ipv4Endpoint channelPeer;
		uint16 channel = 0;
	};

	struct Permission
	{
		std::chrono::steady_clock::time_point requestedAt{};
		std::chrono::steady_clock::time_point confirmedAt{};
	};

	struct Channel
	{
		uint16 number = 0;
		bool bound = false;
		std::chrono::steady_clock::time_point refreshedAt{};
	};

	void Run(TurnCredentials creds, uint64 generation);
	void HandleDatagram(const uint8* data, size_t size);
	void HandleResponse(const stun::Message& msg);
	stun::TxId SendRequest(uint16 method, Pending pending);
	std::vector<uint8> BuildAuthenticated(uint16 method, const stun::TxId& tx, const Pending& pending);
	void SendAllocate();
	void SendRefresh(uint32 lifetime);
	void SendPermissions(const std::vector<uint32>& ips);
	void SendChannelBind(const Ipv4Endpoint& peer, uint16 channel);
	void Tick();
	void MarkFailed(const std::string& why);
	stun::TxId NewTx();
	void RawSend(const std::vector<uint8>& bytes);

	mutable std::mutex m_mutex; // guards everything below except the atomics
	std::thread m_thread;
	std::atomic<bool> m_running{ false };
	std::atomic<uint64> m_generation{ 0 };
	std::atomic<std::chrono::steady_clock::rep> m_lastIncoming{ 0 };
	TurnCredentials m_creds;
	// Rotated credentials from the master server; applied on the next
	// allocation so live relayed connections are not cut.
	std::optional<TurnCredentials> m_pendingCreds;
	SOCKET m_socket = INVALID_SOCKET;
	Ipv4Endpoint m_server;
	State m_state = State::Idle;
	std::string m_realm;
	std::string m_nonce;
	std::vector<uint8> m_key;
	Ipv4Endpoint m_relayed;
	Ipv4Endpoint m_mapped;
	uint32 m_lifetime = 600;
	std::chrono::steady_clock::time_point m_allocatedAt{};
	int m_allocateFailures = 0;
	std::chrono::steady_clock::time_point m_lastRetry{};
	std::string m_lastError;
	std::map<stun::TxId, Pending> m_pending;
	std::map<uint32, Permission> m_permissions;
	// IPs we want to accept traffic from, with when they last mattered
	// (asked for by the master, or sent us data). Unused ones expire.
	std::map<uint32, std::chrono::steady_clock::time_point> m_wantedPermissions;
	std::map<uint64, Channel> m_channels; // by peer handle
	std::map<uint16, uint64> m_channelPeers;
	uint16 m_nextChannel = stun::kMinChannel;
	std::deque<std::pair<Ipv4Endpoint, std::vector<uint8>>> m_incoming;
};

TurnClient& Turn();

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_TURN_H
