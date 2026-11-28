//=============================================================================//
//
// Purpose: Narrow interface from the P2P layer to the EOS transport.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_EOS_BRIDGE_H
#define NETWORKSYSTEM_P2P_P2P_EOS_BRIDGE_H

// Narrow interface to the EOS fake-IP transport (src/eossdk), so the p2p
// code does not depend on the EOS ABI declarations. Implemented in
// eossdk/eos_network.cpp.

#include "tier0/platform.h"
#include <string>

#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_protocol.h"

namespace p2p::eos_bridge
{

// Blocking; initialises the EOS platform + login if needed.
bool EnsureInitialized();
bool IsReady();

// Our ProductUserId as 32 lowercase hex chars, or "" when not logged in.
std::string LocalProductUserId();

// Registers a remote ProductUserId and returns its 3ffe:: fake address.
bool RegisterPeer(const std::string& productUserId, Ipv6Bytes& outAddress, uint16& outPort);

// Sends a datagram to a 3ffe:: fake address.
bool SendTo(const Ipv6Bytes& address, const uint8* data, size_t size, Route route);

// Handles control packets waiting in the EOS queue for `route`; anything
// else is re-queued for the engine through InjectForEngine.
void PollControl(Route route);

} // namespace p2p::eos_bridge

#endif // NETWORKSYSTEM_P2P_P2P_EOS_BRIDGE_H
