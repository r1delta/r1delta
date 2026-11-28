//=============================================================================//
//
// Purpose: EOS ProductUserIds as fake 3ffe::/16 IPv6 peers and their packet queues.
//
//=============================================================================//
#ifndef EOSSDK_FAKE_IP_LAYER_H
#define EOSSDK_FAKE_IP_LAYER_H

#include "tier0/platform.h"

#include <deque>

#include "eossdk/eos_api.h"

namespace eos
{

struct FakeEndpoint
{
	in6_addr address{};
	uint16 port = 0; // host order (encodes ProductUserId bytes)
};

enum class PacketRoute : uint8
{
	None = 0,
	Client = 1 << 0,
	Server = 1 << 1,
	All = static_cast<uint8>(Client) | static_cast<uint8>(Server)
};

constexpr PacketRoute operator|(PacketRoute lhs, PacketRoute rhs)
{
	return static_cast<PacketRoute>(static_cast<uint8>(lhs) | static_cast<uint8>(rhs));
}

constexpr PacketRoute operator&(PacketRoute lhs, PacketRoute rhs)
{
	return static_cast<PacketRoute>(static_cast<uint8>(lhs) & static_cast<uint8>(rhs));
}

inline bool AnyRoute(PacketRoute route)
{
	return static_cast<uint8>(route) != 0;
}

struct PendingPacket
{
	FakeEndpoint sender;
	std::vector<uint8> payload;
	PacketRoute route = PacketRoute::All;
};

class FakeIpLayer
{
public:
	FakeIpLayer(EOS_HP2P p2pHandle, EOS_ProductUserId localUser);

	FakeEndpoint RegisterPeer(EOS_ProductUserId remoteUser,
							  const char* socketName,
							  uint8 channel);

	bool SendToPeer(const FakeEndpoint& endpoint,
					const uint8* data,
					size_t length,
					PacketRoute route = PacketRoute::All);

	void PumpIncoming();
	bool PopPacket(PacketRoute desiredRoute, PendingPacket& outPacket);
	bool PopPacket(PendingPacket& outPacket) { return PopPacket(PacketRoute::All, outPacket); }

	void SetLocalUser(EOS_ProductUserId localUser);
	// Invoked on a worker thread when the cached EOS login is rejected, so the
	// owner can log in again and publish the new handle with SetLocalUser.
	void SetReauthHandler(std::function<void()> handler);
	void Clear();
	FakeEndpoint GetLocalEndpoint() const { return m_localEndpoint; }

private:
	struct PeerBinding
	{
		EOS_ProductUserId remoteUser = nullptr;
		EOS_P2P_SocketId socketId{};
		uint8 channel = 0;
		FakeEndpoint endpoint{};
		std::string productUserId;
		PacketRoute route = PacketRoute::All;
	};

	bool NormalizeProductId(const std::string& productId, std::string& normalized) const;
	bool EncodeProductId(const std::string& productId, FakeEndpoint& endpoint) const;
	bool DecodeProductId(const FakeEndpoint& endpoint, std::string& productId) const;
	bool GetProductIdString(EOS_ProductUserId user, std::string& outString) const;
	void UpdateLocalEndpoint();

	bool ResolveEndpoint(EOS_ProductUserId remoteUser,
						 const char* socketName,
						 uint8 channel,
						 FakeEndpoint& outEndpoint,
						 PacketRoute* outRoute = nullptr) const;

	EOS_HP2P m_p2pHandle = nullptr;
	std::atomic<EOS_ProductUserId> m_localUser;

	std::function<void()> m_reauth;
	std::atomic<bool> m_reauthRunning{ false };
	bool m_authExpiredWarned = false;

	mutable std::mutex m_bindingsMutex;
	mutable std::unordered_map<std::string, PeerBinding> m_peerBindings;

	std::mutex m_queueMutex;
	std::deque<PendingPacket> m_packets;
	FakeEndpoint m_localEndpoint{};
};

uint16 GetConfiguredHostPort();
uint16 GetConfiguredClientPort();
bool IsServerNetContext();
uint16 GetPretendRemotePort();

} // namespace eos

#endif // EOSSDK_FAKE_IP_LAYER_H
