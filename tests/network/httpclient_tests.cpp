//=============================================================================//
//
// Purpose: Standalone unit tests for the libcurl-backed HTTP/HTTPS client.
//
//=============================================================================//
#include "networksystem/httpclient.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace
{

int g_nChecks = 0;
int g_nFailures = 0;

void Check(const bool bCond, const char* const pszExpr, const int nLine)
{
	++g_nChecks;
	if (!bCond)
	{
		++g_nFailures;
		std::fprintf(stderr, "FAIL (line %d): %s\n", nLine, pszExpr);
	}
}

#define CHECK(expr) Check(static_cast<bool>(expr), #expr, __LINE__)

struct CapturedRequest_t
{
	std::string m_svRaw;
	std::string m_svBody;
};

class CLoopbackHttpServer
{
public:
	CLoopbackHttpServer(std::string svRawResponse, const int nDelayMs = 0)
		: m_svRawResponse(std::move(svRawResponse))
		, m_nDelayMs(nDelayMs)
	{
		m_hListen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (m_hListen == INVALID_SOCKET)
			return;

		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = 0;

		if (bind(m_hListen, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0)
		{
			closesocket(m_hListen);
			m_hListen = INVALID_SOCKET;
			return;
		}

		int nLen = sizeof(addr);
		if (getsockname(m_hListen, reinterpret_cast<sockaddr*>(&addr), &nLen) != 0 || listen(m_hListen, 4) != 0)
		{
			closesocket(m_hListen);
			m_hListen = INVALID_SOCKET;
			return;
		}

		m_nPort = ntohs(addr.sin_port);
		m_thread = std::thread([this]() { ServeOnce(); });
	}

	~CLoopbackHttpServer()
	{
		if (m_hListen != INVALID_SOCKET)
		{
			closesocket(m_hListen);
			m_hListen = INVALID_SOCKET;
		}
		if (m_thread.joinable())
			m_thread.join();
	}

	uint16_t Port() const { return m_nPort; }
	const CapturedRequest_t& Captured() const { return m_captured; }

private:
	void ServeOnce()
	{
		SOCKET hClient = accept(m_hListen, nullptr, nullptr);
		if (hClient == INVALID_SOCKET)
			return;

		const DWORD nRecvTimeout = 2000;
		setsockopt(hClient, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&nRecvTimeout), sizeof(nRecvTimeout));

		char szBuf[4096];
		std::string svAcc;
		size_t nHeaderEnd = std::string::npos;
		size_t nExpectedBody = 0;

		for (;;)
		{
			const int nGot = recv(hClient, szBuf, sizeof(szBuf), 0);
			if (nGot <= 0)
				break;
			svAcc.append(szBuf, static_cast<size_t>(nGot));

			if (nHeaderEnd == std::string::npos)
			{
				nHeaderEnd = svAcc.find("\r\n\r\n");
				if (nHeaderEnd != std::string::npos)
				{
					const size_t nCl = svAcc.find("Content-Length:");
					if (nCl != std::string::npos && nCl < nHeaderEnd)
						nExpectedBody = static_cast<size_t>(std::strtoull(svAcc.c_str() + nCl + 15, nullptr, 10));
				}
			}

			if (nHeaderEnd != std::string::npos && svAcc.size() >= nHeaderEnd + 4 + nExpectedBody)
				break;
		}

		m_captured.m_svRaw = svAcc;
		if (nHeaderEnd != std::string::npos)
			m_captured.m_svBody = svAcc.substr(nHeaderEnd + 4);

		if (m_nDelayMs > 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(m_nDelayMs));

		if (!m_svRawResponse.empty())
		{
			size_t nOff = 0;
			while (nOff < m_svRawResponse.size())
			{
				const int nSent = send(hClient, m_svRawResponse.data() + nOff,
					static_cast<int>(m_svRawResponse.size() - nOff), 0);
				if (nSent <= 0)
					break;
				nOff += static_cast<size_t>(nSent);
			}
		}

		shutdown(hClient, SD_BOTH);
		closesocket(hClient);
	}

	SOCKET m_hListen = INVALID_SOCKET;
	uint16_t m_nPort = 0;
	std::string m_svRawResponse;
	int m_nDelayMs = 0;
	CapturedRequest_t m_captured;
	std::thread m_thread;
};

void TestUrlBuilding()
{
	std::string svUrl;
	std::string svErr;

	// HTTPS default master server URL
	CHECK(HTTP_BuildRequestUrl("https://ms.r1delta.net", "/servers", svUrl, svErr));
	CHECK(svUrl == "https://ms.r1delta.net/servers");

	// HTTPS with explicit port and trailing path/query stripped from base URL
	CHECK(HTTP_BuildRequestUrl("  HTTPS://ms.r1delta.net:8443/ignored?a=1#frag  ", "/heartbeat", svUrl, svErr));
	CHECK(svUrl == "https://ms.r1delta.net:8443/heartbeat");

	// Plain HTTP
	CHECK(HTTP_BuildRequestUrl("http://127.0.0.1:8080", "/servers", svUrl, svErr));
	CHECK(svUrl == "http://127.0.0.1:8080/servers");

	// Bare host / host:port defaults to http://
	CHECK(HTTP_BuildRequestUrl("checkip.amazonaws.com", "/", svUrl, svErr));
	CHECK(svUrl == "http://checkip.amazonaws.com/");
	CHECK(HTTP_BuildRequestUrl("127.0.0.1:9000", "status", svUrl, svErr));
	CHECK(svUrl == "http://127.0.0.1:9000/status");

	// Reject unsupported schemes
	CHECK(!HTTP_BuildRequestUrl("ftp://ms.r1delta.net", "/", svUrl, svErr));
	CHECK(!svErr.empty());
	CHECK(!HTTP_BuildRequestUrl("file:///etc/hosts", "/", svUrl, svErr));

	// Reject IPv6 literals
	CHECK(!HTTP_BuildRequestUrl("http://[::1]:8080", "/", svUrl, svErr));
	CHECK(svErr.find("IPv6") != std::string::npos);

	// Reject empty host, invalid ports, credentials, whitespace in host
	CHECK(!HTTP_BuildRequestUrl("", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("https://", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("http://127.0.0.1:0", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("http://127.0.0.1:70000", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("http://127.0.0.1:abc", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("http://user:pass@127.0.0.1", "/", svUrl, svErr));
	CHECK(!HTTP_BuildRequestUrl("http://bad host", "/", svUrl, svErr));
}

void TestLoopbackGetPostDelete()
{
	const HttpTimeouts_t timeouts{ 2000, 2000 };

	// GET 200
	{
		CLoopbackHttpServer srv(
			"HTTP/1.1 200 OK\r\n"
			"Content-Type: application/json\r\n"
			"Content-Length: 13\r\n"
			"Connection: close\r\n\r\n"
			"{\"ok\":true}\r\n");
		CHECK(srv.Port() != 0);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(srv.Port());
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/servers", nullptr, std::string(), timeouts, resp);
		CHECK(resp.m_nStatus == HTTP_STATUS_OK);
		CHECK(resp.m_svBody == "{\"ok\":true}\r\n");
		CHECK(resp.m_svError.empty());
	}

	// POST with Content-Type and body, plus bare host:port base URL
	{
		CLoopbackHttpServer srv(
			"HTTP/1.1 200 OK\r\n"
			"Content-Length: 2\r\n"
			"Connection: close\r\n\r\n"
			"ok");
		CHECK(srv.Port() != 0);

		const std::string svBase = "127.0.0.1:" + std::to_string(srv.Port());
		const std::string svPayload = "{\"port\":37015}";
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "POST", "/heartbeat", "application/json", svPayload, timeouts, resp);
		CHECK(resp.m_nStatus == 200);
		CHECK(resp.m_svBody == "ok");
		CHECK(srv.Captured().m_svRaw.rfind("POST /heartbeat HTTP/1.1", 0) == 0);
		CHECK(srv.Captured().m_svRaw.find("Content-Type: application/json") != std::string::npos);
		CHECK(srv.Captured().m_svRaw.find("User-Agent: R1Delta") != std::string::npos);
		CHECK(srv.Captured().m_svBody == svPayload);
	}

	// DELETE 204
	{
		CLoopbackHttpServer srv(
			"HTTP/1.1 204 No Content\r\n"
			"Connection: close\r\n\r\n");
		CHECK(srv.Port() != 0);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(srv.Port());
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "DELETE", "/heartbeat?port=37015", nullptr, std::string(), timeouts, resp);
		CHECK(resp.m_nStatus == 204);
		CHECK(resp.m_svBody.empty());
		CHECK(srv.Captured().m_svRaw.rfind("DELETE /heartbeat?port=37015 HTTP/1.1", 0) == 0);
	}

	// Non-200 status (404) & no redirect following (302)
	{
		CLoopbackHttpServer srv(
			"HTTP/1.1 302 Found\r\n"
			"Location: https://example.com/\r\n"
			"Content-Length: 4\r\n"
			"Connection: close\r\n\r\n"
			"move");
		CHECK(srv.Port() != 0);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(srv.Port());
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/servers", nullptr, std::string(), timeouts, resp);
		CHECK(resp.m_nStatus == 302);
		CHECK(resp.m_svBody == "move");
	}

	// Timeout enforcement
	{
		CLoopbackHttpServer srv(
			"HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nslow",
			/*nDelayMs=*/1500);
		CHECK(srv.Port() != 0);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(srv.Port());
		const HttpTimeouts_t shortTimeouts{ 200, 150 };
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/slow", nullptr, std::string(), shortTimeouts, resp);
		CHECK(resp.m_nStatus == 0);
		CHECK(!resp.m_svError.empty());
	}

	// Closed port reports "could not connect" and WSAECONNREFUSED (10061)
	{
		SOCKET hProbe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		CHECK(hProbe != INVALID_SOCKET);
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = 0;
		int nLen = sizeof(addr);
		CHECK(bind(hProbe, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
		CHECK(getsockname(hProbe, reinterpret_cast<sockaddr*>(&addr), &nLen) == 0);
		const uint16_t nClosedPort = ntohs(addr.sin_port);
		closesocket(hProbe);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(nClosedPort);
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/servers", nullptr, std::string(), HttpTimeouts_t{ 2000, 2000 }, resp);
		CHECK(resp.m_nStatus == 0);
		CHECK(resp.m_svError.find("could not connect") != std::string::npos);
		CHECK(resp.m_svError.find("10061") != std::string::npos);
	}

	// Silent peer times out near m_nReadWriteMs (~2 s), not m_nConnectMs + m_nReadWriteMs (6 s)
	{
		CLoopbackHttpServer srv("", /*nDelayMs=*/4500);
		CHECK(srv.Port() != 0);

		const std::string svBase = "http://127.0.0.1:" + std::to_string(srv.Port());
		const auto t0 = std::chrono::steady_clock::now();
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/silent", nullptr, std::string(), HttpTimeouts_t{ 4000, 2000 }, resp);
		const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count();
		CHECK(resp.m_nStatus == 0);
		CHECK(!resp.m_svError.empty());
		CHECK(elapsedMs >= 1500 && elapsedMs <= 3500);
	}

	// HTTPS to plain-HTTP server fails cleanly at TLS handshake (proving TLS/Schannel is wired)
	{
		CLoopbackHttpServer srv("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi");
		CHECK(srv.Port() != 0);

		const std::string svBase = "https://127.0.0.1:" + std::to_string(srv.Port());
		const HttpTimeouts_t tlsTimeouts{ 1000, 1000 };
		HttpResponse_t resp;
		HTTP_Request(svBase.c_str(), "GET", "/", nullptr, std::string(), tlsTimeouts, resp);
		CHECK(resp.m_nStatus == 0);
		CHECK(!resp.m_svError.empty());
	}
}

} // namespace

int main()
{
	WSADATA wsaData{};
	if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
	{
		std::fprintf(stderr, "WSAStartup failed\n");
		return 1;
	}

	TestUrlBuilding();
	TestLoopbackGetPostDelete();

	WSACleanup();

	std::printf("httpclient_tests: %d checks, %d failures\n", g_nChecks, g_nFailures);
	return g_nFailures == 0 ? 0 : 1;
}
