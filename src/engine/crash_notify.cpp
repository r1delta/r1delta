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
#include "common/netmessages.h"
#include "common/protocol.h"
#include "inetchannel.h"
#include "tier1/netadr.h"
#include "vscript/vscript.h"

namespace
{

constexpr int MAX_TARGETS = 64;
constexpr DWORD CRASH_NOTIFY_WAIT_MS = 300;
constexpr ptrdiff_t BASE_CLIENT_USERID_OFFSET = 0x98; // CBaseClient::m_UserID

enum : uint32_t
{
	CRASH_FLAG_CLIENT = 1u << 0, // client -> its remote server
	CRASH_FLAG_SERVER = 1u << 1, // server -> every connected remote client
};

// A target address and session token, written on the engine thread and read
// by the notifier thread. Double buffered so the reader always copies a slot
// the writer is not modifying.
struct CrashTargetData_t
{
	uint8_t m_bValid;
	uint32_t m_nAddrLen;
	uint64_t m_nToken;
	int32_t m_hSocket;
	sockaddr_storage m_Addr;
};

struct CrashTarget_t
{
	std::atomic<uint32_t> m_nActive{ 0 };
	CrashTargetData_t m_Buffers[2];
};

// CrashTarget_t is zero-initialized statically below; the double buffer is
// written before the active index is published.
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
static bool s_bTokenSent = false;
static uint64_t s_nTokenSeed = 0;

// Pending incoming notifications, drained by the host frame callback.
static std::atomic<bool> s_bPendingServerCrash{ false };
static std::atomic<int> s_nPendingCrashUserID{ -1 };
static std::atomic<uint32_t> s_nPendingCrashCode{ 0 };
static std::atomic<uint64_t> s_nPendingCrashAddress{ 0 };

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

// Last disconnect reason per userid (server side, for the script notification).
struct DisconnectReasonEntry_t
{
	int m_nUserID;
	int m_nReason;
	uint32_t m_nSequence;
};
static DisconnectReasonEntry_t s_DisconnectReasons[MAX_TARGETS] = {};
static uint32_t s_nReasonSequence = 0;
static int s_nNextReasonEntry = 0;
static std::mutex s_ReasonMutex;

static void(*v_CrashNotify_CloseAllSockets)() = nullptr;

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
// Purpose: target snapshot writer (engine thread)
//-----------------------------------------------------------------------------
static void Target_Set(CrashTarget_t& target, const sockaddr_storage& addr, const uint32_t nAddrLen,
	const uint64_t nToken, const int32_t hSocket)
{
	const uint32_t nActive = target.m_nActive.load(std::memory_order_relaxed);
	const uint32_t nNext = nActive ^ 1u;
	CrashTargetData_t& data = target.m_Buffers[nNext];

	data.m_bValid = 1;
	data.m_nAddrLen = nAddrLen;
	data.m_nToken = nToken;
	data.m_hSocket = hSocket;
	data.m_Addr = addr;

	target.m_nActive.store(nNext, std::memory_order_release);
}

static void Target_Clear(CrashTarget_t& target)
{
	const uint32_t nActive = target.m_nActive.load(std::memory_order_relaxed);
	const uint32_t nNext = nActive ^ 1u;
	CrashTargetData_t& data = target.m_Buffers[nNext];

	data.m_bValid = 0;
	data.m_nAddrLen = 0;
	data.m_nToken = 0;
	data.m_hSocket = 0;
	memset(&data.m_Addr, 0, sizeof(data.m_Addr));

	target.m_nActive.store(nNext, std::memory_order_release);
}

static bool Target_Read(const CrashTarget_t& target, CrashTargetData_t& out)
{
	const uint32_t nActive = target.m_nActive.load(std::memory_order_acquire);
	out = target.m_Buffers[nActive];
	return out.m_bValid != 0 && out.m_nToken != 0 && out.m_hSocket != 0 &&
		out.m_nAddrLen > 0 && out.m_nAddrLen <= sizeof(sockaddr_storage);
}

//-----------------------------------------------------------------------------
// Purpose: sends one connectionless crash packet from the notifier thread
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

	::sendto(static_cast<SOCKET>(static_cast<intptr_t>(target.m_hSocket)),
		reinterpret_cast<const char*>(buffer), static_cast<int>(sizeof(buffer)), 0,
		reinterpret_cast<const sockaddr*>(&target.m_Addr), static_cast<int>(target.m_nAddrLen));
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

static uint32_t SockAddrLength(const sockaddr_storage& addr)
{
	if (addr.ss_family == AF_INET)
		return sizeof(sockaddr_in);
	if (addr.ss_family == AF_INET6)
		return sizeof(sockaddr_in6);
	return 0;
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
			s_bTokenSent = false;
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
			s_bTokenSent = false;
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
		s_bTokenSent = false;
	}

	const uint64_t nToken = s_nLocalToken.load(std::memory_order_acquire);
	const SIGNONSTATE signonState = g_pClientState->GetSignonState();

	if (signonState < SIGNONSTATE::SIGNONSTATE_CONNECTED)
		s_bTokenSent = false;

	if (!s_bTokenSent && nToken && signonState >= SIGNONSTATE::SIGNONSTATE_CONNECTED
		&& remote.GetType() == NA_IP && remote.GetPort() != 0)
	{
		char szCommand[64];
		snprintf(szCommand, sizeof(szCommand), "r1d_crashtoken %016llx", static_cast<unsigned long long>(nToken));
		NET_StringCmd message(szCommand);
		if (pChannel->SendNetMsg(message, false, false))
			s_bTokenSent = true;
	}

	sockaddr_storage addr = {};
	if (nToken && remote.GetType() == NA_IP && remote.GetPort() != 0)
		remote.ToSockadr(reinterpret_cast<sockaddr*>(&addr));

	const uint32_t nAddrLen = SockAddrLength(addr);
	const int32_t hSocket = GetChannelSocketHandle(pChannel, NS_CLIENT);

	if (nToken && nAddrLen && hSocket)
		Target_Set(s_ClientTarget, addr, nAddrLen, nToken, hSocket);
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
		sockaddr_storage addr = {};
		if (nToken && remote.GetType() == NA_IP && remote.GetPort() != 0)
			remote.ToSockadr(reinterpret_cast<sockaddr*>(&addr));

		const uint32_t nAddrLen = SockAddrLength(addr);
		const int32_t hSocket = GetChannelSocketHandle(pChannel, NS_SERVER);

		if (nToken && nAddrLen && hSocket)
			Target_Set(s_ServerTargets[i], addr, nAddrLen, nToken, hSocket);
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

	if (!nToken)
		return;

	if (nSocket == NS_SERVER && pData[4] == C2S_CRASH_NOTIFY)
	{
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

			s_nPendingCrashCode.store(nExceptionCode, std::memory_order_relaxed);
			s_nPendingCrashAddress.store(nFaultAddress, std::memory_order_relaxed);
			s_nPendingCrashUserID.store(pClient->GetUserID(), std::memory_order_release);
			(void)nKind;
			return;
		}
	}
	else if (nSocket == NS_CLIENT && pData[4] == S2C_SERVER_CRASH)
	{
		if (!g_pClientState)
			return;

		CNetChan* const pChannel = g_pClientState->GetNetChannel();
		if (!pChannel || !pChannel->GetRemoteAddress().CompareAdr(pPacket->from, true))
			return;

		const uint64_t nLocal = s_nLocalToken.load(std::memory_order_acquire);
		if (!nLocal || nLocal != nToken)
			return;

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
		if (g_pClientState && g_pClientState->GetNetChannel())
		{
			COM_ExplainDisconnection(true, "%s", DISCONNECT_REASON_SERVER_CRASHED);
			Host_Disconnect(true, DISCONNECT_REASON_SERVER_CRASHED);
		}
	}

	const int nUserID = s_nPendingCrashUserID.exchange(-1, std::memory_order_acq_rel);
	if (nUserID >= 0 && g_pnSvClientSlotCount && g_pSvClientSlots)
	{
		const int nClients = SV_GetClientCount();
		for (int i = 0; i < nClients; i++)
		{
			IClient* const pClient = SV_GetClient(i);
			if (!pClient || !pClient->IsConnected() || pClient->GetUserID() != nUserID)
				continue;

			const uint32_t nExceptionCode = s_nPendingCrashCode.load(std::memory_order_relaxed);
			const uint64_t nFaultAddress = s_nPendingCrashAddress.load(std::memory_order_relaxed);

			Msg(eDLL_T::SERVER, "Client '%s' (userid %d) crashed: exception 0x%08X at 0x%016llX\n",
				pClient->GetClientName(), nUserID, nExceptionCode,
				static_cast<unsigned long long>(nFaultAddress));
			pClient->Disconnect(1, "%s", DISCONNECT_REASON_CRASHED);
			break;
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
// Purpose: disconnect reason classification (left / timed out / crashed)
//-----------------------------------------------------------------------------
static bool ContainsNoCase(const char* const pszText, const char* const pszNeedle)
{
	const size_t nNeedleLen = strlen(pszNeedle);
	if (nNeedleLen == 0)
		return true;

	for (const char* p = pszText; *p; ++p)
	{
		if (_strnicmp(p, pszNeedle, nNeedleLen) == 0)
			return true;
	}

	return false;
}

static int ClassifyDisconnectReason(const char* const pszReason)
{
	if (!pszReason || !*pszReason)
		return PLAYER_DISCONNECT_LEFT;

	if (ContainsNoCase(pszReason, "crashed") || ContainsNoCase(pszReason, "DISCONNECT_CRASHED"))
		return PLAYER_DISCONNECT_CRASHED;

	if (ContainsNoCase(pszReason, "DISCONNECT_TIMEDOUT") || ContainsNoCase(pszReason, "timed out"))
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

} // namespace

//-----------------------------------------------------------------------------
// Public interface
//-----------------------------------------------------------------------------
void CrashNotify_OnFatalException(const uint32_t nExceptionCode, const uint64_t nFaultAddress)
{
	// A controlled Sys_ErrorV already sent its notice before the engine
	// raised the fatal-error exception.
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
		StoreClientToken(pClient, pChannel, nToken);

	return true;
}

void CrashNotify_RecordDisconnectReason(const int nUserID, const char* const pszReason)
{
	const int nReason = ClassifyDisconnectReason(pszReason);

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

// Net_GetPacket (engine.dll + 0x200920): every received datagram enters
// through here, including server_local's engine-server interface and the
// client's socket loop. Crash packets are consumed before the native OOB
// handlers see them.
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

// CBaseClientState::Disconnect (engine.dll + 0x5FD60): native callers
// pass a null reason (notably the disconnect command and changelevel), and
// CNetChan::Shutdown only sends net_disconnect when the reason is non-null.
// Give every client-initiated disconnect a reason so the server sees it and
// does not fall back to #DISCONNECT_TIMEDOUT.
static char(__fastcall* v_CrashNotify_CBaseClientState_Disconnect)(CBaseClientState*, char, const char*);

static char __fastcall CrashNotify_CBaseClientState_Disconnect_Hook(CBaseClientState* const pState, const char bShowMainMenu, const char* pszReason)
{
	if (!pszReason || !*pszReason)
		pszReason = "Disconnect by user.";

	return v_CrashNotify_CBaseClientState_Disconnect(pState, bShowMainMenu, pszReason);
}

DECLARE_HOOK(VCrashNotify_CBaseClientState__Disconnect, "engine.dll + 0x5FD60 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 33 ED C7 81",
	&v_CrashNotify_CBaseClientState_Disconnect, &CrashNotify_CBaseClientState_Disconnect_Hook);

// CBaseClient::PerformDisconnection (engine.dll + 0x143460): records the
// reason before the native event/cleanup runs so CodeCallback_OnClientDisconnected
// can ask for it.
static __int64(__fastcall* v_CrashNotify_CBaseClient_PerformDisconnection)(void*, const char*, unsigned char);

static __int64 __fastcall CrashNotify_CBaseClient_PerformDisconnection_Hook(void* const pClient, const char* const pszReason, const unsigned char nFlags)
{
	if (pClient)
	{
		const int nUserID = *reinterpret_cast<const int*>(static_cast<const uint8_t*>(pClient) + BASE_CLIENT_USERID_OFFSET);
		CrashNotify_RecordDisconnectReason(nUserID, pszReason);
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
});
