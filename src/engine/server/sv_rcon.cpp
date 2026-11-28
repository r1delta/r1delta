//=============================================================================//
//
// Purpose: Native CRConServer bindings and SDK listener admission.
//
// CSocketCreator owns TCP socket creation; CServerRemoteAccess owns request
// parsing, AUTH responses, value lookups and authenticated listener state.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/server/sv_rcon.h"

#pragma comment(lib, "Ws2_32.lib")



//-----------------------------------------------------------------------------
// Purpose: port a socket is bound to, 0 if it is not a bound TCP socket
//-----------------------------------------------------------------------------
static int SV_RCon_GetBoundTcpPort(const SOCKET hSocket)
{
	int nType = 0;
	int nTypeLen = sizeof(nType);

	if (getsockopt(hSocket, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&nType), &nTypeLen) == SOCKET_ERROR || nType != SOCK_STREAM)
		return 0;

	sockaddr_storage address{};
	int nAddressLen = sizeof(address);

	if (getsockname(hSocket, reinterpret_cast<sockaddr*>(&address), &nAddressLen) == SOCKET_ERROR)
		return 0;

	if (address.ss_family == AF_INET6)
		return ntohs(reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port);

	if (address.ss_family == AF_INET)
		return ntohs(reinterpret_cast<const sockaddr_in*>(&address)->sin_port);

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: opens the RCON listener on 'nPort' unless it already listens there
//-----------------------------------------------------------------------------
bool SV_RCon_EnsureListener(const int nPort, int& nWSAError)
{
	nWSAError = 0;
	CSocketCreator* const pCreator = g_pRConServer->GetSocketCreator();

	if (pCreator->ListenSocket() != INVALID_SOCKET && SV_RCon_GetBoundTcpPort(pCreator->ListenSocket()) == nPort)
		return true;

	netadr_t address{};
	address.port = htons(static_cast<USHORT>(nPort));

	if (pCreator->CreateListenSocket(&address))
		return true;

	nWSAError = WSAGetLastError();
	return false;
}

bool CRConServer::HandleFailedRconAuth(const netadr_t& address)
{
	return CRConServer__HandleFailedRconAuth(this, &address);
}


///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSV_RConBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x158BD0, "48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 40 48 C7 40 B8 FE FF FF FF").GetPtr(CRConServer__HandleFailedRconAuth);

	g_pRConServer = g_EngineDll.Offset(0x6D46D0).RCast<CRConServer*>();
	g_pRConRequestAddress = g_EngineDll.Offset(0x29A19C0).RCast<const netadr_t*>();

	LogFunAdr("CRConServer::HandleFailedRconAuth", CRConServer__HandleFailedRconAuth);
	LogVarAdr("g_pRConRequestAddress", g_pRConRequestAddress);
	LogVarAdr("g_pRConServer", g_pRConServer);
});


