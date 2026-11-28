//=============================================================================//
//
// Purpose: Blocking HTTP/HTTPS client backed by static libcurl + Schannel.
//
//=============================================================================//
#include "networksystem/httpclient.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string_view>

#include <curl/curl.h>

static constexpr size_t HTTP_MAX_RESPONSE_SIZE = 32u * 1024u * 1024u;
static constexpr const char* HTTP_USER_AGENT = "R1Delta";

struct HttpWriteContext_t
{
	std::string* m_pBody = nullptr;
	bool m_bTooLarge = false;
};

//-----------------------------------------------------------------------------
// Purpose: initializes libcurl once per process in a thread-safe manner
//-----------------------------------------------------------------------------
static bool HTTP_EnsureCurlInitialized()
{
	static std::once_flag s_initOnce;
	static CURLcode s_initResult = CURLE_FAILED_INIT;

	std::call_once(s_initOnce, []()
	{
		s_initResult = curl_global_init(CURL_GLOBAL_DEFAULT);
	});

	return s_initResult == CURLE_OK;
}

//-----------------------------------------------------------------------------
// Purpose: validates and normalizes base URL + path into an HTTP/HTTPS URL
// Output : false with 'svError' set when the URL cannot be used
//-----------------------------------------------------------------------------
bool HTTP_BuildRequestUrl(const char* const pszBaseUrl, const char* const pszPath,
	std::string& svOutUrl, std::string& svError)
{
	svOutUrl.clear();

	std::string_view svUrl(pszBaseUrl ? pszBaseUrl : "");

	while (!svUrl.empty() && std::isspace(static_cast<unsigned char>(svUrl.front())))
		svUrl.remove_prefix(1);
	while (!svUrl.empty() && std::isspace(static_cast<unsigned char>(svUrl.back())))
		svUrl.remove_suffix(1);

	bool bHttps = false;
	const size_t nSchemeEnd = svUrl.find("://");
	if (nSchemeEnd != std::string_view::npos)
	{
		const std::string_view svScheme = svUrl.substr(0, nSchemeEnd);

		if (svScheme.size() == 5 && _strnicmp(svScheme.data(), "https", 5) == 0)
		{
			bHttps = true;
		}
		else if (svScheme.size() == 4 && _strnicmp(svScheme.data(), "http", 4) == 0)
		{
			bHttps = false;
		}
		else
		{
			svError = "unsupported URL scheme '" + std::string(svScheme) + "' (only http and https are supported)";
			return false;
		}

		svUrl.remove_prefix(nSchemeEnd + 3);
	}

	// The authority ends at the first path, query or fragment character.
	const size_t nAuthorityEnd = svUrl.find_first_of("/?#");
	if (nAuthorityEnd != std::string_view::npos)
		svUrl = svUrl.substr(0, nAuthorityEnd);

	if (svUrl.empty())
	{
		svError = "empty host";
		return false;
	}

	if (svUrl.find('@') != std::string_view::npos)
	{
		svError = "credentials in URL are not supported";
		return false;
	}

	if (svUrl.front() == '[')
	{
		svError = "IPv6 hosts are not supported (the master server needs the IPv4 address)";
		return false;
	}

	for (const char c : svUrl)
	{
		if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7F)
		{
			svError = "invalid character in host";
			return false;
		}
	}

	std::string_view svHost = svUrl;
	std::string_view svPort;

	const size_t nColon = svUrl.find(':');
	if (nColon != std::string_view::npos)
	{
		svHost = svUrl.substr(0, nColon);
		svPort = svUrl.substr(nColon + 1);

		if (svHost.empty() || svPort.empty())
		{
			svError = "invalid host or port";
			return false;
		}

		unsigned int nPort = 0;
		for (const char c : svPort)
		{
			if (c < '0' || c > '9' || nPort > 0xFFFF)
			{
				nPort = 0;
				break;
			}
			nPort = nPort * 10u + static_cast<unsigned int>(c - '0');
		}

		if (nPort == 0 || nPort > 0xFFFF)
		{
			svError = "invalid host or port";
			return false;
		}
	}

	const std::string_view svPath(pszPath ? pszPath : "");

	svOutUrl.reserve(8 + svHost.size() + 1 + svPort.size() + 1 + svPath.size());
	svOutUrl += bHttps ? "https://" : "http://";
	svOutUrl.append(svHost.data(), svHost.size());

	if (!svPort.empty())
	{
		svOutUrl += ':';
		svOutUrl.append(svPort.data(), svPort.size());
	}

	if (svPath.empty())
	{
		svOutUrl += '/';
	}
	else
	{
		if (svPath.front() != '/')
			svOutUrl += '/';
		svOutUrl.append(svPath.data(), svPath.size());
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: libcurl response body callback with strict size bound
//-----------------------------------------------------------------------------
static size_t HTTP_WriteCallback(char* const pData, const size_t nSize, const size_t nMemb, void* const pUserData)
{
	auto* const pCtx = static_cast<HttpWriteContext_t*>(pUserData);
	if (!pCtx || !pCtx->m_pBody)
		return 0;

	if (nSize != 0 && nMemb > HTTP_MAX_RESPONSE_SIZE / nSize)
	{
		pCtx->m_bTooLarge = true;
		return 0;
	}

	const size_t nBytes = nSize * nMemb;
	if (pCtx->m_pBody->size() > HTTP_MAX_RESPONSE_SIZE || nBytes > HTTP_MAX_RESPONSE_SIZE - pCtx->m_pBody->size())
	{
		pCtx->m_bTooLarge = true;
		return 0;
	}

	pCtx->m_pBody->append(pData, nBytes);
	return nBytes;
}

//-----------------------------------------------------------------------------
// Purpose: sends one request over IPv4 and reads the response
//-----------------------------------------------------------------------------
void HTTP_Request(const char* const pszBaseUrl, const char* const pszMethod, const char* const pszPath,
	const char* const pszContentType, const std::string& svBody, const HttpTimeouts_t& timeouts, HttpResponse_t& response)
{
	response = HttpResponse_t();

	if (!pszMethod || !pszMethod[0])
	{
		response.m_svError = "empty HTTP method";
		return;
	}

	std::string svFullUrl;
	if (!HTTP_BuildRequestUrl(pszBaseUrl, pszPath, svFullUrl, response.m_svError))
		return;

	if (!HTTP_EnsureCurlInitialized())
	{
		response.m_svError = "libcurl initialization failed";
		return;
	}

	CURL* const pEasy = curl_easy_init();
	if (!pEasy)
	{
		response.m_svError = "curl_easy_init failed";
		return;
	}

	curl_slist* pHeaders = nullptr;
	char szErrorBuf[CURL_ERROR_SIZE] = {};
	HttpWriteContext_t writeCtx{ &response.m_svBody, false };

	const long nConnectMs = static_cast<long>((std::max)(1, timeouts.m_nConnectMs));
	const long nReadWriteMs = static_cast<long>((std::max)(0, timeouts.m_nReadWriteMs));
	const long nTotalMs = static_cast<long>((std::max)(1L, nConnectMs + nReadWriteMs));

	curl_easy_setopt(pEasy, CURLOPT_URL, svFullUrl.c_str());
	curl_easy_setopt(pEasy, CURLOPT_PROTOCOLS_STR, "http,https");
	curl_easy_setopt(pEasy, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
	curl_easy_setopt(pEasy, CURLOPT_FOLLOWLOCATION, 0L);
	curl_easy_setopt(pEasy, CURLOPT_FORBID_REUSE, 1L);
	curl_easy_setopt(pEasy, CURLOPT_FRESH_CONNECT, 1L);
	curl_easy_setopt(pEasy, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(pEasy, CURLOPT_CONNECTTIMEOUT_MS, nConnectMs);
	curl_easy_setopt(pEasy, CURLOPT_TIMEOUT_MS, nTotalMs);
	if (nReadWriteMs >= 1000)
	{
		// Enforce the per-transfer read/write stall timeout independently of the
		// connect timeout so a silent peer that accepts TCP immediately still
		// times out at m_nReadWriteMs rather than m_nConnectMs + m_nReadWriteMs.
		curl_easy_setopt(pEasy, CURLOPT_LOW_SPEED_LIMIT, 1L);
		curl_easy_setopt(pEasy, CURLOPT_LOW_SPEED_TIME, (nReadWriteMs + 999L) / 1000L);
	}
	curl_easy_setopt(pEasy, CURLOPT_USERAGENT, HTTP_USER_AGENT);
	curl_easy_setopt(pEasy, CURLOPT_ERRORBUFFER, szErrorBuf);
	curl_easy_setopt(pEasy, CURLOPT_WRITEFUNCTION, &HTTP_WriteCallback);
	curl_easy_setopt(pEasy, CURLOPT_WRITEDATA, &writeCtx);

	if (pszContentType)
	{
		std::string svContentTypeHeader("Content-Type: ");
		svContentTypeHeader += pszContentType;
		pHeaders = curl_slist_append(pHeaders, svContentTypeHeader.c_str());
		// Suppress 'Expect: 100-continue' so POSTs never stall waiting for 100.
		pHeaders = curl_slist_append(pHeaders, "Expect:");
		curl_easy_setopt(pEasy, CURLOPT_HTTPHEADER, pHeaders);

		curl_easy_setopt(pEasy, CURLOPT_POSTFIELDS, svBody.empty() ? "" : svBody.data());
		curl_easy_setopt(pEasy, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(svBody.size()));

		if (_stricmp(pszMethod, "POST") != 0)
			curl_easy_setopt(pEasy, CURLOPT_CUSTOMREQUEST, pszMethod);
	}
	else if (_stricmp(pszMethod, "GET") == 0)
	{
		curl_easy_setopt(pEasy, CURLOPT_HTTPGET, 1L);
	}
	else
	{
		curl_easy_setopt(pEasy, CURLOPT_CUSTOMREQUEST, pszMethod);
	}

	const CURLcode result = curl_easy_perform(pEasy);

	if (writeCtx.m_bTooLarge)
	{
		response.m_nStatus = 0;
		response.m_svBody.clear();
		response.m_svError = "response too large";
	}
	else if (result != CURLE_OK)
	{
		long nOsErrno = 0;
		curl_easy_getinfo(pEasy, CURLINFO_OS_ERRNO, &nOsErrno);

		response.m_nStatus = 0;
		response.m_svBody.clear();

		const char* const pszDetail = szErrorBuf[0] ? szErrorBuf : curl_easy_strerror(result);
		if (result == CURLE_COULDNT_CONNECT)
		{
			response.m_svError = "could not connect";
			if (pszDetail && pszDetail[0])
			{
				response.m_svError += ": ";
				response.m_svError += pszDetail;
			}
		}
		else
		{
			response.m_svError = pszDetail ? pszDetail : "HTTP request failed";
		}

		if (nOsErrno != 0)
			response.m_svError += " (WSA error " + std::to_string(nOsErrno) + ")";
	}
	else
	{
		long nStatus = 0;
		curl_easy_getinfo(pEasy, CURLINFO_RESPONSE_CODE, &nStatus);

		if (nStatus < 100 || nStatus > 999)
		{
			response.m_nStatus = 0;
			response.m_svBody.clear();
			response.m_svError = "malformed status code";
		}
		else
		{
			response.m_nStatus = static_cast<int>(nStatus);
		}
	}

	if (pHeaders)
		curl_slist_free_all(pHeaders);

	curl_easy_cleanup(pEasy);
}
