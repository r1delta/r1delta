//=============================================================================//
//
// Purpose: The P2P layer under engine.dll's Winsock calls.
//
// engine.dll imports sendto, recvfrom and closesocket from WSOCK32.dll by
// ordinal (20, 17, 3). The P2P layer replaces the sendto and closesocket
// import slots itself; the recvfrom slot belongs to the datagram receive cap
// (engine/net_ws.cpp), which forwards to P2P_RecvFrom through
// NET_SetRecvFromHandler. Only engine.dll's calls are routed, so the EOS SDK
// and the overlay plugins keep using Winsock directly.
//
// Sockets are classified by their bound port: 'clientport' is the client
// route, 'hostport' the server route; other sockets pass through untouched.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_SOCKET_H
#define NETWORKSYSTEM_P2P_P2P_SOCKET_H

#include "tier0/platform.h"

namespace p2p
{

// Current values of the engine's 'hostport' and 'clientport' (0 before the
// cvar system is up). Any thread.
uint16 EngineHostPort();
uint16 EngineClientPort();

// True on the dedicated server and while this client runs a listen server
// (sv.m_State > 0). Any thread.
bool IsServerRunning();

// Looks up the engine port cvars and installs the sendto/closesocket import
// hooks and the recvfrom handler. Main thread, after Host_Init.
void Socket_Init();

// Routes a raw datagram through the P2P/EOS layers when pTo is an overlay
// (3ffd::) or EOS (3ffe::) address, otherwise sends directly over Winsock.
// Safe from crash-notification worker threads (direct UDP path takes no locks).
int SendToRaw(SOCKET hSocket, const char* pBuffer, int nLength, int nFlags, const sockaddr* pTo, int nToLength);

} // namespace p2p

// recvfrom of engine.dll's game sockets; installed as the handler of the
// receive cap. Returns one datagram per call like recvfrom.
int WSAAPI P2P_RecvFrom(SOCKET hSocket, char* pBuffer, int nLength, int nFlags, sockaddr* pFrom, int* pFromLength);

/* ==== WINSOCK IMPORTS ================================================================================================================================================= */
// engine.dll's import address table slots of WSOCK32.dll sendto (ordinal 20)
// and closesocket (ordinal 3).
inline CMemory g_pSendToImport;
inline CMemory g_pCloseSocketImport;

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

#endif // NETWORKSYSTEM_P2P_P2P_SOCKET_H
