//=============================================================================//
//
// Purpose: Local adapter addresses (LAN, Tailscale) and the default gateway.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_NETINFO_H
#define NETWORKSYSTEM_P2P_P2P_NETINFO_H

#include "tier0/platform.h"
#include <string>
#include <vector>

namespace p2p
{

struct LocalAddresses
{
	std::vector<uint32> lan;       // RFC1918 IPv4 addresses (host order)
	std::vector<uint32> tailscale; // 100.64.0.0/10 addresses on a Tailscale adapter
};

// Enumerates the machine's up adapters. Cached for a few seconds.
LocalAddresses GetLocalAddresses();

// Local IPv4 address used to reach the internet (0 if unknown).
uint32 GetPrimaryLocalIpv4();

// Default IPv4 gateway (0 if unknown).
uint32 GetDefaultGatewayIpv4();

bool IsPrivateIpv4(uint32 ip);
bool IsTailscaleIpv4(uint32 ip);
std::string Ipv4ToString(uint32 ip);

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_NETINFO_H
