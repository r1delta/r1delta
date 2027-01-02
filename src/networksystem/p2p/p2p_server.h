//=============================================================================//
//
// Purpose: Server side NAT services and heartbeat fields.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_SERVER_H
#define NETWORKSYSTEM_P2P_P2P_SERVER_H

#include "tier0/platform.h"
#include <string>

#include <nlohmann/json.hpp>

#include "networksystem/p2p/p2p_protocol.h"

namespace p2p
{

// Adds "transports" and "nat" to a heartbeat and lazily starts the server
// side services (UPnP, EOS, iroh, tailcat). Called from the heartbeat thread.
void ServerAddHeartbeatFields(nlohmann::json& heartbeat, uint16 port);

// Consumes the master server's heartbeat reply (rendezvous token, TURN
// credentials).
void ServerHandleHeartbeatResponse(const std::string& body);

// The server's public "ip:port" when the master server validated it as
// directly open or NAT-punchable; empty otherwise.
std::string ServerPublicAddress();

// Starts the services without touching a heartbeat (no-op when p2p is off).
// The master server worker calls it while the server is hidden, where no
// heartbeat is sent but p2p joins must still work. Idempotent.
void ServerEnsureServices(uint16 port);

// Discord join secret for a server that is not reachable through the master
// server (hidden or not listed yet): the best portable overlay invite for
// `port`, see HostOverlayInvite. Empty when the plain "ip:port" invite should
// be used (a router mapping makes the port provably public, p2p is off, no
// overlay is up) or, with *pending set, when the services are still
// starting and the caller should wait a moment.
std::string ServerHostInvite(uint16 port, bool* pending);

// Rendezvous control packets that arrived on the server socket.
void ServerOnRegisterAck(const RegisterAck& ack, const Ipv4Endpoint& from);
void ServerOnPunchRequest(const PunchRequest& req, const Ipv4Endpoint& from);

std::string ServerDescribe();

// Tag this server puts in PONGs (hash of its list key), 0 until known.
uint64 ServerPongTag();

// Stops server-side background services (service loop, UPnP port mapper, TURN
// relay) cleanly before static destructors run on Host_Shutdown.
void ServerShutdown();

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_SERVER_H
