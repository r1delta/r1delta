//=============================================================================//
//
// Purpose: EOS transport entry points for the P2P layer (lazy init, bridge).
//
//=============================================================================//
#include "core/stdafx.h"
#include "eossdk/eos_network.h"
#include "eossdk/eos_layer.h"
#include "eossdk/eos_threading.h"
#include "networksystem/p2p/p2p_connect.h"
#include "networksystem/p2p/p2p_eos_bridge.h"
#include "networksystem/p2p/p2p_identity.h"

namespace
{

// Epic product registration of R1Delta (eos/eos_network.cpp of the original).
constexpr char kProductId[] = "f90ebc836e864395a3a3765916ead66a";
constexpr char kSandboxId[] = "2159ca4fcc1445b98cb4e706ba316415";
constexpr char kDeploymentId[] = "45505f63034c418eb057f6ba3065f99e";
constexpr char kProductName[] = "r1delta";
constexpr char kProductVersion[] = "1.18.1.2";

constexpr uint16 kFakeIpv6Prefix = 0x3FFE;
constexpr char kSocketName[] = "r1delta";

std::atomic<bool> g_eosEnabled{ false };

bool ExtractFakeEndpoint(const sockaddr* address, int length, eos::FakeEndpoint& outEndpoint)
{
	if (!address || address->sa_family != AF_INET6 || length < static_cast<int>(sizeof(sockaddr_in6)))
		return false;

	const auto* ipv6 = reinterpret_cast<const sockaddr_in6*>(address);
	if (ntohs(ipv6->sin6_addr.u.Word[0]) != kFakeIpv6Prefix)
		return false;

	outEndpoint.address = ipv6->sin6_addr;
	outEndpoint.port = ntohs(ipv6->sin6_port);
	return true;
}

void WriteSockaddrForFakeEndpoint(const eos::FakeEndpoint& endpoint, sockaddr* outAddress, int* outLength)
{
	if (!outAddress || !outLength)
		return;

	uint16 pretendPort = eos::GetPretendRemotePort();
	if (pretendPort == 0)
		pretendPort = endpoint.port;

	if (*outLength >= static_cast<int>(sizeof(sockaddr_in6)))
	{
		auto* ipv6 = reinterpret_cast<sockaddr_in6*>(outAddress);
		std::memset(ipv6, 0, sizeof(sockaddr_in6));
		ipv6->sin6_family = AF_INET6;
		ipv6->sin6_port = htons(pretendPort);
		ipv6->sin6_addr = endpoint.address;
		*outLength = sizeof(sockaddr_in6);
		return;
	}

	if (*outLength >= static_cast<int>(sizeof(sockaddr_in)))
	{
		auto* ipv4 = reinterpret_cast<sockaddr_in*>(outAddress);
		std::memset(ipv4, 0, sizeof(sockaddr_in));
		ipv4->sin_family = AF_INET;
		ipv4->sin_port = htons(pretendPort);
		*outLength = sizeof(sockaddr_in);
	}
}

bool IsEndpointValid(const eos::FakeEndpoint& endpoint)
{
	return ntohs(endpoint.address.u.Word[0]) == kFakeIpv6Prefix;
}

eos::PacketRoute ToEosRoute(p2p::Route route)
{
	switch (route)
	{
	case p2p::Route::Client: return eos::PacketRoute::Client;
	case p2p::Route::Server: return eos::PacketRoute::Server;
	default: return eos::PacketRoute::All;
	}
}

// Handles R1NX control packets (pings from delta_connect, IDENTIFY) that
// arrived over EOS. Returns true if the packet was consumed.
bool ConsumeEosControl(eos::FakeIpLayer* layer, const eos::PendingPacket& packet, p2p::Route socketRoute)
{
	if (packet.payload.size() < p2p::kNatHeaderSize || packet.payload[0] != 0xFF)
		return false;
	p2p::ControlContext ctx;
	ctx.route = socketRoute != p2p::Route::Unknown
		? socketRoute
		: (eos::IsServerNetContext() ? p2p::Route::Server : p2p::Route::Client);
	ctx.via = "eos";
	std::memcpy(ctx.source.data(), &packet.sender.address, ctx.source.size());
	ctx.haveSource = true;
	const eos::FakeEndpoint sender = packet.sender;
	const eos::PacketRoute replyRoute = ToEosRoute(ctx.route);
	ctx.reply = [layer, sender, replyRoute](const std::vector<uint8>& reply) {
		layer->SendToPeer(sender, reply.data(), reply.size(), replyRoute);
	};
	return p2p::TryConsumeControl(packet.payload.data(), packet.payload.size(), ctx);
}

std::mutex g_lazyInitMutex;
bool g_lazyInitAttempted = false;
bool g_lazyInitSuccess = false;

} // namespace

namespace eos
{

bool EnsureEosInitialized()
{
	std::lock_guard lock(g_lazyInitMutex);

	if (g_lazyInitAttempted)
		return g_lazyInitSuccess;

	g_lazyInitAttempted = true;

	auto& layer = EosLayer::Instance();
	if (layer.IsInitialized())
	{
		g_lazyInitSuccess = true;
		return true;
	}

	if (!layer.Initialize(kProductId, kSandboxId, kDeploymentId, kProductName, kProductVersion))
	{
		Warning(eDLL_T::ENGINE, "EOS: Optional networking layer unavailable; EOS routes disabled, direct IP/LAN remains available\n");
		g_lazyInitSuccess = false;
		return false;
	}

	g_lazyInitSuccess = true;
	return true;
}

void InitializeNetworking()
{
	g_eosEnabled.store(true);
	Msg(eDLL_T::ENGINE, "EOS: Transport available; initialization is deferred until requested\n");
}

void ShutdownNetworking()
{
	g_eosEnabled.store(false);
	EosLayer::Instance().Shutdown();

	std::lock_guard lock(g_lazyInitMutex);
	g_lazyInitAttempted = false;
	g_lazyInitSuccess = false;
}

bool IsReady()
{
	const auto& layer = EosLayer::Instance();
	return layer.IsInitialized() && layer.GetLocalUser() != nullptr;
}

bool RegisterPeerByString(const char* remoteProductUserId, const char* socketName, uint8 channel,
	FakeEndpoint* outEndpoint)
{
	auto& layer = EosLayer::Instance();
	if (!IsReady() || !remoteProductUserId || !socketName)
		return false;

	auto* fakeLayer = layer.GetFakeIpLayer();
	if (!fakeLayer)
		return false;

	EOS_ProductUserId remoteUser = nullptr;
	{
		SdkLock lock(GetSdkMutex());
		remoteUser = Api()->ProductUserId_FromString(remoteProductUserId);
	}
	if (!remoteUser)
		return false;

	const FakeEndpoint endpoint = fakeLayer->RegisterPeer(remoteUser, socketName, channel);
	if (!IsEndpointValid(endpoint))
		return false;

	if (outEndpoint)
		*outEndpoint = endpoint;

	return true;
}

EOS_ProductUserId GetLocalProductUserId()
{
	return EosLayer::Instance().GetLocalUser();
}

bool HandleEngineSendTo(SOCKET /*hSocket*/, p2p::Route route, const char* pBuffer, int nLength,
	const sockaddr* pTo, int nToLength, int* pResult)
{
	FakeEndpoint endpoint{};
	if (!g_eosEnabled.load() || !pBuffer || nLength <= 0 || !ExtractFakeEndpoint(pTo, nToLength, endpoint))
		return false;

	// Lazy initialize EOS when we first try to send to a fake IP.
	if (!EnsureEosInitialized())
	{
		WSASetLastError(WSAENOTCONN);
		*pResult = SOCKET_ERROR;
		return true;
	}

	FakeIpLayer* const layer = EosLayer::Instance().GetFakeIpLayer();
	if (!layer)
	{
		WSASetLastError(WSAENOTCONN);
		*pResult = SOCKET_ERROR;
		return true;
	}

	if (route == p2p::Route::Client)
	{
		// We are the client of this EOS peer: never treat its replies as an
		// unidentified inbound player, and prove our identity to it.
		p2p::Ipv6Bytes address;
		std::memcpy(address.data(), &endpoint.address, address.size());
		p2p::Identities().MarkOutgoing(address);
		p2p::EnsureEosIdentity(address);
	}

	if (!layer->SendToPeer(endpoint, reinterpret_cast<const uint8*>(pBuffer), static_cast<size_t>(nLength), ToEosRoute(route)))
	{
		WSASetLastError(WSAECONNABORTED);
		*pResult = SOCKET_ERROR;
		return true;
	}

	*pResult = nLength;
	return true;
}

bool PopEngineDatagram(p2p::Route route, char* pBuffer, int nLength, sockaddr* pFrom, int* pFromLength, int* pResult)
{
	FakeIpLayer* const layer = EosLayer::Instance().GetFakeIpLayer();
	if (!layer)
		return false;

	PendingPacket packet;
	while (layer->PopPacket(ToEosRoute(route), packet))
	{
		if (ConsumeEosControl(layer, packet, route))
			continue;

		// Players joining over EOS must have presented a master-attested
		// identity (IP bans apply across transports).
		if (route != p2p::Route::Client &&
			p2p::ShouldDropUnidentified(reinterpret_cast<const uint8*>(&packet.sender.address)))
			continue;

		const int copyLength = static_cast<int>(std::min<size_t>(static_cast<size_t>(nLength), packet.payload.size()));
		if (pBuffer && copyLength > 0)
			std::memcpy(pBuffer, packet.payload.data(), static_cast<size_t>(copyLength));

		if (pFrom && pFromLength)
			WriteSockaddrForFakeEndpoint(packet.sender, pFrom, pFromLength);

		*pResult = copyLength;
		return true;
	}
	return false;
}

} // namespace eos

namespace p2p::eos_bridge
{

bool EnsureInitialized()
{
	return g_eosEnabled.load() && eos::EnsureEosInitialized() && eos::IsReady();
}

bool IsReady()
{
	return g_eosEnabled.load() && eos::IsReady();
}

std::string LocalProductUserId()
{
	const eos::EOS_ProductUserId user = eos::GetLocalProductUserId();
	if (!user)
		return {};
	char buffer[eos::EOS_PRODUCTUSERID_MAX_LENGTH + 1]{};
	int32 length = static_cast<int32>(sizeof(buffer));
	{
		eos::SdkLock lock(eos::GetSdkMutex());
		if (eos::Api()->ProductUserId_ToString(user, buffer, &length) != eos::EOS_EResult::EOS_Success)
			return {};
	}
	std::string normalized;
	for (int32 i = 0; i < length && buffer[i]; ++i)
	{
		const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(buffer[i])));
		if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))
			normalized.push_back(c);
	}
	return normalized.size() == 32 ? normalized : std::string();
}

bool RegisterPeer(const std::string& productUserId, Ipv6Bytes& outAddress, uint16& outPort)
{
	eos::FakeEndpoint endpoint{};
	if (!eos::RegisterPeerByString(productUserId.c_str(), kSocketName, 0, &endpoint))
		return false;
	std::memcpy(outAddress.data(), &endpoint.address, outAddress.size());
	outPort = eos::GetPretendRemotePort();
	if (outPort == 0)
		outPort = endpoint.port;
	return true;
}

bool SendTo(const Ipv6Bytes& address, const uint8* data, size_t size, Route route)
{
	eos::FakeIpLayer* const layer = eos::EosLayer::Instance().GetFakeIpLayer();
	if (!layer)
		return false;
	eos::FakeEndpoint endpoint{};
	std::memcpy(&endpoint.address, address.data(), address.size());
	return layer->SendToPeer(endpoint, data, size, ToEosRoute(route));
}

void PollControl(Route route)
{
	eos::FakeIpLayer* const layer = eos::EosLayer::Instance().GetFakeIpLayer();
	if (!layer || route == Route::Unknown)
		return;
	eos::PendingPacket packet;
	for (int i = 0; i < 256 && layer->PopPacket(ToEosRoute(route), packet); ++i)
	{
		if (ConsumeEosControl(layer, packet, route))
			continue;
		sockaddr_in6 from{};
		int fromLen = sizeof(from);
		WriteSockaddrForFakeEndpoint(packet.sender, reinterpret_cast<sockaddr*>(&from), &fromLen);
		InjectForEngine(route, reinterpret_cast<sockaddr*>(&from), fromLen, packet.payload.data(), packet.payload.size());
	}
}

} // namespace p2p::eos_bridge
