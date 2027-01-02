//=============================================================================//
//
// Purpose: Remote access requests, authentication and administrative values.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "common/timeconstants.h"
#include "tier0/icommandline.h"
#include "tier1/cvar.h"
#include "security/guard.h"
#include "security/command_policy.h"
#include "engine/sv_remoteaccess.h"
#include "engine/server/sv_rcon.h"
#include "engine/sv_filter.h"
#include "engine/playlists.h"
#include "engine/net_ws.h"
#include "networksystem/p2p/p2p_server.h"
#include <chrono>
#include <map>

// Request id an AUTH response carries when the password was wrong.
constexpr int RCON_AUTH_FAILED_ID = -1;

template <>
int CUtlLinkedList<CServerRemoteAccess::DataResponse_t, int>::AddToTail()
{
	return CUtlLinkedList_DataResponse__AddToTail(this);
}


constexpr size_t NETADR_IP_SIZE = sizeof(netadr_t::ip);


static constexpr const char* SEC_RCON_UNAUTH_TYPES = "rcon_unauth_types";
static constexpr const char* SEC_RCON_AUTH_PER_PACKET = "rcon_auth_per_packet";
static constexpr const char* SEC_RCON_AUTH_LIMIT = "rcon_auth_limit";

// Addresses the failure limiter banned, with the time the ban ends
// (infinity for a permanent ban). Main thread.
static std::map<std::array<uint8, NETADR_IP_SIZE>, double> s_RConBannedUntil;
//-----------------------------------------------------------------------------
// Purpose: appends an int to a response the way the engine's responders do
//-----------------------------------------------------------------------------
static void SV_RCon_PutInt(CUtlBuffer* const pResponse, const int nValue)
{
	if (pResponse->IsText())
		CUtlBuffer::Printf(pResponse, "%d", nValue);
	else
		CUtlBuffer::PutInt(pResponse, nValue);
}

static double SV_RCon_Now(void)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static std::array<uint8, NETADR_IP_SIZE> SV_RCon_RequestIp(void)
{
	std::array<uint8, NETADR_IP_SIZE> ip;
	memcpy(ip.data(), g_pRConRequestAddress->ip, ip.size());
	return ip;
}

//-----------------------------------------------------------------------------
// Purpose: true while the failure limiter's ban of the requesting address runs
//-----------------------------------------------------------------------------
static bool SV_RCon_IsRequestAddressBanned(void)
{
	const auto it = s_RConBannedUntil.find(SV_RCon_RequestIp());

	if (it == s_RConBannedUntil.end())
		return false;

	if (SV_RCon_Now() < it->second)
		return true;

	s_RConBannedUntil.erase(it);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: counts a failed AUTH with the engine's limiter; past its limits
//          the address is banned for sv_rcon_banpenalty minutes (0: until
//          the server restarts)
//-----------------------------------------------------------------------------
static void SV_RCon_RecordFailure(CRConServer* const pNetworkListener)
{
	if (Sec_GuardDisabled(SEC_RCON_AUTH_LIMIT) || !pNetworkListener->HandleFailedRconAuth(*g_pRConRequestAddress))
		return;

	const ConVar* const pPenalty = g_pCVar->FindVar("sv_rcon_banpenalty");
	const float flMinutes = pPenalty ? pPenalty->GetFloat() : 0.0f;

	s_RConBannedUntil[SV_RCon_RequestIp()] = flMinutes > 0.0f
		? SV_RCon_Now() + flMinutes * SECONDS_PER_MINUTE
		: std::numeric_limits<double>::infinity();

	Sec_Refused(SEC_RCON_AUTH_LIMIT, "address banned after repeated authentication failures (%.0f minutes)", flMinutes);
}

//-----------------------------------------------------------------------------
// Purpose: checks an AUTH request's password, records the listener's state
//          and queues the SERVERDATA_AUTH_RESPONSE
//-----------------------------------------------------------------------------
static void SV_RCon_Authenticate(CServerRemoteAccess* const pRemoteAccess, CRConServer* const pNetworkListener,
	const int nListener, const int nRequestId, const char* const pszPassword)
{
	const ConVar* const pRConPassword = g_pCVar->FindVar("rcon_password");
	const char* const pszExpected = pRConPassword ? pRConPassword->GetString() : "";

	const bool bBanned = !Sec_GuardDisabled(SEC_RCON_AUTH_LIMIT) && SV_RCon_IsRequestAddressBanned();

	if (bBanned)
		Sec_Refused(SEC_RCON_AUTH_LIMIT, "authentication from a banned address");

	// As in Source: no password set means nobody can authenticate.
	const bool bAuthenticated = !bBanned && *pszExpected && SecRCon_PasswordMatches(pszPassword, pszExpected);

	pRemoteAccess->m_ListenerIDs[nListener].authenticated = bAuthenticated;

	if (!bAuthenticated && !bBanned)
		SV_RCon_RecordFailure(pNetworkListener);

	const int nResponse = pRemoteAccess->m_ResponsePackets.AddToTail();

	if (nResponse < 0)
	{
		Warning(eDLL_T::NETCON, "RCON: failed to queue the authentication response for listener %d\n", nListener);
		return;
	}

	CServerRemoteAccess::DataResponse_t& response = pRemoteAccess->m_ResponsePackets[nResponse];
	response.responderID = nListener;
	CUtlBuffer* const pResponse = &response.packet;
	SV_RCon_PutInt(pResponse, bAuthenticated ? nRequestId : RCON_AUTH_FAILED_ID);
	SV_RCon_PutInt(pResponse, SERVERDATA_AUTH_RESPONSE);
	CUtlBuffer::PutString(pResponse, "");
	CUtlBuffer::PutString(pResponse, "");

	DevMsg(eDLL_T::NETCON, "RCON: listener %d authentication %s\n", nListener, bAuthenticated ? "succeeded" : "failed");
}

//-----------------------------------------------------------------------------
// Purpose: parses the requests of an RCON packet, answers AUTH requests,
//          drops what the hardening refuses and hands every other run of
//          requests to the engine
// Input  : *pNetworkListener - the RCON server the data came from
//          nListener - connection the data came from
//          *pData, nDataLen - the packet without its length field
//-----------------------------------------------------------------------------
void CServerRemoteAccess::WriteDataRequest(CRConServer* pNetworkListener,
	int nListener, const void* pData, int nDataLen)
{
	const char* const pBytes = static_cast<const char*>(pData);
	const bool bEnforceUnauthTypes = !Sec_GuardDisabled(SEC_RCON_UNAUTH_TYPES);
	const bool bEnforceAuthPerPacket = !Sec_GuardDisabled(SEC_RCON_AUTH_PER_PACKET);

	std::vector<RConRequest_t> requests;
	SecRCon_SplitRequests(pBytes, nDataLen, requests);

	int nRunStart = 0;
	bool bAuthSeen = false;

	const auto flushRun = [&](const int nEnd)
	{
		if (nEnd > nRunStart)
			CServerRemoteAccess__WriteDataRequest(this, pNetworkListener, nListener, pBytes + nRunStart, nEnd - nRunStart);
	};

	for (const RConRequest_t& request : requests)
	{
		const bool bAuthenticated = m_ListenerIDs[nListener].authenticated;
		const ERConAction eAction = SecRCon_Classify(request.m_nType, bAuthenticated, bAuthSeen, bEnforceUnauthTypes, bEnforceAuthPerPacket);

		switch (eAction)
		{
		case ERConAction::FORWARD:
			continue;
		case ERConAction::AUTHENTICATE:
			flushRun(request.m_nOffset);
			m_iBytesReceived += request.m_nEnd - request.m_nOffset;
			SV_RCon_Authenticate(this, pNetworkListener, nListener, request.m_nId, pBytes + request.m_nOffset + RCON_REQUEST_HEADER_SIZE);
			bAuthSeen = true;
			nRunStart = request.m_nEnd;
			continue;
		case ERConAction::DROP:
			flushRun(request.m_nOffset);
			Sec_Refused(SEC_RCON_UNAUTH_TYPES, "request type %d from an unauthenticated listener", request.m_nType);
			nRunStart = request.m_nEnd;
			continue;
		case ERConAction::DROP_REST:
			flushRun(request.m_nOffset);
			Sec_Refused(SEC_RCON_AUTH_PER_PACKET, "second authentication request in one packet");
			return;
		}
	}

	flushRun(nDataLen);
}
//-----------------------------------------------------------------------------
// Purpose: name of the active playlist: the one the engine selected, then the
//          'playlist' and 'launchplaylist' variables, then +launchplaylist
// Output : the name, or nullptr when there is none
//-----------------------------------------------------------------------------
static const char* SV_RCon_GetCurrentPlaylist(void)
{
	// 'launchplaylist' is a command in this engine, so the selection is only
	// recorded in Playlist_SetPlaylist's buffer.
	if (*g_pszCurrentPlaylist)
		return g_pszCurrentPlaylist;

	for (const char* const pszName : { "playlist", "launchplaylist" })
	{
		const ConVar* const pVar = g_pCVar->FindVar(pszName);

		if (pVar && *pVar->GetString())
			return pVar->GetString();
	}

	const char* const pszLaunchPlaylist = CommandLine()->ParmValue("+launchplaylist", static_cast<const char*>(nullptr));
	return (pszLaunchPlaylist && *pszLaunchPlaylist) ? pszLaunchPlaylist : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: write a string or an int value and the terminator the way the
//          engine's own lookups do
//-----------------------------------------------------------------------------
static void SV_RCon_PutValue(CUtlBuffer* const pValue, const char* const pszValue)
{
	CUtlBuffer::PutString(pValue, pszValue);
	CUtlBuffer::PutChar(pValue, '\0');
}

static void SV_RCon_PutValue(CUtlBuffer* const pValue, const int nValue)
{
	if (pValue->IsText())
		CUtlBuffer::Printf(pValue, "%d", nValue);
	else
		CUtlBuffer::PutInt(pValue, nValue);

	CUtlBuffer::PutChar(pValue, '\0');
}

//-----------------------------------------------------------------------------
// Purpose: answers 'launchplaylist' and the dedicated server's 'maxplayers',
//          everything else goes to the engine
// Input  : *pszVariable - the requested value's name
//          *pValue - response buffer
// Output : true if the value was written
//-----------------------------------------------------------------------------
bool CServerRemoteAccess::LookupStringValue(const char* pszVariable, CUtlBuffer* pValue)
{
	// AdminServer's IP Address field predates NAT and expects the address
	// clients use. When the master server has validated the public mapping as
	// open or punchable, show that instead of the local interface address.
	if (!_stricmp(pszVariable, "ipaddress"))
	{
		std::string svAddress = p2p::ServerPublicAddress();
		if (svAddress.empty())
		{
			const std::string svLocal = NET_GetLocalIPv4String();
			const int nPort = NET_GetBoundServerPort();
			if (!svLocal.empty() && nPort > 0)
				svAddress = svLocal + ":" + std::to_string(nPort);
		}
		if (!svAddress.empty())
		{
			SV_RCon_PutValue(pValue, svAddress.c_str());
			return true;
		}
	}

	if (!_stricmp(pszVariable, "launchplaylist"))
	{
		const char* const pszPlaylist = SV_RCon_GetCurrentPlaylist();

		if (!pszPlaylist)
			return false;

		SV_RCon_PutValue(pValue, pszPlaylist);
		return true;
	}

	// The engine answers with the server's current client limit; a dedicated
	// server is sized by its playlist, which is what host tooling expects.
	// Same encoding as the engine's answer.
	if (IsDedicated() && !_stricmp(pszVariable, "maxplayers") && *g_ppCurrentPlaylist)
	{
		SV_RCon_PutValue(pValue, Playlist_GetMaxPlayers());
		return true;
	}

	return CServerRemoteAccess__LookupStringValue(this, pszVariable, pValue);
}

void CServerRemoteAccess::GetUserBanList(CUtlBuffer* const pValue)
{
	BanList_PruneExpired();
	int nIndex = 1;
	for (int i = 0; i < g_pUserFilters->Count(); i++)
	{
		const UserFilter_t& filter = (*g_pUserFilters)[i];
		char szId[64];
		BanList_FormatUserId(filter, szId, sizeof(szId));
		CUtlBuffer::Printf(pValue, "%i %s : %.3f min\n", nIndex++, szId, filter.m_flBanTime);
	}
	for (int i = 0; i < g_pIPFilters->Count(); i++)
	{
		const IPFilter_t& filter = (*g_pIPFilters)[i];
		char szAddress[INET_ADDRSTRLEN];
		BanList_FormatIPv4(filter.m_nCompare, szAddress, sizeof(szAddress));
		CUtlBuffer::Printf(pValue, "%i %s : %.3f min\n", nIndex++, szAddress, filter.m_flBanTime);
	}
	CUtlBuffer::PutChar(pValue, '\0');
}

ON_DLL_LOAD("engine.dll", VSV_RemoteAccessBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x15BBC0, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(CUtlLinkedList_DataResponse__AddToTail);
	LogFunAdr("CUtlLinkedList<CServerRemoteAccess::DataResponse_t>::AddToTail", CUtlLinkedList_DataResponse__AddToTail);
});

DECLARE_HOOK(VSV_RCon_CServerRemoteAccess__WriteDataRequest, "engine.dll + 0x15A0D0 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D A8 A8 F8 FF FF", &CServerRemoteAccess__WriteDataRequest, static_cast<void(CServerRemoteAccess::*)(CRConServer*, int, const void*, int)>(&CServerRemoteAccess::WriteDataRequest));

DECLARE_HOOK(VSV_RCon_CServerRemoteAccess__LookupStringValue, "engine.dll + 0x15AFE0 : 48 89 5C 24 08 57 48 81 EC 70 02 00 00 48 8B DA 49 8B F8", &CServerRemoteAccess__LookupStringValue, &CServerRemoteAccess::LookupStringValue);

DECLARE_HOOK(VSV_BanList_CServerRemoteAccess__GetUserBanList, "engine.dll + 0x15B350 : 48 89 5C 24 18 48 89 6C 24 20 57 48 83 EC 40 44 8B 05 ?? ?? ?? ?? 33 FF", &CServerRemoteAccess__GetUserBanList, &CServerRemoteAccess::GetUserBanList);
