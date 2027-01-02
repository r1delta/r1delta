//=============================================================================//
//
// Purpose: The P2P layer under engine.dll's Winsock calls.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cvar.h"
#include "engine/baseserver.h"
#include "engine/net_ws.h"
#include "eossdk/eos_network.h"
#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_socket.h"

#include <unordered_map>

// Control packets read per recvfrom call before the call reports an empty
// socket, so a stream of them cannot stall the engine's receive loop.
static constexpr int P2P_MAX_CONTROL_PER_RECV = 64;

using SendToFn = int(WSAAPI*)(SOCKET, const char*, int, int, const sockaddr*, int);
using CloseSocketFn = int(WSAAPI*)(SOCKET);

// WSOCK32.dll's own functions (what engine.dll's slots held).
static SendToFn s_pfnSendTo = nullptr;
static CloseSocketFn s_pfnCloseSocket = nullptr;
static NetRecvFromFn s_pfnRecvFrom = nullptr;
static void** s_pSendToImportSlot = nullptr;
static void** s_pCloseSocketImportSlot = nullptr;
static bool s_bSocketImportsEnabled = false;

static const ConVar* s_pHostPort = nullptr;
static const ConVar* s_pClientPort = nullptr;

static std::mutex s_SocketRouteMutex;
static std::unordered_map<SOCKET, p2p::Route> s_SocketRoutes;

namespace p2p
{

// Use actual bound socket ports after the engine's port fallback, with the
// requested convar ports only while the corresponding socket is not open.
uint16 EngineHostPort()
{
	if (const int nPort = NET_GetOpenSocketPort(NS_SERVER))
		return static_cast<uint16>(nPort);

	return s_pHostPort ? static_cast<uint16>(s_pHostPort->GetInt()) : 0;
}

uint16 EngineClientPort()
{
	if (const int nPort = NET_GetOpenSocketPort(NS_CLIENT))
		return static_cast<uint16>(nPort);

	return s_pClientPort ? static_cast<uint16>(s_pClientPort->GetInt()) : 0;
}

bool IsServerRunning()
{
	if (IsDedicated())
		return true;

	return g_pServer && g_pServer->GetState() > ss_dead;
}

} // namespace p2p

//-----------------------------------------------------------------------------
// Purpose: local port of a socket, 0 while unbound
//-----------------------------------------------------------------------------
static uint16 P2P_GetLocalSocketPort(const SOCKET hSocket)
{
	sockaddr_storage addr{};
	int nAddrLength = sizeof(addr);

	if (getsockname(hSocket, reinterpret_cast<sockaddr*>(&addr), &nAddrLength) == SOCKET_ERROR)
		return 0;

	if (addr.ss_family == AF_INET)
		return ntohs(reinterpret_cast<const sockaddr_in*>(&addr)->sin_port);

	if (addr.ss_family == AF_INET6)
		return ntohs(reinterpret_cast<const sockaddr_in6*>(&addr)->sin6_port);

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: the route of a socket: client (clientport), server (hostport) or
//          unknown; cached once the socket has a game port
//-----------------------------------------------------------------------------
static p2p::Route P2P_DetermineSocketRoute(const SOCKET hSocket)
{
	{
		std::lock_guard lock(s_SocketRouteMutex);
		const auto it = s_SocketRoutes.find(hSocket);
		if (it != s_SocketRoutes.end())
			return it->second;
	}

	const uint16 nPort = P2P_GetLocalSocketPort(hSocket);
	if (nPort == 0)
		return p2p::Route::Unknown;

	const uint16 nClientPort = p2p::EngineClientPort();
	const uint16 nHostPort = p2p::EngineHostPort();

	p2p::Route route = p2p::Route::Unknown;
	if (nClientPort && nPort == nClientPort)
		route = p2p::Route::Client;
	else if (nHostPort && nPort == nHostPort)
		route = p2p::Route::Server;

	// An unbound socket can be observed before its game port is assigned;
	// only a game socket's classification is frozen.
	if (route != p2p::Route::Unknown)
	{
		std::lock_guard lock(s_SocketRouteMutex);
		s_SocketRoutes[hSocket] = route;
	}
	return route;
}

//-----------------------------------------------------------------------------
// Purpose: engine.dll's sendto: overlay (3ffd::) and EOS (3ffe::) peers go
//          through their transports, everything else to Winsock
//-----------------------------------------------------------------------------
DECLARE_HOOK(VP2PSocket_SendToImport, "engine.dll",
	HookSys::Import(&s_pSendToImportSlot, &s_pfnSendTo,
	[](SOCKET hSocket, const char* pBuffer, int nLength, int nFlags, const sockaddr* pTo, int nToLength) -> int
{
	int nResult = 0;

	// iroh / tailcat / TURN peers live in 3ffd::/16.
	if (p2p::HandleSendTo(pBuffer, nLength, pTo, nToLength, &nResult))
		return nResult;

	if (pTo && pTo->sa_family == AF_INET6 && nToLength >= static_cast<int>(sizeof(sockaddr_in6)) &&
		p2p::IsEosFakeAddress(reinterpret_cast<const uint8*>(&reinterpret_cast<const sockaddr_in6*>(pTo)->sin6_addr)) &&
		eos::HandleEngineSendTo(hSocket, P2P_DetermineSocketRoute(hSocket), pBuffer, nLength, pTo, nToLength, &nResult))
	{
		return nResult;
	}

	return s_pfnSendTo(hSocket, pBuffer, nLength, nFlags, pTo, nToLength);
	}),
	[] { return s_bSocketImportsEnabled; });

//-----------------------------------------------------------------------------
// Purpose: engine.dll's recvfrom on the game sockets: datagrams queued by the
//          overlays and the route prober, then EOS, then the socket; R1NX
//          control packets never reach the engine
//-----------------------------------------------------------------------------
int WSAAPI P2P_RecvFrom(SOCKET hSocket, char* pBuffer, int nLength, int nFlags, sockaddr* pFrom, int* pFromLength)
{
	const p2p::Route route = P2P_DetermineSocketRoute(hSocket);

	if (route == p2p::Route::Unknown || !pBuffer || nLength <= 0 ||
		(pFrom && (!pFromLength || *pFromLength < static_cast<int>(sizeof(sockaddr_in)))))
	{
		return s_pfnRecvFrom(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);
	}

	p2p::NoteEngineSocket(hSocket, route);

	int nResult = 0;
	if (p2p::PopQueued(route, pBuffer, nLength, pFrom, pFromLength, &nResult))
		return nResult;

	if (eos::PopEngineDatagram(route, pBuffer, nLength, pFrom, pFromLength, &nResult))
		return nResult;

	// After consuming a control packet keep reading while more data is
	// queued; the zero-timeout select never blocks, even on a blocking socket.
	const int nFromLengthIn = pFromLength ? *pFromLength : 0;
	for (int nConsumed = 0; nConsumed < P2P_MAX_CONTROL_PER_RECV; ++nConsumed)
	{
		if (pFromLength)
			*pFromLength = nFromLengthIn;

		const int nReceived = s_pfnRecvFrom(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);

		if (nReceived <= 0 || !p2p::ConsumeUdpControl(hSocket, route, reinterpret_cast<const uint8*>(pBuffer), nReceived,
			pFrom, pFromLength ? *pFromLength : 0))
		{
			return nReceived;
		}

		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(hSocket, &readSet);
		timeval noWait{ 0, 0 };
		if (select(0, &readSet, nullptr, nullptr, &noWait) <= 0)
			break;
	}

	WSASetLastError(WSAEWOULDBLOCK);
	return SOCKET_ERROR;
}

//-----------------------------------------------------------------------------
// Purpose: engine.dll's closesocket: forgets the socket's route
//-----------------------------------------------------------------------------
DECLARE_HOOK(VP2PSocket_CloseSocketImport, "engine.dll",
	HookSys::Import(&s_pCloseSocketImportSlot, &s_pfnCloseSocket,
	[](SOCKET hSocket) -> int
{
	{
		std::lock_guard lock(s_SocketRouteMutex);
		s_SocketRoutes.erase(hSocket);
	}
	p2p::ForgetSocket(hSocket);
	return s_pfnCloseSocket(hSocket);
	}),
	[] { return s_bSocketImportsEnabled; });

//-----------------------------------------------------------------------------
// Purpose: checks that an import slot holds the WSOCK32.dll export
//-----------------------------------------------------------------------------
static void P2P_CheckImportSlot(const CMemory& slot, const HMODULE hWinsock, const char* const pszName)
{
	const FARPROC pExport = hWinsock ? GetProcAddress(hWinsock, pszName) : nullptr;
	const uintp nBound = *slot.RCast<const uintp*>();

	if (!pExport || nBound != reinterpret_cast<uintp>(pExport))
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "engine.dll import slot at +0x%llX is not wsock32!%s (holds %p, %s is %p)\n",
			static_cast<unsigned long long>(g_EngineDll.GetRVA(slot.GetPtr())), pszName, reinterpret_cast<void*>(nBound),
			pszName, reinterpret_cast<void*>(pExport));
	}
}

namespace p2p
{

int SendToRaw(SOCKET hSocket, const char* pBuffer, int nLength, int nFlags, const sockaddr* pTo, int nToLength)
{
	int nResult = 0;

	if (p2p::HandleSendTo(pBuffer, nLength, pTo, nToLength, &nResult))
		return nResult;

	if (pTo && pTo->sa_family == AF_INET6 && nToLength >= static_cast<int>(sizeof(sockaddr_in6)) &&
		p2p::IsEosFakeAddress(reinterpret_cast<const uint8*>(&reinterpret_cast<const sockaddr_in6*>(pTo)->sin6_addr)) &&
		eos::HandleEngineSendTo(hSocket, P2P_DetermineSocketRoute(hSocket), pBuffer, nLength, pTo, nToLength, &nResult))
	{
		return nResult;
	}

	const SendToFn pfnSend = s_pfnSendTo;
	return pfnSend ? pfnSend(hSocket, pBuffer, nLength, nFlags, pTo, nToLength)
		: ::sendto(hSocket, pBuffer, nLength, nFlags, pTo, nToLength);
}

void Socket_Init()
{
	if (s_pfnSendTo)
		return;

	s_pHostPort = g_pCVar->FindVar("hostport");
	s_pClientPort = g_pCVar->FindVar("clientport");

	const HMODULE hWinsock = GetModuleHandleA("wsock32.dll");
	P2P_CheckImportSlot(g_pSendToImport, hWinsock, "sendto");
	P2P_CheckImportSlot(g_pCloseSocketImport, hWinsock, "closesocket");

	s_pfnRecvFrom = reinterpret_cast<NetRecvFromFn>(GetProcAddress(hWinsock, "recvfrom"));
	if (!s_pfnRecvFrom)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "wsock32.dll does not export recvfrom\n");
		return;
	}

	// The originals are known before the slots change, so a call racing the
	// swap on another thread never forwards to null.
	s_pfnSendTo = reinterpret_cast<SendToFn>(GetProcAddress(hWinsock, "sendto"));
	s_pfnCloseSocket = reinterpret_cast<CloseSocketFn>(GetProcAddress(hWinsock, "closesocket"));

	s_pSendToImportSlot = g_pSendToImport.RCast<void**>();
	s_pCloseSocketImportSlot = g_pCloseSocketImport.RCast<void**>();
	s_bSocketImportsEnabled = true;
	HookSys::RefreshHook("VP2PSocket_SendToImport");
	HookSys::RefreshHook("VP2PSocket_CloseSocketImport");
	NET_SetRecvFromHandler(&P2P_RecvFrom);
}

} // namespace p2p

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VP2PSocketBindings, [](CModule&)
{
	g_pSendToImport = g_EngineDll.Offset(0x4D58D0);
	g_pCloseSocketImport = g_EngineDll.Offset(0x4D5888);
	s_pSendToImportSlot = nullptr;
	s_pCloseSocketImportSlot = nullptr;
	s_bSocketImportsEnabled = false;
	s_pfnSendTo = nullptr;
	s_pfnCloseSocket = nullptr;
	s_pfnRecvFrom = nullptr;

	LogVarAdr("sendto import", g_pSendToImport.RCast<void*>());
	LogVarAdr("closesocket import", g_pCloseSocketImport.RCast<void*>());
});

ON_DLL_UNLOAD("engine.dll", VP2PSocketCleanup, [](CModule&)
{
	// The declarative import hooks restore their slots before cleanup.
	s_bSocketImportsEnabled = false;
	s_pSendToImportSlot = nullptr;
	s_pCloseSocketImportSlot = nullptr;
	NET_SetRecvFromHandler(nullptr);
	s_pfnSendTo = nullptr;
	s_pfnCloseSocket = nullptr;
});

