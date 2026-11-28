//=============================================================================//
//
// Purpose: EOS transport entry points for the P2P layer: lazy SDK start,
//          fake 3ffe:: datagrams under the engine socket calls, and the
//          p2p::eos_bridge implementation.
//
//=============================================================================//
#ifndef EOSSDK_EOS_NETWORK_H
#define EOSSDK_EOS_NETWORK_H

#include "tier0/platform.h"

#include "eossdk/fake_ip_layer.h"
#include "networksystem/p2p/p2p_mux.h"

namespace eos
{

// Marks the transport available (start-up message); the SDK itself starts
// on first use.
void InitializeNetworking();
// Logs out and releases the SDK (host shutdown). Joins the pump thread.
void ShutdownNetworking();

// Starts the SDK and logs in once; later calls return the first result.
bool EnsureEosInitialized();
bool IsReady();

bool RegisterPeerByString(const char* remoteProductUserId, const char* socketName, uint8 channel,
	FakeEndpoint* outEndpoint);
EOS_ProductUserId GetLocalProductUserId();

// sendto of the engine: sends a datagram addressed to a 3ffe:: fake address
// over EOS. Returns true when the address was an EOS address; *pResult is
// what sendto returns.
bool HandleEngineSendTo(SOCKET hSocket, p2p::Route route, const char* pBuffer, int nLength,
	const sockaddr* pTo, int nToLength, int* pResult);

// recvfrom of the engine: pops the next EOS datagram for 'route' that is
// not a control packet and not from an unidentified peer. Returns true and
// sets *pResult to the copied length when one was delivered.
bool PopEngineDatagram(p2p::Route route, char* pBuffer, int nLength, sockaddr* pFrom, int* pFromLength, int* pResult);

} // namespace eos

#endif // EOSSDK_EOS_NETWORK_H
