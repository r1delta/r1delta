//=============================================================================//
//
// Purpose: UPnP / NAT-PMP port mapping of the game server port.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_UPNP_H
#define NETWORKSYSTEM_P2P_P2P_UPNP_H

// Asks the local router to forward the game server's UDP port, first through
// UPnP IGD, then NAT-PMP. Runs on its own thread and renews the lease.

#include <atomic>
#include "tier0/platform.h"
#include <mutex>
#include <string>
#include <thread>

namespace p2p
{

struct PortMappingStatus
{
	bool active = false;
	std::string method;     // "upnp", "natpmp", "public" (no NAT) or ""
	std::string externalIp; // as reported by the router, may be empty
	uint16 externalPort = 0;
	std::string error;
};

class PortMapper
{
public:
	void Start(uint16 port);
	void Stop();
	PortMappingStatus Status() const;

private:
	void Run(uint16 port);
	bool TryUpnp(uint16 port, uint32 localIp);
	bool TryNatPmp(uint16 port, uint32 lifetime);
	void RemoveMapping(uint16 port);

	mutable std::mutex m_mutex;
	std::thread m_thread;
	std::atomic<bool> m_running{ false };
	uint16 m_port = 0;
	PortMappingStatus m_status;
	uint32 m_renewSeconds = 0; // half the lease the gateway actually granted
	std::string m_upnpControlUrl;
	std::string m_upnpServiceType;
};

PortMapper& PortMap();

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_UPNP_H
