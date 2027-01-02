//=============================================================================//
//
// Purpose: Out-of-band crash notification and disconnect reason reporting.
//
// See crash_notify.h for the constraints: the crash filter path may not take
// locks or allocate, so the notifier thread and the session snapshot are set
// up ahead of time and the faulting thread only publishes a request and
// signals an event.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/crash_notify.h"
#include "engine/host.h"
#include "engine/common.h"
#include "engine/baseclient.h"
#include "engine/baseclientstate.h"
#include "engine/baseserver.h"
#include "engine/net_chan.h"
#include "engine/net_ws.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "networksystem/p2p/p2p_socket.h"
#include "common/netmessages.h"
#include "common/protocol.h"
#include "inetchannel.h"
#include "tier1/netadr.h"
#include "vscript/vscript.h"

namespace
{

constexpr int MAX_TARGETS = 64;
constexpr DWORD CRASH_NOTIFY_WAIT_MS = 350;
constexpr int CRASH_NOTIFY_BURST_COUNT = 3;
constexpr int NET_DISCONNECT_BURST_EXTRA = 2; // +1 by native CNetChan::Shutdown = 3 total
constexpr ptrdiff_t BASE_CLIENT_USERID_OFFSET = 0x98; // CBaseClient::m_UserID
constexpr size_t NETCHAN_CLEAR_SLOT = 280 / sizeof(void*);
constexpr size_t NETCHAN_TRANSMIT_SLOT = 432 / sizeof(void*);
constexpr size_t NETCHAN_IS_TIMED_OUT_SLOT = 520 / sizeof(void*);
constexpr ptrdiff_t NETCHAN_SOCKET_OFFSET = 216;
constexpr ptrdiff_t NETCHAN_UNRELIABLE_STREAM_OFFSET = 104;

enum : uint32_t
{
	CRASH_FLAG_CLIENT = 1u << 0, // client -> its remote server
	CRASH_FLAG_SERVER = 1u << 1, // server -> every connected remote client
};

// A target address and session token, written on the engine thread and read
// by the notifier thread. Protected by a lock-free seqlock so the crash worker
// never observes a torn sockaddr_in6 or mismatched token.
struct CrashTargetData_t
{
	uint8_t m_bValid;
	uint32_t m_nAddrLen;
	uint64_t m_nToken;
	int32_t m_hSocket;
	sockaddr_in6 m_Addr;
};

struct CrashTarget_t
{
	std::atomic<uint32_t> m_nSeq{ 0 };
	CrashTargetData_t m_Data{};
};

static CrashTarget_t s_ClientTarget;
static CrashTarget_t s_ServerTargets[MAX_TARGETS];

struct CrashRequest_t
{
	std::atomic<uint32_t> m_nFlags{ 0 };
	volatile uint32_t m_nExceptionCode = 0;
	volatile uint64_t m_nFaultAddress = 0;
	volatile uint32_t m_nKind = 0; // 0 fatal fault, 1 controlled engine error
	char m_szMessage[64] = {};
};

static CrashRequest_t s_Request;
static HANDLE s_hRequestEvent = nullptr;
static HANDLE s_hDoneEvent = nullptr;
static std::atomic<int> s_nWorkerState{ 0 }; // 0 absent, 1 starting, 2 running
static std::atomic<DWORD> s_nWorkerThreadId{ 0 };
static std::atomic<bool> s_bNoticeSent{ false };

// Client session snapshot and token.
static INetChannel* s_pTokenChannel = nullptr;
static netadr_t s_TokenRemote = {};
static std::atomic<uint64_t> s_nLocalToken{ 0 };
static bool s_bTokenSentPrespawn = false;
static bool s_bTokenSentFull = false;
static uint64_t s_nTokenSeed = 0;

// Pending incoming notifications, drained by the host frame callback.
struct PendingClientCrash_t
{
	int m_nUserID = -1;
	uint32_t m_nExceptionCode = 0;
	uint64_t m_nFaultAddress = 0;
	uint32_t m_nKind = 0;
	char m_szMessage[64] = {};
};

static std::mutex s_PendingCrashMutex;
static PendingClientCrash_t s_PendingClientCrashes[MAX_TARGETS] = {};
static int s_nPendingClientCrashCount = 0;

static std::atomic<bool> s_bPendingServerCrash{ false };
static uint32_t s_nPendingServerCrashKind = 0;
static uint32_t s_nPendingServerCrashCode = 0;
static uint64_t s_nPendingServerCrashAddr = 0;
static char s_szPendingServerCrashMsg[64] = {};

// Per-client session tokens received from clients (server side).
struct ClientToken_t
{
	void* m_pClient;
	INetChannel* m_pChannel;
	uint64_t m_nToken;
};
static ClientToken_t s_ClientTokens[MAX_TARGETS] = {};
static int s_nNextClientToken = 0;
static std::mutex s_TokenMutex;

// Authoritative disconnect classification state (server side).
struct DisconnectReasonEntry_t
{
	int m_nUserID;
	int m_nReason;
	uint32_t m_nSequence;
};
static DisconnectReasonEntry_t s_DisconnectReasons[MAX_TARGETS] = {};
static uint32_t s_nReasonSequence = 0;
static int s_nNextReasonEntry = 0;
static int s_VerifiedCrashUserIDs[MAX_TARGETS] = {};
static int s_nVerifiedCrashCount = 0;
static std::mutex s_ReasonMutex;

static thread_local bool s_bInAdminKick = false;
static thread_local bool s_bInClientNetDisconnect = false;

static void(*v_CrashNotify_CloseAllSockets)() = nullptr;
static void(*v_NetChan_WriteMsgType)(int nType, void* pBuf) = nullptr;
static void(*v_NetChan_WriteString)(void* pBuf, const char* pszText) = nullptr;
static const uint8* const* g_ppNetNoDisconnectCvar = nullptr;

//-----------------------------------------------------------------------------
// Purpose: copies a bounded NUL-terminated message without CRT formatting
//-----------------------------------------------------------------------------
static void CopyMessage(char (&dest)[64], const char* const src)
{
	size_t i = 0;

	if (src)
	{
		while (i < 63 && src[i])
		{
			dest[i] = src[i];
			++i;
		}
	}

	while (i < 64)
		dest[i++] = '\0';
}

//-----------------------------------------------------------------------------
// Purpose: always formats a 28-byte AF_INET6 sockaddr_in6 matching TFO's
//          dual-stack AF_INET6 UDP sockets (::ffff:a.b.c.d for IPv4, native
//          IPv6, 3ffd:: overlay, or 3ffe:: EOS). Fixes WSAEAFNOSUPPORT when
//          sending IPv4 crash notices on an AF_INET6 socket.
//-----------------------------------------------------------------------------
static bool NetAdrToDualStackSockAddr6(const netadr_t& adr, sockaddr_in6& out)
{
	memset(&out, 0, sizeof(out));
	if (adr.GetType() != NA_IP || adr.GetPort() == 0)
		return false;

	out.sin6_family = AF_INET6;
	out.sin6_port = adr.port; // already network byte order
	memcpy(&out.sin6_addr, adr.ip, sizeof(out.sin6_addr));
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: lock-free seqlock target snapshot writer (engine thread)
//-----------------------------------------------------------------------------
static void Target_Set(CrashTarget_t& target, const sockaddr_in6& addr, const uint64_t nToken, const int32_t hSocket)
{
	const uint32_t nSeq = target.m_nSeq.load(std::memory_order_relaxed);
	target.m_nSeq.store(nSeq + 1u, std::memory_order_release); // odd = write in progress

	target.m_Data.m_bValid = 1;
	target.m_Data.m_nAddrLen = static_cast<uint32_t>(sizeof(sockaddr_in6));
	target.m_Data.m_nToken = nToken;
	target.m_Data.m_hSocket = hSocket;
	target.m_Data.m_Addr = addr;

	target.m_nSeq.store(nSeq + 2u, std::memory_order_release); // even = stable
}

static void Target_Clear(CrashTarget_t& target)
{
	const uint32_t nSeq = target.m_nSeq.load(std::memory_order_relaxed);
	if (target.m_Data.m_bValid == 0 && (nSeq & 1u) == 0)
		return;

	target.m_nSeq.store(nSeq + 1u, std::memory_order_release);

	target.m_Data.m_bValid = 0;
	target.m_Data.m_nAddrLen = 0;
	target.m_Data.m_nToken = 0;
	target.m_Data.m_hSocket = 0;
	memset(&target.m_Data.m_Addr, 0, sizeof(target.m_Data.m_Addr));

	target.m_nSeq.store(nSeq + 2u, std::memory_order_release);
}

static bool Target_Read(const CrashTarget_t& target, CrashTargetData_t& out)
{
	for (int nTry = 0; nTry < 8; ++nTry)
	{
		const uint32_t nSeq1 = target.m_nSeq.load(std::memory_order_acquire);
		if (nSeq1 & 1u)
			continue;

		out = target.m_Data;
		std::atomic_thread_fence(std::memory_order_acquire);

		const uint32_t nSeq2 = target.m_nSeq.load(std::memory_order_acquire);
		if (nSeq1 == nSeq2)
		{
			return out.m_bValid != 0 && out.m_nToken != 0 && out.m_hSocket != 0 &&
				out.m_nAddrLen == sizeof(sockaddr_in6);
		}
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: sends a connectionless crash packet burst from the notifier thread
//          through the P2P/EOS + dual-stack Winsock transport
//-----------------------------------------------------------------------------
static void BuildCrashPacket(uint8_t* const pBuffer, const uint8_t nType, const uint64_t nToken,
	const uint32_t nExceptionCode, const uint64_t nFaultAddress, const uint32_t nKind,
	const char* const pszMessage)
{
	memset(pBuffer, 0, CRASH_NOTIFY_PACKET_SIZE);

	const uint32_t nHeader = CONNECTIONLESS_HEADER;
	memcpy(pBuffer + 0, &nHeader, sizeof(nHeader));
	pBuffer[4] = nType;
	pBuffer[5] = CRASH_NOTIFY_VERSION;
	memcpy(pBuffer + 8, &nToken, sizeof(nToken));
	memcpy(pBuffer + 16, &nExceptionCode, sizeof(nExceptionCode));
	memcpy(pBuffer + 20, &nKind, sizeof(nKind));
	memcpy(pBuffer + 24, &nFaultAddress, sizeof(nFaultAddress));

	char* const pszOut = reinterpret_cast<char*>(pBuffer + 32);
	const char* const pszSource = (pszMessage && pszMessage[0]) ? pszMessage
		: (nType == C2S_CRASH_NOTIFY ? "Client crashed" : "Server crashed");
	size_t i = 0;
	while (i < 63 && pszSource[i])
	{
		pszOut[i] = pszSource[i];
		++i;
	}
	while (i < 64)
		pszOut[i++] = '\0';
}

static void SendCrashPacket(const CrashTargetData_t& target, const uint8_t nType,
	const uint32_t nExceptionCode, const uint64_t nFaultAddress, const uint32_t nKind, const char* const pszMessage)
{
	uint8_t buffer[CRASH_NOTIFY_PACKET_SIZE];
	BuildCrashPacket(buffer, nType, target.m_nToken, nExceptionCode, nFaultAddress, nKind, pszMessage);

	const SOCKET hSock = static_cast<SOCKET>(static_cast<intptr_t>(target.m_hSocket));
	for (int nBurst = 0; nBurst < CRASH_NOTIFY_BURST_COUNT; ++nBurst)
	{
		p2p::SendToRaw(hSock, reinterpret_cast<const char*>(buffer), static_cast<int>(sizeof(buffer)), 0,
			reinterpret_cast<const sockaddr*>(&target.m_Addr), static_cast<int>(target.m_nAddrLen));
	}
}

//-----------------------------------------------------------------------------
// Purpose: notifier thread; waits for a crash request from any thread
//-----------------------------------------------------------------------------
static DWORD WINAPI CrashNotify_Worker(LPVOID)
{
	s_nWorkerThreadId.store(GetCurrentThreadId(), std::memory_order_release);

	for (;;)
	{
		if (WaitForSingleObject(s_hRequestEvent, INFINITE) != WAIT_OBJECT_0)
			continue;

		const uint32_t nFlags = s_Request.m_nFlags.exchange(0, std::memory_order_acq_rel);
		if (nFlags == 0)
			continue;

		const uint32_t nExceptionCode = s_Request.m_nExceptionCode;
		const uint64_t nFaultAddress = s_Request.m_nFaultAddress;
		const uint32_t nKind = s_Request.m_nKind;
		char szMessage[64];
		memcpy(szMessage, s_Request.m_szMessage, sizeof(szMessage));

		if (nFlags & CRASH_FLAG_CLIENT)
		{
			CrashTargetData_t target;
			if (Target_Read(s_ClientTarget, target))
				SendCrashPacket(target, C2S_CRASH_NOTIFY, nExceptionCode, nFaultAddress, nKind, szMessage);
		}

		if (nFlags & CRASH_FLAG_SERVER)
		{
			for (int i = 0; i < MAX_TARGETS; i++)
			{
				CrashTargetData_t target;
				if (Target_Read(s_ServerTargets[i], target))
					SendCrashPacket(target, S2C_SERVER_CRASH, nExceptionCode, nFaultAddress, nKind, szMessage);
			}
		}

		SetEvent(s_hDoneEvent);
	}
}

static void CrashNotify_EnsureWorker()
{
	int nExpected = 0;
	if (!s_nWorkerState.compare_exchange_strong(nExpected, 1, std::memory_order_acq_rel))
		return;

	s_hRequestEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	s_hDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

	HANDLE hThread = nullptr;
	if (s_hRequestEvent && s_hDoneEvent)
		hThread = CreateThread(nullptr, 0, &CrashNotify_Worker, nullptr, 0, nullptr);

	if (hThread)
	{
		CloseHandle(hThread);
		s_nWorkerState.store(2, std::memory_order_release);
		return;
	}

	if (s_hRequestEvent)
		CloseHandle(s_hRequestEvent);
	if (s_hDoneEvent)
		CloseHandle(s_hDoneEvent);
	s_hRequestEvent = nullptr;
	s_hDoneEvent = nullptr;
	s_nWorkerState.store(0, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: publishes a request to the notifier thread and waits a bounded time
//-----------------------------------------------------------------------------
static void CrashNotify_Signal(const uint32_t nFlags, const uint32_t nExceptionCode,
	const uint64_t nFaultAddress, const uint32_t nKind, const char* const pszMessage)
{
	if (s_nWorkerState.load(std::memory_order_acquire) != 2)
		return;

	const DWORD nWorkerThread = s_nWorkerThreadId.load(std::memory_order_acquire);
	if (nWorkerThread != 0 && nWorkerThread == GetCurrentThreadId())
		return;

	s_Request.m_nExceptionCode = nExceptionCode;
	s_Request.m_nFaultAddress = nFaultAddress;
	s_Request.m_nKind = nKind;
	CopyMessage(s_Request.m_szMessage, pszMessage);
	s_Request.m_nFlags.store(nFlags, std::memory_order_release);

	SetEvent(s_hRequestEvent);
	WaitForSingleObject(s_hDoneEvent, CRASH_NOTIFY_WAIT_MS);
}

//-----------------------------------------------------------------------------
// Purpose: socket handle of a module's UDP socket, 0 when not open
//-----------------------------------------------------------------------------
static int32_t GetSocketHandle(const int nSocket)
{
	if (!g_pNetSockets)
		return 0;

	const netsocket_t* const pBase = g_pNetSockets->Base();
	const int nCount = g_pNetSockets->Count();

	if (nSocket < 0 || nSocket >= nCount || !pBase)
		return 0;

	return pBase[nSocket].hUDP;
}

static int32_t GetChannelSocketHandle(INetChannel* const pChannel, const int nFallbackModule)
{
	if (!pChannel)
		return 0;

	int32_t hSocket = GetSocketHandle(pChannel->GetSocket());
	if (!hSocket)
		hSocket = GetSocketHandle(nFallbackModule);

	return hSocket;
}

//-----------------------------------------------------------------------------
// Purpose: per-session token (KEK)
//-----------------------------------------------------------------------------
static uint64_t GenerateSessionToken()
{
	LARGE_INTEGER counter;
	QueryPerformanceCounter(&counter);

	uint64_t x = static_cast<uint64_t>(counter.QuadPart);
	x ^= static_cast<uint64_t>(GetTickCount64()) << 32;
	x ^= static_cast<uint64_t>(GetCurrentThreadId());
	x ^= reinterpret_cast<uintptr_t>(&s_nLocalToken);
	x += 0x9E3779B97F4A7C15ull * (++s_nTokenSeed);
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	x ^= x >> 31;
	return x ? x : 1;
}

//-----------------------------------------------------------------------------
// Purpose: refreshes the client-side crash target and token command
//-----------------------------------------------------------------------------
static void UpdateClientSession()
{
	if (IsDedicated() || !g_pClientState)
	{
		if (s_pTokenChannel)
		{
			s_pTokenChannel = nullptr;
			s_nLocalToken.store(0, std::memory_order_release);
			s_bTokenSentPrespawn = false;
			s_bTokenSentFull = false;
		}
		Target_Clear(s_ClientTarget);
		return;
	}

	CNetChan* const pChannel = g_pClientState->GetNetChannel();
	if (!pChannel)
	{
		if (s_pTokenChannel)
		{
			s_pTokenChannel = nullptr;
			s_nLocalToken.store(0, std::memory_order_release);
			s_bTokenSentPrespawn = false;
			s_bTokenSentFull = false;
		}
		Target_Clear(s_ClientTarget);
		return;
	}

	const netadr_t& remote = pChannel->GetRemoteAddress();
	if (s_pTokenChannel != pChannel || !s_TokenRemote.CompareAdr(remote))
	{
		const uint64_t nToken = GenerateSessionToken();
		s_pTokenChannel = pChannel;
		s_TokenRemote = remote;
		s_nLocalToken.store(nToken, std::memory_order_release);
		s_bTokenSentPrespawn = false;
		s_bTokenSentFull = false;
	}

	const uint64_t nToken = s_nLocalToken.load(std::memory_order_acquire);
	const SIGNONSTATE signonState = g_pClientState->GetSignonState();

	// CBaseClientState::Clear() resets m_NetChannel when SVC_ServerInfo is
	// processed (SIGNONSTATE_CONNECTED -> SIGNONSTATE_NEW), wiping any message
	// queued earlier. Send once at PRESPAWN (for load-time crashes) and again
	// at FULL (after signon/changelevel) so the server always has the token.
	if (signonState < SIGNONSTATE::SIGNONSTATE_PRESPAWN)
	{
		s_bTokenSentPrespawn = false;
		s_bTokenSentFull = false;
	}
	else if (signonState < SIGNONSTATE::SIGNONSTATE_FULL)
	{
		s_bTokenSentFull = false;
	}

	const bool bNeedSend = (!s_bTokenSentPrespawn && signonState >= SIGNONSTATE::SIGNONSTATE_PRESPAWN)
		|| (!s_bTokenSentFull && signonState >= SIGNONSTATE::SIGNONSTATE_FULL);

	if (bNeedSend && nToken && remote.GetType() == NA_IP && remote.GetPort() != 0)
	{
		char szCommand[64];
		snprintf(szCommand, sizeof(szCommand), "r1d_crashtoken %016llx", static_cast<unsigned long long>(nToken));
		NET_StringCmd message(szCommand);
		if (pChannel->SendNetMsg(message, true, false))
		{
			if (signonState >= SIGNONSTATE::SIGNONSTATE_PRESPAWN)
				s_bTokenSentPrespawn = true;
			if (signonState >= SIGNONSTATE::SIGNONSTATE_FULL)
				s_bTokenSentFull = true;
			DevMsg(eDLL_T::CLIENT, "CrashNotify: sent token %016llx at signon=%d to %s (sock=%d)\n",
				static_cast<unsigned long long>(nToken), static_cast<int>(signonState),
				remote.ToString(), GetChannelSocketHandle(pChannel, NS_CLIENT));
		}
	}

	sockaddr_in6 addr = {};
	const bool bHasAddr = nToken && NetAdrToDualStackSockAddr6(remote, addr);
	const int32_t hSocket = GetChannelSocketHandle(pChannel, NS_CLIENT);

	if (bHasAddr && hSocket)
		Target_Set(s_ClientTarget, addr, nToken, hSocket);
	else
		Target_Clear(s_ClientTarget);
}

//-----------------------------------------------------------------------------
// Purpose: refreshes the server-side crash target list from connected clients
//-----------------------------------------------------------------------------
static uint64_t FindClientToken(void* pClient, INetChannel* pChannel);

static void UpdateServerTargets()
{
	const bool bServer = g_pnSvClientSlotCount && g_pSvClientSlots;
	const int nClients = bServer ? SV_GetClientCount() : 0;

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (i >= nClients)
		{
			Target_Clear(s_ServerTargets[i]);
			continue;
		}

		IClient* const pClient = SV_GetClient(i);
		if (!pClient || !pClient->IsConnected())
		{
			Target_Clear(s_ServerTargets[i]);
			continue;
		}

		INetChannel* const pChannel = pClient->GetNetChannel();
		if (!pChannel)
		{
			Target_Clear(s_ServerTargets[i]);
			continue;
		}

		const uint64_t nToken = FindClientToken(pClient, pChannel);
		const netadr_t& remote = pChannel->GetRemoteAddress();
		sockaddr_in6 addr = {};
		const bool bHasAddr = nToken && NetAdrToDualStackSockAddr6(remote, addr);
		const int32_t hSocket = GetChannelSocketHandle(pChannel, NS_SERVER);

		if (bHasAddr && hSocket)
			Target_Set(s_ServerTargets[i], addr, nToken, hSocket);
		else
			Target_Clear(s_ServerTargets[i]);
	}
}

//-----------------------------------------------------------------------------
// Purpose: client token table (server side)
//-----------------------------------------------------------------------------
static void StoreClientToken(void* const pClient, INetChannel* const pChannel, const uint64_t nToken)
{
	std::lock_guard<std::mutex> lock(s_TokenMutex);

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_ClientTokens[i].m_pClient == pClient)
		{
			s_ClientTokens[i].m_pChannel = pChannel;
			s_ClientTokens[i].m_nToken = nToken;
			return;
		}
	}

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (!s_ClientTokens[i].m_pClient)
		{
			s_ClientTokens[i] = { pClient, pChannel, nToken };
			return;
		}
	}

	s_ClientTokens[s_nNextClientToken] = { pClient, pChannel, nToken };
	s_nNextClientToken = (s_nNextClientToken + 1) % MAX_TARGETS;
}

static void ClearClientToken(void* const pClient)
{
	if (!pClient)
		return;

	std::lock_guard<std::mutex> lock(s_TokenMutex);
	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_ClientTokens[i].m_pClient == pClient)
		{
			s_ClientTokens[i] = {};
			return;
		}
	}
}

static uint64_t FindClientToken(void* const pClient, INetChannel* const pChannel)
{
	std::lock_guard<std::mutex> lock(s_TokenMutex);

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_ClientTokens[i].m_pClient == pClient && s_ClientTokens[i].m_pChannel == pChannel)
			return s_ClientTokens[i].m_nToken;
	}

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: authoritative verified-crash userid tracker (server side)
//-----------------------------------------------------------------------------
static void MarkVerifiedCrashUserID(const int nUserID)
{
	if (nUserID < 0)
		return;
	std::lock_guard<std::mutex> lock(s_ReasonMutex);
	for (int i = 0; i < s_nVerifiedCrashCount; ++i)
	{
		if (s_VerifiedCrashUserIDs[i] == nUserID)
			return;
	}
	if (s_nVerifiedCrashCount < MAX_TARGETS)
		s_VerifiedCrashUserIDs[s_nVerifiedCrashCount++] = nUserID;
}

static bool ConsumeVerifiedCrashUserID(const int nUserID)
{
	if (nUserID < 0)
		return false;
	std::lock_guard<std::mutex> lock(s_ReasonMutex);
	for (int i = 0; i < s_nVerifiedCrashCount; ++i)
	{
		if (s_VerifiedCrashUserIDs[i] == nUserID)
		{
			s_VerifiedCrashUserIDs[i] = s_VerifiedCrashUserIDs[--s_nVerifiedCrashCount];
			return true;
		}
	}
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: handles an incoming connectionless crash packet
//-----------------------------------------------------------------------------
static void HandleIncomingCrashPacket(const int nSocket, const netpacket_t* const pPacket)
{
	const uint8_t* const pData = pPacket->data;
	const size_t nSize = pPacket->size > 0 ? static_cast<size_t>(pPacket->size) : 0;

	if (!pData || nSize < CRASH_NOTIFY_PACKET_SIZE || pData[5] != CRASH_NOTIFY_VERSION)
		return;

	uint64_t nToken = 0;
	uint32_t nExceptionCode = 0;
	uint32_t nKind = 0;
	uint64_t nFaultAddress = 0;
	memcpy(&nToken, pData + 8, sizeof(nToken));
	memcpy(&nExceptionCode, pData + 16, sizeof(nExceptionCode));
	memcpy(&nKind, pData + 20, sizeof(nKind));
	memcpy(&nFaultAddress, pData + 24, sizeof(nFaultAddress));

	char szMessage[64] = {};
	memcpy(szMessage, pData + 32, 63);
	szMessage[63] = '\0';

	if (!nToken)
		return;

	if (nSocket == NS_SERVER && pData[4] == C2S_CRASH_NOTIFY)
	{
		DevMsg(eDLL_T::SERVER, "CrashNotify: rx C2S_CRASH_NOTIFY from %s token=%016llx code=0x%08X\n",
			pPacket->from.ToString(), static_cast<unsigned long long>(nToken), nExceptionCode);
		if (!g_pnSvClientSlotCount || !g_pSvClientSlots)
			return;

		const int nClients = SV_GetClientCount();
		for (int i = 0; i < nClients; i++)
		{
			IClient* const pClient = SV_GetClient(i);
			if (!pClient || !pClient->IsConnected())
				continue;

			INetChannel* const pChannel = pClient->GetNetChannel();
			if (!pChannel || !pChannel->GetRemoteAddress().CompareAdr(pPacket->from, true))
				continue;

			const uint64_t nStored = FindClientToken(pClient, pChannel);
			if (!nStored || nStored != nToken)
				continue;

			const int nUserID = pClient->GetUserID();
			std::lock_guard<std::mutex> lock(s_PendingCrashMutex);
			for (int j = 0; j < s_nPendingClientCrashCount; ++j)
			{
				if (s_PendingClientCrashes[j].m_nUserID == nUserID)
					return; // Deduplicate burst packets.
			}
			if (s_nPendingClientCrashCount < MAX_TARGETS)
			{
				PendingClientCrash_t& entry = s_PendingClientCrashes[s_nPendingClientCrashCount++];
				entry.m_nUserID = nUserID;
				entry.m_nExceptionCode = nExceptionCode;
				entry.m_nFaultAddress = nFaultAddress;
				entry.m_nKind = nKind;
				CopyMessage(entry.m_szMessage, szMessage);
			}
			return;
		}
	}
	else if (nSocket == NS_CLIENT && pData[4] == S2C_SERVER_CRASH)
	{
		DevMsg(eDLL_T::CLIENT, "CrashNotify: rx S2C_SERVER_CRASH from %s token=%016llx code=0x%08X\n",
			pPacket->from.ToString(), static_cast<unsigned long long>(nToken), nExceptionCode);
		if (!g_pClientState)
			return;

		CNetChan* const pChannel = g_pClientState->GetNetChannel();
		if (!pChannel || !pChannel->GetRemoteAddress().CompareAdr(pPacket->from, true))
			return;

		const uint64_t nLocal = s_nLocalToken.load(std::memory_order_acquire);
		if (!nLocal || nLocal != nToken)
			return;

		std::lock_guard<std::mutex> lock(s_PendingCrashMutex);
		s_nPendingServerCrashKind = nKind;
		s_nPendingServerCrashCode = nExceptionCode;
		s_nPendingServerCrashAddr = nFaultAddress;
		CopyMessage(s_szPendingServerCrashMsg, szMessage);
		s_bPendingServerCrash.store(true, std::memory_order_release);
	}
}

//-----------------------------------------------------------------------------
// Purpose: drains crash notifications received since the last host frame
//-----------------------------------------------------------------------------
static void ReadPendingCrashNotifications()
{
	if (s_bPendingServerCrash.exchange(false, std::memory_order_acq_rel))
	{
		uint32_t nKind = 0;
		uint32_t nCode = 0;
		uint64_t nAddr = 0;
		char szMsg[64] = {};
		{
			std::lock_guard<std::mutex> lock(s_PendingCrashMutex);
			nKind = s_nPendingServerCrashKind;
			nCode = s_nPendingServerCrashCode;
			nAddr = s_nPendingServerCrashAddr;
			CopyMessage(szMsg, s_szPendingServerCrashMsg);
		}

		if (g_pClientState && g_pClientState->GetNetChannel())
		{
			if (nKind == 1)
				Msg(eDLL_T::CLIENT, "Server fatal engine error: %s\n", szMsg[0] ? szMsg : "Server crashed");
			else
				Msg(eDLL_T::CLIENT, "Server crashed: exception 0x%08X at 0x%016llX (%s)\n",
					nCode, static_cast<unsigned long long>(nAddr), szMsg[0] ? szMsg : "Server crashed");

			COM_ExplainDisconnection(true, "%s", DISCONNECT_REASON_SERVER_CRASHED);
			Host_Disconnect(true, DISCONNECT_REASON_SERVER_CRASHED);
		}
	}

	PendingClientCrash_t localBatch[MAX_TARGETS];
	int nBatchCount = 0;
	{
		std::lock_guard<std::mutex> lock(s_PendingCrashMutex);
		nBatchCount = s_nPendingClientCrashCount;
		for (int i = 0; i < nBatchCount; ++i)
			localBatch[i] = s_PendingClientCrashes[i];
		s_nPendingClientCrashCount = 0;
	}

	if (nBatchCount > 0 && g_pnSvClientSlotCount && g_pSvClientSlots)
	{
		const int nClients = SV_GetClientCount();
		for (int b = 0; b < nBatchCount; ++b)
		{
			const PendingClientCrash_t& crash = localBatch[b];
			for (int i = 0; i < nClients; i++)
			{
				IClient* const pClient = SV_GetClient(i);
				if (!pClient || !pClient->IsConnected() || pClient->GetUserID() != crash.m_nUserID)
					continue;

				if (crash.m_nKind == 1)
				{
					Msg(eDLL_T::SERVER, "Client '%s' (userid %d) crashed (engine error): %s\n",
						pClient->GetClientName(), crash.m_nUserID, crash.m_szMessage);
				}
				else
				{
					Msg(eDLL_T::SERVER, "Client '%s' (userid %d) crashed: exception 0x%08X at 0x%016llX\n",
						pClient->GetClientName(), crash.m_nUserID, crash.m_nExceptionCode,
						static_cast<unsigned long long>(crash.m_nFaultAddress));
				}

				MarkVerifiedCrashUserID(crash.m_nUserID);
				pClient->Disconnect(1, "%s", DISCONNECT_REASON_CRASHED);
				break;
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: runs every host frame on the engine thread
//-----------------------------------------------------------------------------
static void CrashNotify_Frame(double)
{
	CrashNotify_EnsureWorker();
	UpdateClientSession();
	UpdateServerTargets();
	ReadPendingCrashNotifications();
}

//-----------------------------------------------------------------------------
// Purpose: authoritative disconnect reason classification (unspoofable)
//-----------------------------------------------------------------------------
static int ClassifyDisconnectReason(const int nUserID, const char* const pszReason)
{
	// Only token-authenticated C2S_CRASH_NOTIFY packets produce CRASHED.
	if (ConsumeVerifiedCrashUserID(nUserID))
		return PLAYER_DISCONNECT_CRASHED;

	// Admin kicks and client-sent net_disconnect messages can never claim timeout.
	if (!s_bInAdminKick && !s_bInClientNetDisconnect && pszReason && strcmp(pszReason, "#DISCONNECT_TIMEDOUT") == 0)
		return PLAYER_DISCONNECT_TIMEDOUT;

	return PLAYER_DISCONNECT_LEFT;
}

//-----------------------------------------------------------------------------
// Purpose: server VScript native used by mp/_base_gametype.nut
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetPlayerDisconnectReason(HSQUIRRELVM v)
{
	SQInteger nUserID = -1;
	if (SQ_FAILED(sq_getinteger(v, 2, &nUserID)))
		return sq_throwerror(v, "userid must be an integer");

	sq_pushinteger(v, CrashNotify_GetDisconnectReason(static_cast<int>(nUserID)));
	return 1;
}

static void CrashNotify_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetPlayerDisconnectReason,
		"Returns why a disconnected player left: 0 left, 1 timed out, 2 crashed",
		"int", "int userid", ".i", 2);
}

static bool NetChan_IsTimedOut(INetChannel* const pChannel)
{
	if (!pChannel)
		return false;
	void** const pVtable = *reinterpret_cast<void***>(pChannel);
	if (!pVtable || !pVtable[NETCHAN_IS_TIMED_OUT_SLOT])
		return false;
	using IsTimedOutFn = bool(__fastcall*)(INetChannel*);
	return reinterpret_cast<IsTimedOutFn>(pVtable[NETCHAN_IS_TIMED_OUT_SLOT])(pChannel);
}

} // namespace

//-----------------------------------------------------------------------------
// Public interface
//-----------------------------------------------------------------------------
CCrashNotifyAdminKickScope::CCrashNotifyAdminKickScope()
	: m_bPrev(s_bInAdminKick)
{
	s_bInAdminKick = true;
}

CCrashNotifyAdminKickScope::~CCrashNotifyAdminKickScope()
{
	s_bInAdminKick = m_bPrev;
}

void CrashNotify_OnFatalException(const uint32_t nExceptionCode, const uint64_t nFaultAddress)
{
	if (s_bNoticeSent.exchange(true, std::memory_order_acq_rel))
		return;

	CrashNotify_Signal(CRASH_FLAG_CLIENT | CRASH_FLAG_SERVER, nExceptionCode, nFaultAddress, 0, nullptr);
}

void CrashNotify_OnEngineError(const char* const pszMessage, const bool bDedicated)
{
	if (s_bNoticeSent.exchange(true, std::memory_order_acq_rel))
		return;

	if (bDedicated)
	{
		CrashNotify_Signal(CRASH_FLAG_SERVER, 0, 0, 1, pszMessage ? pszMessage : "Server engine error");
		if (v_CrashNotify_CloseAllSockets)
			v_CrashNotify_CloseAllSockets();
		return;
	}

	// Listen server or client: notify both any remote server and any remote
	// clients connected to this process, then cleanly shut down channels.
	CrashNotify_Signal(CRASH_FLAG_CLIENT | CRASH_FLAG_SERVER, 0, 0, 1,
		pszMessage ? pszMessage : "Client engine error");

	if (g_pClientState && g_pClientState->GetNetChannel())
		Host_Disconnect(true, DISCONNECT_REASON_CRASHED);
}

bool CrashNotify_HandleClientCommand(void* const pClient, const char* const pszCommand)
{
	static constexpr char PREFIX[] = "r1d_crashtoken ";
	constexpr size_t PREFIX_LEN = sizeof(PREFIX) - 1;

	if (!pszCommand || strncmp(pszCommand, PREFIX, PREFIX_LEN) != 0)
		return false;

	IClient* const pIClient = static_cast<IClient*>(pClient);
	if (!pIClient)
		return true;

	const char* p = pszCommand + PREFIX_LEN;
	uint64_t nToken = 0;
	int nDigits = 0;

	while (nDigits < 16 && *p)
	{
		char c = *p;
		int nValue;
		if (c >= '0' && c <= '9')
			nValue = c - '0';
		else if (c >= 'a' && c <= 'f')
			nValue = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			nValue = c - 'A' + 10;
		else
			break;

		nToken = (nToken << 4) | static_cast<uint64_t>(nValue);
		++nDigits;
		++p;
	}

	INetChannel* const pChannel = pIClient->GetNetChannel();
	if (nDigits == 16 && *p == '\0' && nToken != 0 && pChannel)
	{
		StoreClientToken(pClient, pChannel, nToken);
		DevMsg(eDLL_T::SERVER, "CrashNotify: stored token %016llx for userid=%d remote=%s\n",
			static_cast<unsigned long long>(nToken), pIClient->GetUserID(), pChannel->GetRemoteAddress().ToString());
	}

	return true;
}

void CrashNotify_RecordDisconnectReason(const int nUserID, const char* const pszReason)
{
	const int nReason = ClassifyDisconnectReason(nUserID, pszReason);

	std::lock_guard<std::mutex> lock(s_ReasonMutex);

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_DisconnectReasons[i].m_nUserID == nUserID && s_DisconnectReasons[i].m_nSequence != 0)
		{
			s_DisconnectReasons[i].m_nReason = nReason;
			s_DisconnectReasons[i].m_nSequence = ++s_nReasonSequence;
			return;
		}
	}

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_DisconnectReasons[i].m_nSequence == 0)
		{
			s_DisconnectReasons[i] = { nUserID, nReason, ++s_nReasonSequence };
			return;
		}
	}

	s_DisconnectReasons[s_nNextReasonEntry] = { nUserID, nReason, ++s_nReasonSequence };
	s_nNextReasonEntry = (s_nNextReasonEntry + 1) % MAX_TARGETS;
}

int CrashNotify_GetDisconnectReason(const int nUserID)
{
	std::lock_guard<std::mutex> lock(s_ReasonMutex);

	uint32_t nBestSequence = 0;
	int nBestReason = PLAYER_DISCONNECT_LEFT;

	for (int i = 0; i < MAX_TARGETS; i++)
	{
		if (s_DisconnectReasons[i].m_nUserID == nUserID && s_DisconnectReasons[i].m_nSequence > nBestSequence)
		{
			nBestSequence = s_DisconnectReasons[i].m_nSequence;
			nBestReason = s_DisconnectReasons[i].m_nReason;
		}
	}

	return nBestReason;
}

//-----------------------------------------------------------------------------
// Hooks
//-----------------------------------------------------------------------------

// Net_GetPacket (engine.dll + 0x200920): consumes crash packets before native
// OOB handlers see them.
static char*(__fastcall* v_CrashNotify_NET_GetPacket)(int, void*, char);

static char* __fastcall CrashNotify_NET_GetPacket_Hook(const int nSocket, void* const pBuffer, const char bEncrypted)
{
	for (;;)
	{
		char* const pRaw = v_CrashNotify_NET_GetPacket(nSocket, pBuffer, bEncrypted);
		if (!pRaw)
			return nullptr;

		netpacket_t* const pPacket = reinterpret_cast<netpacket_t*>(pRaw);
		if (pPacket && pPacket->data && pPacket->size >= static_cast<int>(CONNECTIONLESS_HEADER_SIZE) + 1)
		{
			uint32_t nHeader = 0;
			memcpy(&nHeader, pPacket->data, sizeof(nHeader));
			if (nHeader == CONNECTIONLESS_HEADER)
			{
				const uint8_t nType = pPacket->data[CONNECTIONLESS_HEADER_SIZE];
				if (nType == C2S_CRASH_NOTIFY || nType == S2C_SERVER_CRASH)
				{
					HandleIncomingCrashPacket(nSocket, pPacket);
					continue;
				}
			}
		}

		return pRaw;
	}
}

DECLARE_HOOK(VCrashNotify_NET_GetPacket, "engine.dll + 0x200920 : 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 63 F1 41 0F B6 E8 48 8B",
	&v_CrashNotify_NET_GetPacket, &CrashNotify_NET_GetPacket_Hook);

// CBaseClientState::Disconnect (engine.dll + 0x5FD60): native callers pass a
// null reason (notably disconnect, quit, changelevel), so CNetChan::Shutdown
// skipped sending net_disconnect. Provide "Disconnect by user." when null,
// while preserving "#DISCONNECT_TIMEDOUT" if the channel already timed out.
static char(__fastcall* v_CrashNotify_CBaseClientState_Disconnect)(CBaseClientState*, char, const char*);

static char __fastcall CrashNotify_CBaseClientState_Disconnect_Hook(CBaseClientState* const pState, const char bShowMainMenu, const char* pszReason)
{
	if (!pszReason || !*pszReason)
	{
		CNetChan* const pChannel = pState ? pState->GetNetChannel() : nullptr;
		if (pChannel && NetChan_IsTimedOut(pChannel))
			pszReason = "#DISCONNECT_TIMEDOUT";
		else
			pszReason = "Disconnect by user.";
	}

	return v_CrashNotify_CBaseClientState_Disconnect(pState, bShowMainMenu, pszReason);
}

DECLARE_HOOK(VCrashNotify_CBaseClientState__Disconnect, "engine.dll + 0x5FD60 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 33 ED C7 81",
	&v_CrashNotify_CBaseClientState_Disconnect, &CrashNotify_CBaseClientState_Disconnect_Hook);

// CNetChan::Shutdown (engine.dll + 0x1EFBF0): native sends net_disconnect
// once on the unreliable stream and immediately tears down the channel, so a
// single lost UDP packet left the server waiting ~60s to time the client out.
// Transmit 2 extra unreliable copies before native sends the 3rd.
DECLARE_HOOK(VCrashNotify_CNetChan__Shutdown,
	"engine.dll + 0x1EFBF0 : 44 88 44 24 18 48 89 54 24 10 48 89 4C 24 08 48 83 EC 58 48 8B 44 24 60",
	[](auto& hook, void* pChannel, const char* pszReason, uint8_t bSendDisconnect) -> void*
{
	const uint8* const pNoDisc = g_ppNetNoDisconnectCvar ? *g_ppNetNoDisconnectCvar : nullptr;
	const bool bNoDisc = pNoDisc && (*reinterpret_cast<const int*>(pNoDisc + 0x64) != 0);
	if (pChannel && pszReason && pszReason[0] && v_NetChan_WriteMsgType && v_NetChan_WriteString && !bNoDisc)
	{
		uint8_t* const pBytes = static_cast<uint8_t*>(pChannel);
		if (*reinterpret_cast<const int*>(pBytes + NETCHAN_SOCKET_OFFSET) >= 0)
		{
			void** const pVtable = *reinterpret_cast<void***>(pChannel);
			if (pVtable && pVtable[NETCHAN_CLEAR_SLOT] && pVtable[NETCHAN_TRANSMIT_SLOT])
			{
				using ClearFn = void(__fastcall*)(void*);
				using TransmitFn = bool(__fastcall*)(void*, bool);
				const auto fnClear = reinterpret_cast<ClearFn>(pVtable[NETCHAN_CLEAR_SLOT]);
				const auto fnTransmit = reinterpret_cast<TransmitFn>(pVtable[NETCHAN_TRANSMIT_SLOT]);
				void* const pUnreliable = pBytes + NETCHAN_UNRELIABLE_STREAM_OFFSET;

				for (int i = 0; i < NET_DISCONNECT_BURST_EXTRA; ++i)
				{
					fnClear(pChannel);
					v_NetChan_WriteMsgType(1, pUnreliable);
					v_NetChan_WriteString(pUnreliable, pszReason);
					fnTransmit(pChannel, false);
				}
			}
		}
	}

	return hook.Original(pChannel, pszReason, bSendDisconnect);
});

// CBaseClient::ConnectionClosing (engine.dll + 0x144A40): marks disconnects
// initiated by a client-sent net_disconnect message so an untrusted client
// cannot spoof "#DISCONNECT_TIMEDOUT" or "#DISCONNECT_CRASHED".
DECLARE_HOOK(VCrashNotify_CBaseClient__ConnectionClosing,
	"engine.dll + 0x144A40 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 41 0F B6 F0 48 8B DA 48 8B",
	[](auto& hook, void* pClient, const char* pszReason, uint8_t bSilent) -> int64
{
	const bool bPrev = s_bInClientNetDisconnect;
	s_bInClientNetDisconnect = true;
	const int64 nResult = hook.Original(pClient, pszReason, bSilent);
	s_bInClientNetDisconnect = bPrev;
	return nResult;
});

// CBaseClient::PerformDisconnection (engine.dll + 0x143460): records the
// authoritative reason before native cleanup and clears the client's stale token.
static __int64(__fastcall* v_CrashNotify_CBaseClient_PerformDisconnection)(void*, const char*, unsigned char);

static __int64 __fastcall CrashNotify_CBaseClient_PerformDisconnection_Hook(void* const pClient, const char* const pszReason, const unsigned char nFlags)
{
	if (pClient)
	{
		const int nUserID = *reinterpret_cast<const int*>(static_cast<const uint8_t*>(pClient) + BASE_CLIENT_USERID_OFFSET);
		CrashNotify_RecordDisconnectReason(nUserID, pszReason);
		ClearClientToken(static_cast<uint8_t*>(pClient) + 8);
	}

	return v_CrashNotify_CBaseClient_PerformDisconnection(pClient, pszReason, nFlags);
}

DECLARE_HOOK(VCrashNotify_CBaseClient__PerformDisconnection,
	"engine.dll + 0x143460 : 40 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 78 45 0F B6 F8",
	&v_CrashNotify_CBaseClient_PerformDisconnection, &CrashNotify_CBaseClient_PerformDisconnection_Hook);

ON_DLL_LOAD("engine.dll", VCrashNotifyBindings, [](CModule&)
{
	Host_AddFrameCallback(&CrashNotify_Frame);
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &CrashNotify_RegisterServerFunctions);
	Module_CheckedRVA(g_EngineDll, 0x2024E0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8B 0D ?? ?? ?? ??").GetPtr(v_CrashNotify_CloseAllSockets);
	v_NetChan_WriteMsgType = g_EngineDll.Offset(0x205E00).RCast<void(*)(int, void*)>();
	v_NetChan_WriteString = g_EngineDll.Offset(0x278CA0).RCast<void(*)(void*, const char*)>();
	g_ppNetNoDisconnectCvar = g_EngineDll.Offset(0x2A73B20).RCast<const uint8* const*>();
});
