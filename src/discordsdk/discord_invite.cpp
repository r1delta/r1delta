//=============================================================================//
//
// Purpose: Discord join secrets.
//
// A client on a remote server advertises that server's address. A client
// that hosts the server (listen server) advertises its public address and
// 'hostport' when the server is listed by the master server (a valid
// heartbeat). A hidden server, which never heartbeats, and a server the
// master has not listed yet advertise a portable iroh / tailcat / EOS invite
// of the P2P layer instead, so a joiner behind NAT does not hang at the
// challenge; a confirmed public router mapping keeps "ip:port". Servers
// reached through delta_connect, an overlay or EOS advertise the portable
// secret of the P2P layer (public/networksystem/p2p.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "engine/net_ws.h"
#include "engine/baseclientstate.h"
#include "engine/net_chan.h"
#include "tier1/netadr.h"
#include "networksystem/masterserver.h"
#include "networksystem/p2p.h"
#include "discordsdk/discord.h"
#include "discordsdk/discord_invite.h"


// Address of a listen server's own client before the connection resolved:
// the first bytes of an IPv4-mapped address with nothing else set.
static const uint8 NETADR_LISTEN_SENTINEL[16] = { 0, 0, 0xFF, 0xFF };

// Prefix of an IPv4-mapped IPv6 address.
static const uint8 NETADR_V4MAPPED_PREFIX[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF };

//-----------------------------------------------------------------------------
// Purpose: validates "a.b.c.d:port"
//-----------------------------------------------------------------------------
bool Discord_ParseServerTarget(const char* const pszSecret, std::string& svTarget)
{
	svTarget.clear();

	if (!pszSecret)
		return false;

	const size_t nLength = strnlen(pszSecret, DISCORD_SECRET_MAX_LENGTH + 1);

	if (nLength == 0 || nLength > DISCORD_SECRET_MAX_LENGTH)
		return false;

	const std::string_view svSecret(pszSecret, nLength);
	const size_t nColon = svSecret.rfind(':');

	if (nColon == std::string_view::npos || nColon == 0 || nColon + 1 >= svSecret.size())
		return false;

	const std::string svHost(svSecret.substr(0, nColon));
	const std::string_view svPort = svSecret.substr(nColon + 1);

	if (svPort.size() > 5)
		return false;

	unsigned int nPort = 0;

	for (const char c : svPort)
	{
		if (c < '0' || c > '9')
			return false;

		nPort = nPort * 10 + static_cast<unsigned int>(c - '0');
	}

	if (nPort == 0 || nPort > 65535)
		return false;

	IN_ADDR address;

	if (inet_pton(AF_INET, svHost.c_str(), &address) != 1)
		return false;

	if (address.S_un.S_addr == INADDR_ANY || address.S_un.S_addr == INADDR_BROADCAST)
		return false;

	char szHost[INET_ADDRSTRLEN];

	if (!inet_ntop(AF_INET, &address, szHost, sizeof(szHost)))
		return false;

	svTarget = std::string(szHost) + ":" + std::to_string(nPort);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: names the route of a hosted-server secret for the log
//-----------------------------------------------------------------------------
static const char* Discord_DescribeHostRoute(const std::string& svSecret)
{
	if (svSecret.empty())
		return "direct ip:port";

	if (svSecret.compare(0, 11, "r1di1|iroh|") == 0)
		return "iroh";

	if (svSecret.compare(0, 13, "r1di1|tailcat") == 0)
		return "tailcat";

	return "EOS";
}

//-----------------------------------------------------------------------------
// Purpose: the advertised address of a server this client hosts
//-----------------------------------------------------------------------------
static std::string Discord_CreateHostSecret(const uint16 nPort)
{
	// A listed server is joined through "ip:port": delta_connect then asks the
	// master server for every route (punching, relays, overlays). A hidden
	// server never heartbeats, so the master has no entry to route a joiner
	// behind NAT to, and a server that has not reached the master yet has none
	// either: those publish their own portable overlay route instead.
	const bool bHidden = MasterServer_IsHostedServerHidden();
	const bool bListed = !bHidden && MasterServer_IsHeartbeatValid();

	int nHostPort = nPort;

	// The master server and the p2p services use the port the game socket is
	// bound to (hostport only when no socket is bound yet).
	if (nHostPort == 0)
		nHostPort = NET_GetBoundServerPort();

	if (nHostPort == 0)
	{
		const ConVar* const pHostPort = g_pCVar->FindVar("hostport");

		if (pHostPort)
			nHostPort = pHostPort->GetInt();
	}

	if (nHostPort <= 0 || nHostPort > 65535)
		return std::string();

	std::string svSecret;

	if (!bListed)
	{
		bool bPending = false;
		svSecret = P2P_GetHostInviteSecret(static_cast<uint16>(nHostPort), bPending);

		// The overlay services are still starting: publish nothing yet, the
		// presence is refreshed every two seconds.
		if (bPending)
			return std::string();

		// A visible server only invites once the master server has it.
		if (svSecret.empty() && !bHidden)
			return std::string();

		static std::string s_svLastHostInvite;

		if (svSecret != s_svLastHostInvite)
		{
			s_svLastHostInvite = svSecret;
			Msg(eDLL_T::CLIENT, "Discord: hosted-server invite route is now %s\n", Discord_DescribeHostRoute(svSecret));
		}
	}

	if (!svSecret.empty())
		return svSecret;

	const std::string svPublicIp = Discord_GetPublicIP();

	if (svPublicIp.empty())
		return std::string();

	std::string svTarget;

	if (!Discord_ParseServerTarget((svPublicIp + ":" + std::to_string(nHostPort)).c_str(), svTarget))
		return std::string();

	return svTarget;
}

//-----------------------------------------------------------------------------
// Purpose: the join secret of the current server
//-----------------------------------------------------------------------------
std::string Discord_CreateJoinSecret()
{
	const CNetChan* const pNetChannel = g_pClientState ? g_pClientState->GetNetChannel() : nullptr;

	if (!pNetChannel)
		return std::string();

	const netadr_t& remote = pNetChannel->GetRemoteAddress();

	const uint16 nPort = ntohs(remote.port);
	const bool bIPv4 = memcmp(remote.ip, NETADR_V4MAPPED_PREFIX, sizeof(NETADR_V4MAPPED_PREFIX)) == 0;

	static const uint8 s_IPv6Loopback[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };

	const bool bLocalHost = remote.type == NA_LOOPBACK ||
		(remote.type == NA_IP && (
			memcmp(remote.ip, s_IPv6Loopback, sizeof(s_IPv6Loopback)) == 0 ||
			memcmp(remote.ip, NETADR_LISTEN_SENTINEL, sizeof(NETADR_LISTEN_SENTINEL)) == 0 ||
			(bIPv4 && remote.ip[12] == 127)));

	if (bLocalHost)
		return Discord_CreateHostSecret(nPort);

	// Servers reached through delta_connect, an overlay or EOS: the portable
	// form the P2P layer knows; a directly joined IPv4 server falls through.
	if (remote.type == NA_IP && nPort != 0)
	{
		std::string svP2PSecret = P2P_GetInviteSecret(remote.ip, nPort);
		if (!svP2PSecret.empty())
			return svP2PSecret;
	}

	if (remote.type != NA_IP || nPort == 0 || !bIPv4)
		return std::string();

	char szHost[INET_ADDRSTRLEN];

	if (!inet_ntop(AF_INET, &remote.ip[12], szHost, sizeof(szHost)))
		return std::string();

	std::string svTarget;

	if (!Discord_ParseServerTarget((std::string(szHost) + ":" + std::to_string(nPort)).c_str(), svTarget))
		return std::string();

	return svTarget;
}

