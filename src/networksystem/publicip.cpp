//=============================================================================//
//
// Purpose: The machine's public IPv4 address as seen from the internet.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/httpclient.h"
#include "networksystem/publicip.h"

static constexpr HttpTimeouts_t PUBLICIP_TIMEOUTS = { 2000, 1000 };
static constexpr const char* PUBLICIP_WHITESPACE = " \t\n\r";

//-----------------------------------------------------------------------------
// Purpose: queries the address services once
//-----------------------------------------------------------------------------
static std::string NET_QueryPublicIPv4()
{
	static const char* const s_pszHosts[] = { "checkip.amazonaws.com", "eth0.me", "api.ipify.org" };

	for (const char* const pszHost : s_pszHosts)
	{
		HttpResponse_t response;
		HTTP_Request(pszHost, "GET", "/", nullptr, std::string(), PUBLICIP_TIMEOUTS, response);

		if (response.m_nStatus != HTTP_STATUS_OK)
			continue;

		const size_t nStart = response.m_svBody.find_first_not_of(PUBLICIP_WHITESPACE);
		if (nStart == std::string::npos)
			continue;

		const size_t nEnd = response.m_svBody.find_last_not_of(PUBLICIP_WHITESPACE);
		return response.m_svBody.substr(nStart, nEnd - nStart + 1);
	}

	return "0.0.0.0";
}

std::string NET_GetPublicIPv4(void)
{
	// Thread-safe one-time initialization.
	static const std::string s_svPublicIp = NET_QueryPublicIPv4();
	return s_svPublicIp;
}
