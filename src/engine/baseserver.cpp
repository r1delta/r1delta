//=============================================================================//
//
// Purpose: Native server connectionless packets and split-screen links.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/baseserver.h"
#include "engine/baseclient.h"
#include "engine/server/sv_server.h"
#include "engine/net_chan.h"
#include "engine/sv_ipratelimit.h"
#include "security/guard.h"
#include "security/datagram_policy.h"
#include "inetchannel.h"
#include "engine/maxplayers.h"
#include "engine/host_transition_trace.h"

static constexpr const char* SEC_GUARD_CONNECT_ID = "connect_platform_id";
static constexpr const char* SEC_GUARD_CONNECT_DUP = "connect_duplicate";
static CSecConnectDuplicateFilter s_ConnectDuplicateFilter;
static bool(*CBaseServer__ProcessConnectionlessPacket)(CBaseServer*, netpacket_t*);


static bool SV_IsClientAddress(const netadr_t& from)
{
	if (!g_pSvClientSlots || !g_pnSvClientSlotCount)
		return false;
	const int nClients = std::min(SV_GetClientCount(), MaxPlayers_GetServerSlotCount());
	for (int i = 0; i < nClients; ++i)
	{
		IClient* const pClient = SV_GetClient(i);
		if (!pClient->IsConnected())
			continue;
		const INetChannel* const pChannel = pClient->GetNetChannel();
		if (pChannel && pChannel->GetRemoteAddress().CompareAdr(from))
			return true;
	}
	return false;
}

bool CBaseServer::ProcessConnectionlessPacket(CBaseServer* const pServer, netpacket_t* pPacket)
{
	const uint8* const pData = pPacket->data;
	const size_t nSize = pPacket->size > 0 ? static_cast<size_t>(pPacket->size) : 0;
	const int nType = Sec_ConnectionlessType(pData, nSize);
	if (nType == C2S_CONNECT)
	{
		if (!Sec_GuardDisabled(SEC_GUARD_CONNECT_ID))
		{
			char szId[CONNECT_STRING_BUFFER] = {};
			if (!Sec_ReadConnectPlatformUserId(pData, nSize, szId, sizeof(szId)) || !Sec_IsValidPlatformUserId(szId))
			{
				Sec_Refused(SEC_GUARD_CONNECT_ID, "C2S_CONNECT with platform user id \"%.32s\" (std::stoull would throw)", szId);
				return true;
			}
		}
		if (!Sec_GuardDisabled(SEC_GUARD_CONNECT_DUP)
			&& s_ConnectDuplicateFilter.IsDuplicate(pPacket->from, pPacket->received, pData, nSize))
		{
			Sec_Refused(SEC_GUARD_CONNECT_DUP, "duplicate same-frame C2S_CONNECT dropped (%zu bytes)", nSize);
			return true;
		}
	}

	const bool bProfileConnect = nType == C2S_CONNECT && HostTransition_ProfileEnabled();
	if (bProfileConnect)
		HostTransition_ProfileMark("connect-request-begin");

	const bool bClientAck = nType == C2S_DATABLOCK_ACK && SV_IsClientAddress(pPacket->from);
	const bool bWasClientAck = g_bConnectionlessClientAck;
	g_bConnectionlessClientAck = bClientAck;
	const bool bResult = CBaseServer__ProcessConnectionlessPacket(pServer, pPacket);
	g_bConnectionlessClientAck = bWasClientAck;

	if (bProfileConnect)
		HostTransition_ProfileMark(bResult ? "connect-request-end (handled)" : "connect-request-end");
	return bResult;
}


ON_DLL_LOAD("engine.dll", VSecConnectionlessBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x6F3C0, "83 3D 91 A1 5E 02 02 0F 9D C0 C3");
});
DECLARE_HOOK(VSecConnectionless_CBaseServer__ProcessConnectionlessPacket, "engine.dll + 0x134F30 : 48 89 54 24 10 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57", &CBaseServer__ProcessConnectionlessPacket, static_cast<decltype(CBaseServer__ProcessConnectionlessPacket)>(&CBaseServer::ProcessConnectionlessPacket));

void CBaseServer::UpdateSplitScreenLinks()
{
	CBaseServer__UpdateSplitScreenLinks(this);
}

ON_DLL_LOAD("engine.dll", VBaseServerSplitScreenBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x13AF50, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55").GetPtr(CBaseServer__UpdateSplitScreenLinks);
	g_pServer = g_EngineDll.Offset(0x2659550).RCast<CBaseServer*>();
	LogFunAdr("CBaseServer::UpdateSplitScreenLinks", CBaseServer__UpdateSplitScreenLinks);
	LogVarAdr("sv", g_pServer);
});
