//=============================================================================//
//
// Purpose: delta_connect route probing and connection.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_CONNECT_H
#define NETWORKSYSTEM_P2P_P2P_CONNECT_H

#include "tier0/platform.h"

#include "networksystem/p2p/p2p_protocol.h"

namespace p2p
{

// delta_connect: probes every path to the server in the background, then
// runs "connect <best address>". Falls back to a plain connect.
void ConnectBest(const std::string& target);

// Connects to a server by an overlay address shared out of band
// (delta_connect_iroh / delta_connect_tailcat).
void ConnectOverlay(Backend backend, const std::string& address, uint16 port);

// Recover the portable server target for the selected engine endpoint, including
// NAT-mapped UDP, LAN, relays, and live outgoing overlay peers.
std::string ClientInviteTarget(const Ipv6Bytes& address, uint16 port);

// Control packets for the client route.
void ClientOnPong(uint64 probeId, uint64 timestampUs, const char* via, uint64 serverTag,
				  bool viaEngineUdp, const Ipv4Endpoint& udpFrom, size_t replyBytes);
void ClientOnRegisterAck(const RegisterAck& ack, const Ipv4Endpoint& from);
void ClientOnPunch(const Id16& ticket, const Ipv4Endpoint& from);
void ClientOnIdentifyAck(const Id16& nonce, uint8 verdict);

// The engine is talking to an EOS fake address it connected to directly
// ("connect [3ffe:...]"): fetch an identity token for that server and
// present it over EOS in the background. Cheap after the first call.
void EnsureEosIdentity(const Ipv6Bytes& address);

// Retry and direct-connect coordination with engine CL_Retry / CL_Connect_f.
bool ClientRetryCommand(const char* pszRetryAddress, std::string& outCommand);
void PrepareRetry(const char* pszRetryAddress);
void OnEngineConnect(const char* pszTarget);

// Per-frame active P2P route keepalive monitor and failover trigger.
void ClientMonitorFrame(float failoverLoss);

std::string ClientDescribe();

uint64 NowMicros();

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_CONNECT_H
