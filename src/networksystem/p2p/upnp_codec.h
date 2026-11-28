//=============================================================================//
//
// Purpose: UPnP IGD (SSDP, SOAP) and NAT-PMP message codecs.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_UPNP_CODEC_H
#define NETWORKSYSTEM_P2P_UPNP_CODEC_H

// Portable helpers for UPnP IGD (SSDP discovery + SOAP port mapping) and
// NAT-PMP (RFC 6886). No sockets here; see p2p_upnp.cpp for the driver.

#include "tier0/platform.h"
#include <optional>
#include <string>
#include <vector>

namespace p2p::upnp
{

// Hard cap on HTTP response bodies from UPnP IGD gateways (device description
// XML and SOAP replies are typically a few KiB; 256 KiB leaves ample headroom
// while preventing a LAN host from exhausting memory via cpp-httplib's 100 MiB
// default). Total deadline bounds slow-drip replies.
constexpr size_t kMaxHttpResponseBytes = 256 * 1024;
constexpr int kMaxHttpTotalTimeoutMs = 5000;

struct Url
{
	std::string scheme; // "http"
	std::string host;
	uint16 port = 80;
	std::string path; // starts with '/'
};

std::optional<Url> ParseUrl(const std::string& text);
// Resolves a possibly relative reference against a base URL.
std::string ResolveUrl(const Url& base, const std::string& ref);

// Builds an M-SEARCH request for the given search target.
std::string BuildMSearch(const std::string& searchTarget);
// Extracts the LOCATION header of an SSDP response (case-insensitive).
std::optional<std::string> ParseSsdpLocation(const std::string& response);

struct ControlPoint
{
	std::string serviceType; // e.g. urn:schemas-upnp-org:service:WANIPConnection:1
	std::string controlUrl;  // absolute
};

// Finds the WAN connection service in a device description document.
// Prefers WANIPConnection:2, then :1, then WANPPPConnection:1.
std::optional<ControlPoint> FindWanService(const std::string& descriptionXml, const std::string& location);

std::string BuildAddPortMapping(const std::string& serviceType, uint16 externalPort, const char* protocol,
								uint16 internalPort, const std::string& internalClient,
								const std::string& description, uint32 leaseSeconds);
std::string BuildDeletePortMapping(const std::string& serviceType, uint16 externalPort, const char* protocol);
std::string BuildGetExternalIp(const std::string& serviceType);
std::string SoapAction(const std::string& serviceType, const char* action);

// Returns the value of the first <tag>...</tag> element (namespace
// prefixes on the tag are ignored).
std::optional<std::string> XmlValue(const std::string& xml, const std::string& tag);
// UPnP error code from a SOAP fault, or 0.
int SoapErrorCode(const std::string& body);

// --- NAT-PMP ---------------------------------------------------------------
std::vector<uint8> BuildNatPmpExternalAddressRequest();
std::vector<uint8> BuildNatPmpMapUdpRequest(uint16 internalPort, uint16 externalPort, uint32 lifetime);

struct NatPmpResponse
{
	uint8 opcode = 0; // 128 + request opcode
	uint16 result = 0;
	uint32 externalIp = 0; // opcode 128
	uint16 internalPort = 0;
	uint16 mappedPort = 0;
	uint32 lifetime = 0;
};
std::optional<NatPmpResponse> ParseNatPmpResponse(const uint8* data, size_t size);

} // namespace p2p::upnp

#endif // NETWORKSYSTEM_P2P_UPNP_CODEC_H
