//=============================================================================//
//
// Purpose: Blocking HTTP/HTTPS client for the master server and public IP
//          queries, backed by static libcurl + Windows native Schannel TLS.
//
// Requests are forced over IPv4 (CURLOPT_IPRESOLVE = CURL_IPRESOLVE_V4): the
// master server records a host under the source address of its heartbeat, and
// NAT rendezvous compares HTTP and UDP IPv4 addresses. The base URL may be
// "https://host[:port]", "http://host[:port]", or bare "host[:port]" (which
// defaults to "http://"); any path, query or fragment on the base URL is
// stripped, matching the original cpp-httplib client's authority handling.
//
//=============================================================================//
#ifndef HTTPCLIENT_H
#define HTTPCLIENT_H

#include <string>

// winhttp.h defines the same value as a macro; whichever comes first wins.
#ifndef HTTP_STATUS_OK
constexpr int HTTP_STATUS_OK = 200;
#endif

struct HttpResponse_t
{
	int m_nStatus = 0;      // HTTP status code; 0 when no response was received.
	std::string m_svBody;
	std::string m_svError;  // Why m_nStatus is 0.
};

struct HttpTimeouts_t
{
	int m_nConnectMs;
	int m_nReadWriteMs;
};

// Validates and normalizes 'pszBaseUrl' + 'pszPath' into a complete HTTP/HTTPS
// URL. Returns false with 'svError' populated if the base URL is invalid, uses
// an unsupported scheme, or names an IPv6 literal.
bool HTTP_BuildRequestUrl(const char* const pszBaseUrl, const char* const pszPath,
	std::string& svOutUrl, std::string& svError);

// Sends one request to 'pszBaseUrl' + 'pszPath' over IPv4 and blocks until the
// response is complete or a timeout or error occurs. A non-null
// 'pszContentType' sends 'svBody' with that content type. Callable from any
// thread.
void HTTP_Request(const char* const pszBaseUrl, const char* const pszMethod, const char* const pszPath,
	const char* const pszContentType, const std::string& svBody, const HttpTimeouts_t& timeouts, HttpResponse_t& response);

#endif // HTTPCLIENT_H
