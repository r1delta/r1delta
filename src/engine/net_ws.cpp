#include "core/stdafx.h"
#include <chrono>
#include "core/init.h"
#include "tier0/icommandline.h"
#include "tier1/convar.h"
#include "tier1/netadr.h"
#include "tier1/cvar.h"
#include "public/engine/maxplayers.h"
#include "engine/server/sv_rcon.h"
#include "engine/baseserver.h"
#include "security/guard.h"
#include "security/datagram_policy.h"
#include "security/bounded_lzss.h"
#include "tier1/net_compress.h"
#include "engine/net_ws.h"
#include "inetchannel.h"

// The engine's 'net_usesocketsforloopback' ConVar object.
static ConVar* g_pNetUseSocketsForLoopbackConVar;

// NET_SendPacket, from 'mov rax, [net_usesocketsforloopback.m_pParent]' to
// the following 'cmp r8d, 2': the instructions reached only for a ::1 or
// ::ffff:127.0.0.1 destination that decide between the loopback queue and
// the socket.
static CMemory g_pNetSendPacketLocalCheck;
// The static initializer that registers the 'timeout' ConVar (object at
// engine.dll+0x6D6530) starts with a 3 byte allocation ('mov ecx, 3') and
// copies the default string from the pointer slot at engine.dll+0x6D6578.
static CMemory g_pTimeoutRegistration;

// Standalone, NUL terminated strings in .rdata: the shipped default "10",
// shared by about twenty ConVar declarations, and the string "30" that the
// 'timeout' default is repointed to.
static CMemory g_pTimeoutDefaultText10;
static CMemory g_pTimeoutDefaultText30;

// Pointer slot ConVar::m_pszDefaultValue of the 'timeout' ConVar (data).
constexpr ptrdiff_t TIMEOUT_DEFAULT_SLOT_RVA = 0x6D6578;
static CMemory g_pTimeoutDefaultSlot;
// engine.dll's import address table slot of wsock32!recvfrom.
static CMemory g_pRecvFromImport;
// engine.dll's net_local_adr (engine.dll+0x2A731D8).
static netadr_t* g_pNetLocalAdr;

//=============================================================================//
//
// Purpose: Server listen port selection and the port the game socket bound.
//
// The engine opens each module's UDP socket in OpenSocketInternal; for a busy
// port NET_OpenSocket already moves up to the next free one, and
// NET_OpenSockets copies the bound server port to 'hostport'. Added here:
//  - dedicated server: the RCON TCP listener on the same port number; when it
//    cannot bind, the game socket moves on to the next port as well, and the
//    console says which port was taken instead of the requested one;
//  - the bound server port for the master server heartbeat;
//  - client: the +clientport override.
//
//=============================================================================//

constexpr int NET_DEFAULT_SERVER_PORT = 27015;
constexpr int NET_PORT_MAX = 65535;

// Game socket and RCON listener pairs tried before the server gives up.
constexpr int NET_RCON_PORT_TRY_MAX = 10;

// Offset of the rip-relative displacement (4 bytes) in 'lea rax, [rip+x]'.
constexpr ptrdiff_t LEA_RAX_DISPLACEMENT_OFFSET = 3;

static std::atomic<int> s_nBoundServerPort(0);

//-----------------------------------------------------------------------------
// Purpose: the UDP port the server's game socket is bound to, 0 if none
//-----------------------------------------------------------------------------
int NET_GetBoundServerPort(void)
{
	return s_nBoundServerPort.load(std::memory_order_acquire);
}

//-----------------------------------------------------------------------------
// Purpose: socket table entry of a module, nullptr before NET_Init sized it
//-----------------------------------------------------------------------------
static netsocket_t* NET_GetSocket(const int nModule)
{
	netsocket_t* const pSockets = g_pNetSockets ? g_pNetSockets->Base() : nullptr;
	return (pSockets && nModule >= 0 && nModule < g_pNetSockets->Count()) ? &pSockets[nModule] : nullptr;
}

// Engine-thread view of the actual bound port, after native port fallback.
int NET_GetOpenSocketPort(const int nModule)
{
	const netsocket_t* const pSocket = NET_GetSocket(nModule);
	return (pSocket && pSocket->hUDP) ? pSocket->nPort : 0;
}

static bool NET_IsValidPort(const int nPort)
{
	return nPort > 0 && nPort <= NET_PORT_MAX;
}

//-----------------------------------------------------------------------------
// Purpose: records the port of the server's game socket for other threads
//-----------------------------------------------------------------------------
static void NET_PublishBoundServerPort(void)
{
	const netsocket_t* const pSocket = NET_GetSocket(NS_SERVER);
	s_nBoundServerPort.store((pSocket && pSocket->hUDP) ? pSocket->nPort : 0, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: the port the dedicated server asks for: 'hostport', else -port,
//          +hostport, +port, else 27015
// Input  : nSetPort - the value of 'hostport'
//-----------------------------------------------------------------------------
static int NET_ResolveServerPort(const int nSetPort)
{
	if (NET_IsValidPort(nSetPort))
		return nSetPort;

	const ICommandLine* const pCommandLine = CommandLine();

	for (const char* const pszParm : { "-port", "+hostport", "+port" })
	{
		const int nPort = pCommandLine->ParmValue(pszParm, 0);

		if (NET_IsValidPort(nPort))
			return nPort;
	}

	return NET_DEFAULT_SERVER_PORT;
}

//-----------------------------------------------------------------------------
// Purpose: opens the dedicated server's game socket and the RCON listener on
//          one port number
//-----------------------------------------------------------------------------
static void NET_OpenDedicatedServerSockets(const int nSetPort, const int nDefaultPort, const char* const pszName,
	const int nProtocol, const bool bTryAny)
{
	netsocket_t* pSocket = NET_GetSocket(NS_SERVER);
	int nWSAError = 0;

	if (pSocket && pSocket->nPort)
	{
		// Still open from an earlier call; the engine keeps it.
		v_OpenSocketInternal(NS_SERVER, nSetPort, nDefaultPort, pszName, nProtocol, bTryAny);

		if (pSocket->hUDP && !SV_RCon_EnsureListener(pSocket->nPort, nWSAError))
			Warning(eDLL_T::ENGINE, "R1Delta: unable to bind RCON socket on port %d (WSA error %d)\n", pSocket->nPort, nWSAError);

		return;
	}

	const int nRequestedPort = NET_ResolveServerPort(nSetPort);
	int nCandidatePort = nRequestedPort;
	int nLastTriedPort = nRequestedPort;
	int nSelectedPort = 0;

	for (int i = 0; i < NET_RCON_PORT_TRY_MAX && NET_IsValidPort(nCandidatePort); i++)
	{
		v_OpenSocketInternal(NS_SERVER, nCandidatePort, nDefaultPort, pszName, nProtocol, bTryAny);
		pSocket = NET_GetSocket(NS_SERVER);

		if (!pSocket || !pSocket->hUDP)
		{
			// NET_OpenSocket gave up on this and the following ports.
			nWSAError = *g_pNetError;
			break;
		}

		nLastTriedPort = pSocket->nPort;

		if (SV_RCon_EnsureListener(pSocket->nPort, nWSAError))
		{
			nSelectedPort = pSocket->nPort;
			break;
		}

		// RCON port taken: release the game socket and move both on.
		closesocket(SOCKET(pSocket->hUDP));
		pSocket->hUDP = 0;
		pSocket->nPort = 0;
		nCandidatePort = nLastTriedPort + 1;
	}

	if (!nSelectedPort)
	{
		Warning(eDLL_T::ENGINE, "R1Delta: unable to bind game and RCON sockets in port range %d-%d (WSA error %d)\n",
			nRequestedPort, nLastTriedPort, nWSAError);
		return;
	}

	// NET_OpenSockets copies the bound port to 'hostport' after this returns.
	if (nSelectedPort != nRequestedPort)
		Msg(eDLL_T::ENGINE, "Port %d was unavailable; server is listening on port %d instead.\n", nRequestedPort, nSelectedPort);
}

static constexpr int NET_CLIENT_PORT_MIN = 1;
static constexpr int NET_CLIENT_PORT_MAX = 65535;

// The first valid +clientport/-clientport value wins, as before.
static int NET_GetCommandLineClientPort()
{
	const ICommandLine* const pCommandLine = CommandLine();
	for (const char* const pszParm : { "+clientport", "-clientport" })
	{
		const char* const pszValue = pCommandLine->ParmValue(pszParm, static_cast<const char*>(nullptr));
		if (!pszValue)
			continue;
		char* pszEnd = nullptr;
		const long nPort = strtol(pszValue, &pszEnd, 10);
		if (pszEnd != pszValue && nPort >= NET_CLIENT_PORT_MIN && nPort <= NET_CLIENT_PORT_MAX)
			return int(nPort);
	}
	return 0;
}

// Applied every time the engine opens NS_CLIENT; configs cannot undo the CLI.
static int NET_ApplyClientPortOverride(const int nSetPort)
{
	const int nPort = NET_GetCommandLineClientPort();
	if (!nPort)
		return nSetPort;
	ConVar* const pClientPort = g_pCVar->FindVar("clientport");
	if (!pClientPort)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "Engine variable 'clientport' does not exist\n");
	char szPort[8];
	snprintf(szPort, sizeof(szPort), "%d", nPort);
	pClientPort->SetValue(szPort);
	DevMsg(eDLL_T::ENGINE, "R1Delta: client NET_Config forced clientport=%d\n", nPort);
	return nPort;
}

//-----------------------------------------------------------------------------
// Purpose: resolves the local machine's IPv4 address for net_local_adr.
//          TF1's botched IPv6 port resolves the default hostname to an
//          IPv6 link-local address, which AdminServer and status cannot use.
//-----------------------------------------------------------------------------
// A UDP connect does not send a packet; it only asks the routing table which
// local interface address would reach the internet.
constexpr uint32 NET_ROUTE_PROBE_IPV4 = 0x08080808; // 8.8.8.8
constexpr uint16 NET_ROUTE_PROBE_PORT = 53;

static bool NET_GetRouteIPv4(netadr_t& out)
{
	const SOCKET hSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (hSocket == INVALID_SOCKET)
		return false;

	sockaddr_in destination{};
	destination.sin_family = AF_INET;
	destination.sin_port = htons(NET_ROUTE_PROBE_PORT);
	destination.sin_addr.s_addr = htonl(NET_ROUTE_PROBE_IPV4);

	bool bFound = false;
	if (connect(hSocket, reinterpret_cast<const sockaddr*>(&destination), sizeof(destination)) == 0)
	{
		sockaddr_in local{};
		int nLocalSize = sizeof(local);
		if (getsockname(hSocket, reinterpret_cast<sockaddr*>(&local), &nLocalSize) == 0 && local.sin_family == AF_INET)
		{
			const uint32 nAddress = ntohl(local.sin_addr.s_addr);
			if ((nAddress >> 24) != 127 && nAddress != 0)
			{
				out.SetIP((nAddress >> 24) & 0xFF, (nAddress >> 16) & 0xFF, (nAddress >> 8) & 0xFF, nAddress & 0xFF);
				out.SetPort(0);
				out.SetType(NA_IP);
				bFound = true;
			}
		}
	}
	closesocket(hSocket);
	return bFound;
}

static bool NET_ResolveLocalIPv4(netadr_t& out)
{
	const ConVar* const pIpName = g_pCVar ? g_pCVar->FindVar("ipname") : nullptr;
	const char* const pszIpName = pIpName ? pIpName->GetString() : nullptr;
	const bool bDefaultHost = !pszIpName || !*pszIpName || _stricmp(pszIpName, "localhost") == 0;
	if (bDefaultHost && NET_GetRouteIPv4(out))
		return true;

	char szHost[256] = {};
	if (!bDefaultHost)
		snprintf(szHost, sizeof(szHost), "%s", pszIpName);
	else if (gethostname(szHost, sizeof(szHost)) != 0)
		return false;
	szHost[sizeof(szHost) - 1] = '\0';

	// ipname may carry a :port; gethostbyname takes the host alone.
	char* const pszColon = strrchr(szHost, ':');
	if (pszColon && strchr(szHost, ':') == pszColon)
		*pszColon = '\0';

	const hostent* const pHost = gethostbyname(szHost);
	if (!pHost || pHost->h_addrtype != AF_INET)
		return false;

	const uint8* pszFallback = nullptr;
	for (int i = 0; pHost->h_addr_list[i]; ++i)
	{
		const uint8* const pszIp = reinterpret_cast<const uint8*>(pHost->h_addr_list[i]);
		if (pszIp[0] == 127 || (pszIp[0] == 169 && pszIp[1] == 254))
		{
			if (!pszFallback)
				pszFallback = pszIp;
			continue;
		}
		out.SetIP(pszIp[0], pszIp[1], pszIp[2], pszIp[3]);
		out.SetPort(0);
		out.SetType(NA_IP);
		return true;
	}
	if (!pszFallback)
		return false;
	out.SetIP(pszFallback[0], pszFallback[1], pszFallback[2], pszFallback[3]);
	out.SetPort(0);
	out.SetType(NA_IP);
	return true;
}

DECLARE_HOOK(NET_GetLocalAddress, "engine.dll + 0x202C40 : 4C 8B DC 55 48 81 EC C0 02 00 00 33 C0 33 ED", [](auto& hook) -> void
{
	hook.Original();
	if (!g_pNetLocalAdr || g_pNetLocalAdr->GetType() != NA_IP || g_pNetLocalAdr->IsIPv4Mapped())
		return;
	netadr_t ipv4;
	if (NET_ResolveLocalIPv4(ipv4))
		*g_pNetLocalAdr = ipv4;
});

std::string NET_GetLocalIPv4String(void)
{
	if (!g_pNetLocalAdr || g_pNetLocalAdr->GetType() != NA_IP || !g_pNetLocalAdr->IsIPv4Mapped())
		return {};
	char szAddress[32];
	snprintf(szAddress, sizeof(szAddress), "%u.%u.%u.%u",
		g_pNetLocalAdr->ip[12], g_pNetLocalAdr->ip[13], g_pNetLocalAdr->ip[14], g_pNetLocalAdr->ip[15]);
	return szAddress;
}

//-----------------------------------------------------------------------------
// Purpose: opens the UDP socket of one module
// Input  : nModule - NS_CLIENT, NS_SERVER, ...
//          nSetPort - the module's port variable, 0 for 'nDefaultPort'
//-----------------------------------------------------------------------------
DECLARE_HOOK(OpenSocketInternal, "engine.dll + 0x202820 : 4C 89 4C 24 20 89 4C 24 08 55 53 56 57 41 54 41 55 41 56", &v_OpenSocketInternal,
	[](int nModule, int nSetPort, int nDefaultPort, const char* pszName, int nProtocol, bool bTryAny) -> void
{
	if (nModule == NS_SERVER)
	{
		if (IsDedicated())
			NET_OpenDedicatedServerSockets(nSetPort, nDefaultPort, pszName, nProtocol, bTryAny);
		else
			v_OpenSocketInternal(nModule, nSetPort, nDefaultPort, pszName, nProtocol, bTryAny);

		NET_PublishBoundServerPort();
		return;
	}

	if (nModule == NS_CLIENT && !IsDedicated())
		nSetPort = NET_ApplyClientPortOverride(nSetPort);

	v_OpenSocketInternal(nModule, nSetPort, nDefaultPort, pszName, nProtocol, bTryAny);
});

//-----------------------------------------------------------------------------
// Purpose: closes every module's sockets
//-----------------------------------------------------------------------------
DECLARE_HOOK(NET_CloseAllSockets, "engine.dll + 0x2024E0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B 0D ?? ?? ?? ??",
	[](auto& hook) -> void
{
	hook.Original();
	s_nBoundServerPort.store(0, std::memory_order_release);
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VNetListenBindings, [](CModule&)
{

	g_pNetSockets = g_EngineDll.Offset(0x2A73EB8).RCast<CUtlVector<netsocket_t>*>();
	g_pNetError = g_EngineDll.Offset(0x22FB5A4).RCast<int*>();
	g_pNetLocalAdr = g_EngineDll.Offset(0x2A731D8).RCast<netadr_t*>();

	g_pVEngineServerNetConfig = Module_CheckedRVA(g_EngineDll, 0x15C940, "48 8D 05 59 66 0A 00 48 89 02 C3");
	g_pVEngineServerNetGetPacket = Module_CheckedRVA(g_EngineDll, 0x15C970, "48 8D 05 A9 3E 0A 00 48 89 02 C3");

	LogVarAdr("net_sockets", g_pNetSockets);
	LogVarAdr("g_pNetError", g_pNetError);
	LogVarAdr("g_pVEngineServerNetConfig", g_pVEngineServerNetConfig);
	LogVarAdr("g_pVEngineServerNetGetPacket", g_pVEngineServerNetGetPacket);
});

ON_DLL_LOAD_RELIESON("engine.dll", VNetListenPatches, VNetListenBindings, [](CModule&)
{
	// The engine hands server_local.dll the NET_Config that closes every
	// socket and opens none (+0x202FA0) and the NET_GetPacket that reads only
	// loopback (+0x200820): TFO ran its server DLL for the local client only.
	// The displacements are moved to the full versions, 0x20 and 0x100 bytes
	// further, which open the UDP sockets (-port / hostport) and read them,
	// so other players can join a listen server and a dedicated server
	// listens at all.
	g_pVEngineServerNetConfig.Offset(LEA_RAX_DISPLACEMENT_OFFSET).Patch({ 0x79, 0x66, 0x0A, 0x00 });    // 0x0A6659 -> 0x0A6679: lea rax, NET_Config (0x202FC0)
	g_pVEngineServerNetGetPacket.Offset(LEA_RAX_DISPLACEMENT_OFFSET).Patch({ 0xA9, 0x3F, 0x0A, 0x00 }); // 0x0A3EA9 -> 0x0A3FA9: lea rax, NET_GetPacket (0x200920)
});


//=============================================================================//
//
// Purpose: Where NET_SendPacket delivers a packet for a local address.
//
// NET_SendPacket (engine.dll 0x201D70) hands a packet for ::1 or
// ::ffff:127.0.0.1 to the in-process loopback queue of the paired module
// (client -> server queue, server -> client queue) unless
// 'net_usesocketsforloopback' is set. The queue only reaches this process, so
// a second game on the same machine that connects to 127.0.0.1:<port> sends
// its challenge requests to its own (dead) server and never reaches the host,
// and a host would answer such a player into its own client's queue.
//
// The check is replaced by a call to NET_UseLoopbackForLocalAddress: a client
// packet takes the queue only while this process has a server (the
// 'connect' command keeps a running local server only for 'localhost...'
// targets and asks the host state to shut it down for any other address),
// a server packet only when the destination port is this process's own
// client socket. Everything else goes out through the socket like any other
// address.
//
//=============================================================================//


// NET_SendPacket's jump target that sends through NET_SendLoopPacket
// (0x1FF990): 'mov r8, r14' at 0x20222B.
static constexpr uint64 NET_SENDPACKET_LOOPBACK_RVA = 0x20222B;

// Replaced instructions at 0x201E11 (17 bytes, docs/re/network.md).
static constexpr size_t NET_LOCALCHECK_LENGTH = 17;

static uint8* s_pLocalCheckStub;

//-----------------------------------------------------------------------------
// Purpose: socket table entry of a module, nullptr when the module has none
//-----------------------------------------------------------------------------
static const netsocket_t* NET_GetOpenSocket(const int nModule)
{
	const netsocket_t* const pSockets = g_pNetSockets->Base();

	if (!pSockets || nModule < 0 || nModule >= g_pNetSockets->Count())
		return nullptr;

	const netsocket_t* const pSocket = &pSockets[nModule];
	return pSocket->hUDP ? pSocket : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: NET_SendPacket's choice for a packet to ::1 or ::ffff:127.0.0.1;
//          true sends it through the loopback queue, false through the
//          socket of module 'nSock'
//-----------------------------------------------------------------------------
static bool NET_UseLoopbackForLocalAddress(const netadr_t* const pTo, const int nSock)
{
	// The engine's own condition.
	if (g_pNetUseSocketsForLoopbackConVar->GetInt() != 0)
		return false;

	// Only client and server have a queue (NET_SendLoopPacket drops the
	// rest), and without a socket there is nothing else to send through.
	if (pTo->GetType() != NA_IP || (nSock != NS_CLIENT && nSock != NS_SERVER) || !NET_GetOpenSocket(nSock))
		return true;

	if (nSock == NS_CLIENT)
		return g_pServer->GetState() != ss_dead;

	const netsocket_t* const pClientSocket = NET_GetOpenSocket(NS_CLIENT);
	return pClientSocket && pClientSocket->nPort == pTo->GetPort();
}

//-----------------------------------------------------------------------------
// Purpose: builds the stub the patched check calls and patches the check
//-----------------------------------------------------------------------------
static void NET_PatchLocalCheck(void)
{
	// Called from inside NET_SendPacket (rsp 16-byte aligned there): keeps
	// every volatile register the function may still read, passes the
	// destination (rbx) and the socket module (r13d), and returns the
	// decision in al.
	uint8 stub[] = {
		0x51,                         // push rcx
		0x52,                         // push rdx
		0x41, 0x50,                   // push r8
		0x41, 0x51,                   // push r9
		0x41, 0x52,                   // push r10
		0x41, 0x53,                   // push r11
		0x48, 0x83, 0xEC, 0x28,       // sub rsp, 28h (shadow space, alignment)
		0x48, 0x8B, 0xCB,             // mov rcx, rbx
		0x41, 0x8B, 0xD5,             // mov edx, r13d
		0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, // mov rax, NET_UseLoopbackForLocalAddress
		0xFF, 0xD0,                   // call rax
		0x48, 0x83, 0xC4, 0x28,       // add rsp, 28h
		0x41, 0x5B,                   // pop r11
		0x41, 0x5A,                   // pop r10
		0x41, 0x59,                   // pop r9
		0x41, 0x58,                   // pop r8
		0x5A,                         // pop rdx
		0x59,                         // pop rcx
		0xC3,                         // ret
	};
	constexpr size_t nFunctionOffset = 22;
	const uint64 nFunction = reinterpret_cast<uint64>(&NET_UseLoopbackForLocalAddress);
	memcpy(&stub[nFunctionOffset], &nFunction, sizeof(nFunction));

	s_pLocalCheckStub = MaxPlayers_AllocNearModule(g_EngineDll, sizeof(stub), PAGE_READWRITE);
	if (!s_pLocalCheckStub)
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "NET: no memory near engine.dll for the loopback check stub\n");

	memcpy(s_pLocalCheckStub, stub, sizeof(stub));

	DWORD nOldProtect;
	VirtualProtect(s_pLocalCheckStub, sizeof(stub), PAGE_EXECUTE_READ, &nOldProtect);
	FlushInstructionCache(GetCurrentProcess(), s_pLocalCheckStub, sizeof(stub));

	// 'mov rax, [net_usesocketsforloopback.m_pParent]; cmp dword ptr [rax+64h], 0;
	// jz loopback' becomes 'call stub; test al, al; jnz loopback; nop'.
	constexpr size_t nCallLength = 5;
	constexpr size_t nTestLength = 2;
	constexpr size_t nJnzLength = 6;

	const uint64 nSite = g_pNetSendPacketLocalCheck.GetPtr();
	const int64 nCallRel = int64(reinterpret_cast<uint64>(s_pLocalCheckStub)) - int64(nSite + nCallLength);
	const int64 nJnzRel = int64(g_EngineDll.GetModuleBase() + NET_SENDPACKET_LOOPBACK_RVA) -
		int64(nSite + nCallLength + nTestLength + nJnzLength);

	if (nCallRel != int64(int32(nCallRel)))
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "NET: the loopback check stub is out of rel32 range of engine.dll\n");

	const int32 nCallRel32 = int32(nCallRel);
	const int32 nJnzRel32 = int32(nJnzRel);

	vector<uint8> patch = {
		0xE8, 0, 0, 0, 0,             // call stub
		0x84, 0xC0,                   // test al, al
		0x0F, 0x85, 0, 0, 0, 0,       // jnz 0x20222B (loopback)
		0x0F, 0x1F, 0x40, 0x00,       // nop dword ptr [rax+0]
	};
	static_assert(nCallLength + nTestLength + nJnzLength + 4 == NET_LOCALCHECK_LENGTH);
	memcpy(&patch[1], &nCallRel32, sizeof(nCallRel32));
	memcpy(&patch[nCallLength + nTestLength + 2], &nJnzRel32, sizeof(nJnzRel32));

	g_pNetSendPacketLocalCheck.Patch(patch);
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(nSite), NET_LOCALCHECK_LENGTH);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VNetLoopbackBindings, [](CModule&)
{
	g_pNetSendPacketLocalCheck = Module_CheckedRVA(g_EngineDll, 0x201E11,
		"48 8B 05 08 F1 4D 00 83 78 64 00 0F 84 09 04 00 00 41 83 F8 02");

	g_pNetUseSocketsForLoopbackConVar = g_EngineDll.Offset(0x6E0EE0).RCast<ConVar*>();

	LogVarAdr("net_usesocketsforloopback", g_pNetUseSocketsForLoopbackConVar);
	LogVarAdr("NET_SendPacket local address check", g_pNetSendPacketLocalCheck.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("engine.dll", VNetLoopbackPatches, VNetLoopbackBindings, [](CModule&)
{
	NET_PatchLocalCheck();
});

//=============================================================================//
//
// Purpose: Back-ported registration data of later Titanfall Online builds.
//
//=============================================================================//

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VBackportsBindings, [](CModule&)
{
	// push rbx; sub rsp, 30h; mov [rsp+20h], -2; mov ecx, 3
	g_pTimeoutRegistration = Module_CheckedRVA(g_EngineDll, 0x28AB0, "40 53 48 83 EC 30 48 C7 44 24 20 FE FF FF FF B9 03 00 00 00");
	g_pTimeoutDefaultText10 = Module_CheckedRVA(g_EngineDll, 0x52F834, "31 30 00");
	g_pTimeoutDefaultText30 = Module_CheckedRVA(g_EngineDll, 0x530828, "33 30 00");
	// The slot holds an absolute address (relocated), so its content is
	// compared with g_pTimeoutDefaultText10 by the patch callback.
	g_pTimeoutDefaultSlot = g_EngineDll.Offset(TIMEOUT_DEFAULT_SLOT_RVA);

	LogVarAdr("g_pTimeoutRegistration", g_pTimeoutRegistration);
	LogVarAdr("g_pTimeoutDefaultText10", g_pTimeoutDefaultText10);
	LogVarAdr("g_pTimeoutDefaultText30", g_pTimeoutDefaultText30);
	LogVarAdr("g_pTimeoutDefaultSlot", g_pTimeoutDefaultSlot);
});

ON_DLL_LOAD_RELIESON("engine.dll", VBackportsPatches, VBackportsBindings, [](CModule&)
{
	// 'timeout' (seconds without communication before a client or server
	// disconnects) defaults to 10 here and to 30 in the later builds. The
	// ConVar object is static data: its default string pointer is read by
	// the static initializer (copied into the value, which is "10" until a
	// config or the console changes it) and later by 'Revert' and the
	// console listing. The shared "10" string cannot be edited, so the slot
	// is pointed at the standalone "30" string instead. This runs when the
	// module is mapped, before that initializer, and the allocation size of
	// 3 bytes (two characters and the terminator) stays right.
	const uintp* const pSlot = g_pTimeoutDefaultSlot.RCast<const uintp*>();

	if (*pSlot != g_pTimeoutDefaultText10.GetPtr())
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "engine.dll+0x%llX (timeout default) does not point at the expected \"10\" string; engine.dll is not the supported build\n",
			static_cast<unsigned long long>(TIMEOUT_DEFAULT_SLOT_RVA));
	}

	const uintp nDefaultText30 = g_pTimeoutDefaultText30.GetPtr();
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&nDefaultText30);

	g_pTimeoutDefaultSlot.Patch(vector<uint8>(pBytes, pBytes + sizeof(nDefaultText30)));
});

//=============================================================================//
//
// Purpose: Datagram receive hardening: recvfrom cap, framing filter, split
//          packet reassembly.
//
//=============================================================================//

// recvfrom calls allowed within one NET_ReceiveDatagram call.
constexpr int MAX_RECVFROM_PER_RECEIVE = 1000;

// Guard names (-sec_disable, sec_stats).
constexpr const char* SEC_GUARD_FRAMING = "datagram_framing";
constexpr const char* SEC_GUARD_OVERSIZE = "datagram_oversize";
constexpr const char* SEC_GUARD_SPLIT = "split_packet";

using RecvFromFn = int(WSAAPI*)(SOCKET, char*, int, int, sockaddr*, int*);

static RecvFromFn s_pfnRecvFrom = nullptr;
static std::once_flag s_RecvFromGuardOnce;
static void** s_pRecvFromImportSlot = nullptr;
static bool s_bRecvFromGuardEnabled = false;

static thread_local int s_nReceiveDepth = 0;
static thread_local int s_nRecvFromCalls = 0;
static thread_local bool s_bReceiveEncrypted = false;

// Trial decompression buffer of the framing check, one per receiving thread.
static thread_local std::unique_ptr<uint8[]> s_pFramingScratch;

// Receiver behind the guard when set (P2P socket layer), else s_pfnRecvFrom.
static std::atomic<NetRecvFromFn> s_pfnRecvFromHandler{ nullptr };

// 'net_secure' (engine convar): datagrams of a socket received with
// bEncrypted are AES-GCM encrypted while it is 1.
static ConVar* s_pNetSecure = nullptr;
static std::once_flag s_NetSecureOnce;

static CSecSplitReassembler s_SplitReassembler;
static std::mutex s_SplitMutex;

//-----------------------------------------------------------------------------
// Purpose: sets the receiver the guard forwards to
//-----------------------------------------------------------------------------
void NET_SetRecvFromHandler(const NetRecvFromFn pfnHandler)
{
	s_pfnRecvFromHandler.store(pfnHandler, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: true while datagrams of the current receive arrive encrypted
//-----------------------------------------------------------------------------
static bool NET_ReceiveIsEncrypted(void)
{
	if (!s_bReceiveEncrypted)
		return false;

	std::call_once(s_NetSecureOnce, []() { s_pNetSecure = g_pCVar->FindVar("net_secure"); });
	return s_pNetSecure && s_pNetSecure->GetInt() != 0;
}

//-----------------------------------------------------------------------------
// Purpose: one datagram from the P2P layer or wsock32
//-----------------------------------------------------------------------------
static int NET_RecvFromNext(SOCKET hSocket, char* pBuffer, int nLength, int nFlags, sockaddr* pFrom, int* pFromLength)
{
	const NetRecvFromFn pfnHandler = s_pfnRecvFromHandler.load(std::memory_order_acquire);
	if (pfnHandler)
		return pfnHandler(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);

	return s_pfnRecvFrom(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);
}

//-----------------------------------------------------------------------------
// Purpose: true when the datagram just received must be dropped: a framing
//          error or a datagram larger than the receive buffer would end
//          NET_ReceiveDatagram's loop for the tick
//-----------------------------------------------------------------------------
static bool NET_ShouldDropDatagram(const int nResult, const char* const pBuffer)
{
	if (nResult == SOCKET_ERROR)
	{
		if (WSAGetLastError() != WSAEMSGSIZE || Sec_GuardDisabled(SEC_GUARD_OVERSIZE))
			return false;

		Sec_Refused(SEC_GUARD_OVERSIZE, "datagram larger than the %zu-byte receive buffer", NET_RECEIVE_BUFFER_SIZE);
		return true;
	}

	if (nResult <= 0 || Sec_GuardDisabled(SEC_GUARD_FRAMING))
		return false;

	if (!s_pFramingScratch)
		s_pFramingScratch = std::make_unique<uint8[]>(NET_MAX_DECOMPRESSED_SIZE);

	const ENetFramingVerdict eVerdict = Sec_CheckDatagramFraming(reinterpret_cast<const uint8*>(pBuffer),
		static_cast<size_t>(nResult), NET_ReceiveIsEncrypted(), s_pFramingScratch.get());

	if (eVerdict == ENetFramingVerdict::ACCEPT)
		return false;

	Sec_Refused(SEC_GUARD_FRAMING, "%d-byte datagram: %s", nResult, Sec_NetFramingVerdictName(eVerdict));
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: engine.dll's recvfrom. Inside NET_ReceiveDatagram the 1001st call
//          reports an empty socket, which ends the engine's loop, and
//          datagrams with malformed framing are skipped (each counts
//          against the cap)
//-----------------------------------------------------------------------------
DECLARE_HOOK(VNetReceiveGuard_RecvFromImport, "engine.dll",
	HookSys::Import(&s_pRecvFromImportSlot, &s_pfnRecvFrom,
	[](SOCKET hSocket, char* pBuffer, int nLength, int nFlags, sockaddr* pFrom, int* pFromLength) -> int
{
	if (s_nReceiveDepth == 0)
		return NET_RecvFromNext(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);

	const int nFromLength = pFromLength ? *pFromLength : 0;

	for (;;)
	{
		if (++s_nRecvFromCalls > MAX_RECVFROM_PER_RECEIVE)
		{
			WSASetLastError(WSAEWOULDBLOCK);
			return SOCKET_ERROR;
		}

		if (pFromLength)
			*pFromLength = nFromLength;

		const int nResult = NET_RecvFromNext(hSocket, pBuffer, nLength, nFlags, pFrom, pFromLength);
		if (!NET_ShouldDropDatagram(nResult, pBuffer))
			return nResult;
	}
}), [] { return s_bRecvFromGuardEnabled; });

//-----------------------------------------------------------------------------
// Purpose: routes engine.dll's recvfrom import through the guard. Runs on
//          the first receive, after the loader binds the import. engine.dll
//          imports recvfrom from WSOCK32.dll (ordinal 17), whose export is its
//          own function, not ws2_32's.
//-----------------------------------------------------------------------------
static void NET_InstallRecvFromGuard(void)
{
	const HMODULE hWinsock = GetModuleHandleA("wsock32.dll");
	const FARPROC pRecvFrom = hWinsock ? GetProcAddress(hWinsock, "recvfrom") : nullptr;
	const uintp nBound = *g_pRecvFromImport.RCast<const uintp*>();

	if (!pRecvFrom || nBound != reinterpret_cast<uintp>(pRecvFrom))
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "engine.dll import slot at +0x%llX is not wsock32!recvfrom (holds %p, recvfrom is %p)\n",
			static_cast<unsigned long long>(g_EngineDll.GetRVA(g_pRecvFromImport.GetPtr())), reinterpret_cast<void*>(nBound), reinterpret_cast<void*>(pRecvFrom));
		return;
	}

	s_pRecvFromImportSlot = g_pRecvFromImport.RCast<void**>();
	s_bRecvFromGuardEnabled = true;
	HookSys::RefreshHook("VNetReceiveGuard_RecvFromImport");
}

//-----------------------------------------------------------------------------
// Purpose: receives a datagram with the recvfrom budget armed
//-----------------------------------------------------------------------------
DECLARE_HOOK(NET_ReceiveDatagram, "engine.dll + 0x200430 : 48 89 5C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 10 EB FF FF",
	[](auto& hook, int nSocket, netpacket_t* pPacket, bool bEncrypted) -> bool
{
	std::call_once(s_RecvFromGuardOnce, &NET_InstallRecvFromGuard);

	if (s_nReceiveDepth++ == 0)
		s_nRecvFromCalls = 0;

	const bool bWasEncrypted = s_bReceiveEncrypted;
	s_bReceiveEncrypted = bEncrypted;

	const bool bResult = hook.Original(nSocket, pPacket, bEncrypted);

	s_bReceiveEncrypted = bWasEncrypted;
	s_nReceiveDepth--;
	return bResult;
});

//-----------------------------------------------------------------------------
// Purpose: adds a split packet fragment with the SDK's reassembler; true
//          when the packet is complete. A completed packet whose own
//          framing is malformed (a compressed packet that does not decode)
//          is dropped here: NET_ReceiveDatagram would end its loop on it.
//-----------------------------------------------------------------------------
DECLARE_HOOK(NET_GetLongPacket, "engine.dll + 0x2001C0 : 40 57 48 83 EC 20 83 7A 70 0C 48 8B FA 73 08 32",
	[](auto& hook, int nSocket, netpacket_t* pPacket) -> bool
{
	if (Sec_GuardDisabled(SEC_GUARD_SPLIT))
		return hook.Original(nSocket, pPacket);

	if (pPacket->size < 0)
		return false;

	SplitSender_t sender;
	sender.m_nSocket = nSocket;
	memcpy(&sender.m_Address, &pPacket->from, sizeof(sender.m_Address));

	const double flNow = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
	size_t nTotal = 0;
	ESplitResult eResult;
	size_t nSenders;

	{
		std::lock_guard<std::mutex> lock(s_SplitMutex);
		eResult = s_SplitReassembler.Add(sender, pPacket->data, static_cast<size_t>(pPacket->size), flNow,
			pPacket->data, SPLIT_MAX_PACKET_SIZE, nTotal);
		nSenders = s_SplitReassembler.GetSenderCount();
	}

	if (eResult == ESplitResult::REJECTED)
	{
		Sec_Refused(SEC_GUARD_SPLIT, "%d-byte split fragment (%zu senders tracked)", pPacket->size, nSenders);
		return false;
	}

	if (eResult != ESplitResult::COMPLETE)
		return false;

	pPacket->size = static_cast<int>(nTotal);
	pPacket->wiresize = static_cast<int>(nTotal);

	if (Sec_GuardDisabled(SEC_GUARD_FRAMING))
		return true;

	if (!s_pFramingScratch)
		s_pFramingScratch = std::make_unique<uint8[]>(NET_MAX_DECOMPRESSED_SIZE);

	// Fragments are decrypted before reassembly, so the packet is plain text.
	const ENetFramingVerdict eVerdict = Sec_CheckDatagramFraming(pPacket->data, nTotal, false, s_pFramingScratch.get());
	const bool bNestedSplit = nTotal >= sizeof(int32) && *reinterpret_cast<const int32*>(pPacket->data) == NET_HEADER_SPLITPACKET;

	if (eVerdict == ENetFramingVerdict::ACCEPT && !bNestedSplit)
		return true;

	Sec_Refused(SEC_GUARD_FRAMING, "reassembled %zu-byte packet: %s", nTotal,
		bNestedSplit ? "split packet inside a split packet" : Sec_NetFramingVerdictName(eVerdict));
	return false;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VNetReceiveGuardBindings, [](CModule&)
{
	g_pRecvFromImport = g_EngineDll.Offset(0x4D58C0);
	s_pRecvFromImportSlot = nullptr;
	s_bRecvFromGuardEnabled = false;
	new (&s_RecvFromGuardOnce) std::once_flag;

	LogVarAdr("recvfrom import", g_pRecvFromImport.RCast<void*>());
});

ON_DLL_UNLOAD("engine.dll", VNetReceiveGuardCleanup, [](CModule&)
{
	s_bRecvFromGuardEnabled = false;
	s_pRecvFromImportSlot = nullptr;
	s_pfnRecvFrom = nullptr;
});

DECLARE_HOOK(NET_BufferToBufferDecompress, "engine.dll + 0x203780 : 48 89 5C 24 08 57 48 83 EC 20 49 8B F9 4D 8B D0",
	[](auto& hook, char* pDest, size_t* pDestLen, const char* pSource, size_t nSourceLen) -> bool
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(pSource);
	if (pDest && pDestLen && pBytes && NetCompress_IsZstdStream(pBytes, nSourceLen))
	{
		const uint32 nDecoded = NetCompress_DecodeZstd(pBytes, nSourceLen, reinterpret_cast<uint8*>(pDest), static_cast<uint32>(*pDestLen));
		if (nDecoded == 0)
		{
			*pDestLen = 0;
			return false;
		}
		*pDestLen = nDecoded;
		return true;
	}

	CSecLzssInputScope scope(pSource, nSourceLen);
	return hook.Original(pDest, pDestLen, pSource, nSourceLen);
});


ON_DLL_LOAD("engine.dll", VNetBufferDecompressBindings, [](CModule&)
{
 Module_CheckedRVA(g_EngineDll, 0x203780, "48 89 5C 24 08 57 48 83 EC 20 49 8B F9 4D 8B D0").GetPtr(v_NET_BufferToBufferDecompress);
});
