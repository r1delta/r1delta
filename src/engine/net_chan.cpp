//=============================================================================//
//
// Purpose: Native CNetChan packet/message processing and reliable fragments.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include <mutex>
#include <unordered_map>
#include <typeinfo>
#include "tier1/convar.h"
#include "engine/net_ws.h"
#include "engine/net_chan.h"
#include "engine/server/sv_client.h"
#include "common/protocol.h"
#include "inetchannel.h"
#include "networksystem/p2p/p2p_identity.h"


// The engine's formatter rotates through 4 buffers of 128 characters; the
// attested form uses its own ring of the same depth.
static constexpr int P2P_ADDRESS_RING = 4;
static constexpr size_t P2P_ADDRESS_LENGTH = 128;

//-----------------------------------------------------------------------------
// Purpose: CNetChan::GetAddress; an identified P2P peer reads as the
//          IPv4-mapped form of its attested address, in the engine's own
//          "[addr]:port" format, so status, kick messages and scripts show
//          the routable address instead of the transport's fake one
//-----------------------------------------------------------------------------
DECLARE_HOOK(P2P_GetAddress, "engine.dll + 0x1F0E30 : 48 89 4C 24 08 48 83 EC 28 48 8B 44 24 30 48 05 E4 00 00 00 33 D2",
	[](auto& hook, const CNetChan* const thisptr) -> const char*
{
	const netadr_t& remote = thisptr->remote_address;

	uint32 nAttested = 0;
	if (remote.GetType() != NA_IP || !p2p::LookupIdentityIpv4(remote.ip, nAttested))
		return hook.Original(thisptr);

	static thread_local char s_szRing[P2P_ADDRESS_RING][P2P_ADDRESS_LENGTH];
	static thread_local int s_nSlot = 0;

	char* const pszOut = s_szRing[s_nSlot];
	s_nSlot = (s_nSlot + 1) % P2P_ADDRESS_RING;

	snprintf(pszOut, P2P_ADDRESS_LENGTH, "[::ffff:%u.%u.%u.%u]:%u", (nAttested >> 24) & 0xFF, (nAttested >> 16) & 0xFF,
		(nAttested >> 8) & 0xFF, nAttested & 0xFF, remote.GetPort());
	return pszOut;
});

//-----------------------------------------------------------------------------
// Purpose: aborts the peer's message processing without deleting the channel
//          under a caller outside the native processing loop
//-----------------------------------------------------------------------------
bool CNetChan::AbortMessageProcessing(const char* const pszReason)
{
	// Outside Process the handler's disconnect deletes the channel at once,
	// under the caller's feet.
	if (!m_bProcessingMessages)
		return false;

	INetChannelHandler* const pHandler = m_MessageHandler;
	if (!pHandler)
		return false;

	pHandler->ConnectionCrashed(pszReason);
	return true;
}

static CMemory g_pSubChannelDiscardRead;


static ConVar net_chan_limit_msec("net_chan_limit_msec", "225", FCVAR_GAMEDLL | FCVAR_CHEAT,
	"Netchannel processing is limited to so many milliseconds, abort connection if exceeding budget");

// Nested processing calls tracked per thread (ProcessPacket ->
// _ProcessMessages, plus the reliable stream reassembly in between).
constexpr int MAX_PROCESSING_DEPTH = 8;

// Below one millisecond the budget never applies.
constexpr int64 MIN_BUDGET_MSEC = 1;

constexpr const char* PROCESSING_TIME_CRASH_REASON = "Max processing time reached";

//-----------------------------------------------------------------------------
// One measured processing call. The destructor hook marks every frame of a
// channel it destroys, so no frame touches a deleted channel afterwards.
//-----------------------------------------------------------------------------
struct NetChanProcessingFrame_t
{
	const CNetChan* m_pChannel;
	bool m_bDeleted;
	bool m_bCrashed;
};

static thread_local NetChanProcessingFrame_t s_ProcessingFrames[MAX_PROCESSING_DEPTH];
static thread_local int s_nProcessingDepth = 0;

static int64 NetChan_PerformanceFrequency(void)
{
	static const int64 s_nFrequency = []()
	{
		LARGE_INTEGER frequency;
		QueryPerformanceFrequency(&frequency);
		return frequency.QuadPart;
	}();

	return s_nFrequency;
}

static int64 NetChan_Now(void)
{
	LARGE_INTEGER counter;
	QueryPerformanceCounter(&counter);
	return counter.QuadPart;
}

// How a processing call on a channel is accounted.
enum class NetChanAccounting_t
{
	NONE,   // not measured
	SIGNON, // measured and logged, never charged: the client is still signing on
	BUDGET, // charged against net_chan_limit_msec
};

// Longest processing calls of each channel whose client is signing on,
// logged when the client is active (or dropped).
struct NetChanSignonTime_t
{
	int64 m_nLongestMsec;
	int64 m_nTotalMsec;
	int m_nCalls;
};

static std::mutex s_SignonTimesMutex;
static std::unordered_map<const CNetChan*, NetChanSignonTime_t> s_SignonTimes;

//-----------------------------------------------------------------------------
// Purpose: whether the channel's message handler is a game client that has
//          not reached SIGNONSTATE_FULL
//-----------------------------------------------------------------------------
static bool NetChan_IsClientSigningOn(const CNetChan* const pChannel)
{
	INetChannelHandler* const pHandler = pChannel->GetMsgHandler();

	if (!pHandler || typeid(*pHandler) != typeid(CGameClient))
		return false;

	return CBaseClient::FromIClient(static_cast<IClient*>(pHandler))->GetSignonState() != SIGNONSTATE::SIGNONSTATE_FULL;
}

//-----------------------------------------------------------------------------
// Purpose: how a call on this channel is accounted. Measured: a budget is set,
//          the channel belongs to the server socket and talks to a remote peer
//          (a listen server's own client is never dropped), and a frame is
//          free. Charged: its client is fully connected. During signon the
//          server's own work for the joining player (spawn, the connect
//          script callbacks, which loop over every player) runs inside the
//          processing of the client's signon messages; it is the server's
//          cost, not a flood by the client (docs/PLAYERS64.md, defect 5).
//-----------------------------------------------------------------------------
static NetChanAccounting_t NetChan_GetAccounting(const CNetChan* const pChannel)
{
	if (!pChannel || net_chan_limit_msec.GetFloat() <= 0.0f || s_nProcessingDepth >= MAX_PROCESSING_DEPTH)
		return NetChanAccounting_t::NONE;

	if (pChannel->m_Socket == NS_CLIENT || pChannel->remote_address.IsLoopback())
		return NetChanAccounting_t::NONE;

	return NetChan_IsClientSigningOn(pChannel) ? NetChanAccounting_t::SIGNON : NetChanAccounting_t::BUDGET;
}

//-----------------------------------------------------------------------------
// Purpose: records one call made while the channel's client was signing on;
//          only the outermost call of a channel is counted
//-----------------------------------------------------------------------------
static void NetChan_RecordSignonCall(const CNetChan* const pChannel, const int64 nStart)
{
	for (int i = 0; i < s_nProcessingDepth; i++)
	{
		if (s_ProcessingFrames[i].m_pChannel == pChannel)
			return;
	}

	const int64 nElapsedMsec = (NetChan_Now() - nStart) * 1000 / NetChan_PerformanceFrequency();

	std::lock_guard<std::mutex> lock(s_SignonTimesMutex);
	NetChanSignonTime_t& times = s_SignonTimes[pChannel];
	times.m_nLongestMsec = std::max(times.m_nLongestMsec, nElapsedMsec);
	times.m_nTotalMsec += nElapsedMsec;
	times.m_nCalls++;
}

//-----------------------------------------------------------------------------
// Purpose: logs and forgets the signon calls of a channel
//-----------------------------------------------------------------------------
static void NetChan_FinishSignon(const CNetChan* const pChannel, const char* const pszWhen)
{
	NetChanSignonTime_t times;
	{
		std::lock_guard<std::mutex> lock(s_SignonTimesMutex);
		const auto it = s_SignonTimes.find(pChannel);
		if (it == s_SignonTimes.end())
			return;

		times = it->second;
		s_SignonTimes.erase(it);
	}

	DevMsg(eDLL_T::ENGINE, "CNetChan: signon of client \"%s\" %s: %d processing calls, longest %lldms, total %lldms (not charged to net_chan_limit_msec)\n",
		pChannel->GetName(), pszWhen, times.m_nCalls,
		static_cast<long long>(times.m_nLongestMsec), static_cast<long long>(times.m_nTotalMsec));
}

static NetChanProcessingFrame_t& NetChan_PushFrame(const CNetChan* const pChannel)
{
	NetChanProcessingFrame_t& frame = s_ProcessingFrames[s_nProcessingDepth++];
	frame.m_pChannel = pChannel;
	frame.m_bDeleted = false;
	frame.m_bCrashed = false;
	return frame;
}

//-----------------------------------------------------------------------------
// Purpose: drops the channel's client when one measured call took at least
//          net_chan_limit_msec
// Input  : *pChannel - the channel, alive
//          &frame - its frame, already popped
//          nStart - counter value at the call
//-----------------------------------------------------------------------------
static bool NetChan_EnforceBudget(CNetChan* const pChannel, const NetChanProcessingFrame_t& frame, const int64 nStart)
{
	if (frame.m_bCrashed)
		return false;

	const int64 nElapsedMsec = (NetChan_Now() - nStart) * 1000 / NetChan_PerformanceFrequency();

	if (nElapsedMsec < MIN_BUDGET_MSEC || static_cast<float>(nElapsedMsec) < net_chan_limit_msec.GetFloat())
		return false;

	INetChannelHandler* const pHandler = pChannel->GetMsgHandler();

	if (!pHandler)
		return false;

	DevMsg(eDLL_T::ENGINE, "CNetChan: Max processing time reached for client \"%s\" (%lldms)\n",
		pChannel->GetName(), static_cast<long long>(nElapsedMsec));

	// Outer frames of the same channel must not drop the client again.
	for (int i = 0; i < s_nProcessingDepth; i++)
	{
		if (s_ProcessingFrames[i].m_pChannel == pChannel)
			s_ProcessingFrames[i].m_bCrashed = true;
	}

	pHandler->ConnectionCrashed(PROCESSING_TIME_CRASH_REASON);

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: processes a message buffer within the time budget
//-----------------------------------------------------------------------------
bool CNetChan::ProcessMessages(bf_read* pBuffer)
{
	CNetChan* const thisptr = this;
	const NetChanAccounting_t eAccounting = NetChan_GetAccounting(thisptr);

	if (eAccounting == NetChanAccounting_t::NONE)
		return CNetChan__ProcessMessages(thisptr, pBuffer);

	if (eAccounting == NetChanAccounting_t::BUDGET)
		NetChan_FinishSignon(thisptr, "completed");

	NetChanProcessingFrame_t& frameSlot = NetChan_PushFrame(thisptr);
	const int64 nStart = NetChan_Now();

	const bool bResult = CNetChan__ProcessMessages(thisptr, pBuffer);

	const NetChanProcessingFrame_t frame = frameSlot;
	s_nProcessingDepth--;

	// The channel deleted itself (m_bShouldDelete); it returned false then.
	if (frame.m_bDeleted)
		return bResult;

	if (eAccounting == NetChanAccounting_t::SIGNON)
	{
		NetChan_RecordSignonCall(thisptr, nStart);
		return bResult;
	}

	if (NetChan_EnforceBudget(thisptr, frame, nStart))
		return false;

	return bResult;
}

//-----------------------------------------------------------------------------
// Purpose: processes a packet within the time budget
//-----------------------------------------------------------------------------
void CNetChan::ProcessPacket(CNetChan* const thisptr, netpacket_t* pPacket, bool bHasHeader)
{
	const NetChanAccounting_t eAccounting = NetChan_GetAccounting(thisptr);

	if (eAccounting == NetChanAccounting_t::NONE)
	{
		CNetChan__ProcessPacket(thisptr, pPacket, bHasHeader);
		return;
	}

	if (eAccounting == NetChanAccounting_t::BUDGET)
		NetChan_FinishSignon(thisptr, "completed");

	NetChanProcessingFrame_t& frameSlot = NetChan_PushFrame(thisptr);
	const int64 nStart = NetChan_Now();

	CNetChan__ProcessPacket(thisptr, pPacket, bHasHeader);

	const NetChanProcessingFrame_t frame = frameSlot;
	s_nProcessingDepth--;

	if (frame.m_bDeleted)
		return;

	if (eAccounting == NetChanAccounting_t::SIGNON)
		NetChan_RecordSignonCall(thisptr, nStart);
	else
		NetChan_EnforceBudget(thisptr, frame, nStart);
}

//-----------------------------------------------------------------------------
// Purpose: marks the measured frames of a channel that is being destroyed
//-----------------------------------------------------------------------------
void CNetChan::Destruct()
{
	CNetChan* const thisptr = this;
	for (int i = 0; i < s_nProcessingDepth; i++)
	{
		if (s_ProcessingFrames[i].m_pChannel == thisptr)
			s_ProcessingFrames[i].m_bDeleted = true;
	}

	NetChan_FinishSignon(thisptr, "ended before the client was active");
	CNetChan__Destructor(thisptr);
}

//-----------------------------------------------------------------------------
// Purpose: steps over the payload of a fragment the channel already has
// Input  : *pBuffer - the packet reader
//          *pScratch - the engine's 600 byte stack buffer
//          nBytes - fragment size from the packet (10 bits: up to 1023)
// Output : true (the engine ignores the result)
//-----------------------------------------------------------------------------
static bool SubChannel_DiscardFragment(bf_read* pBuffer, uint8* pScratch, int nBytes)
{
	// The native discard buffer holds 592 bytes; protocol FRAGMENT_SIZE differs.
	constexpr int DISCARD_BUFFER_SIZE = 592;

	while (nBytes > 0)
	{
		const int nChunk = std::min(nBytes, DISCARD_BUFFER_SIZE);
		pBuffer->ReadBytes(pScratch, nChunk);
		nBytes -= nChunk;
	}

	return true;
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VNetChanFixesBindings, [](CModule&)
{

	g_pSubChannelDiscardRead = Module_CheckedRVA(g_EngineDll, 0x1F3CAE,
		"E8 9D 91 08 00 44 8B 44 24 64 48 8D 94 24 50 01 00 00 48 8B 8C 24 B8 03 00 00 E8 C3 7F 08 00");

	// IClient::IsActive: pins the signon state offset.
	Module_CheckedRVA(g_EngineDll, 0x133230, "83 B9 78 04 00 00 08 0F 94 C0");

	LogVarAdr("CNetChan::ReadSubChannelData discard read", g_pSubChannelDiscardRead.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("engine.dll", VNetChanFixesPatches, VNetChanFixesBindings, [](CModule&)
{
	// ReadSubChannelData reads a fragment it already received into a 600
	// byte stack buffer to discard it, with the size taken from the packet
	// (10 bits, up to 1023 bytes): a stack overflow with peer data. The
	// 31 bytes from 'call nullsub_33' (does nothing; rcx already holds the
	// reader) to 'call bf_read::ReadBytes' now pass the same arguments to
	// SubChannel_DiscardFragment, which reads in chunks that fit the buffer.
	const uint64 nDiscardFragment = reinterpret_cast<uint64>(&SubChannel_DiscardFragment);

	vector<uint8> code = {
		0x44, 0x8B, 0x44, 0x24, 0x64,                   // mov  r8d, [rsp+64h]   ; fragment size
		0x48, 0x8D, 0x94, 0x24, 0x50, 0x01, 0x00, 0x00, // lea  rdx, [rsp+150h]  ; the stack buffer
		0xFF, 0x15, 0x02, 0x00, 0x00, 0x00,             // call [rip+2]          ; SubChannel_DiscardFragment
		0xEB, 0x08,                                     // jmp  over the address
	};

	for (size_t i = 0; i < sizeof(nDiscardFragment); i++)
		code.push_back(static_cast<uint8>(nDiscardFragment >> (i * 8)));

	code.push_back(0x66); // nop
	code.push_back(0x90);

	g_pSubChannelDiscardRead.Patch(code);
});

DECLARE_HOOK(VNetChanFixes_CNetChan__ProcessMessages, "engine.dll + 0x1F58E0 : 48 89 54 24 10 48 89 4C 24 08 48 83 EC 28 48 8B 44 24 30 48 8B 4C 24 30", &CNetChan__ProcessMessages, &CNetChan::ProcessMessages);

DECLARE_HOOK(VNetChanFixes_CNetChan__ProcessPacket, "engine.dll + 0x1F8C80 : 44 88 44 24 18 48 89 54 24 10 48 89 4C 24 08 48 81 EC 18 01 00 00", &CNetChan__ProcessPacket, static_cast<void(*)(CNetChan*, netpacket_t*, bool)>(&CNetChan::ProcessPacket));

DECLARE_HOOK(VNetChanFixes_CNetChan__Destructor, "engine.dll + 0x1F0380 : 48 89 4C 24 08 48 83 EC 48 48 C7 44 24 38 FE FF FF FF 48 8B 44 24 50", &CNetChan__Destructor, &CNetChan::Destruct);

static ConVar net_maxpacketdrop("net_maxpacketdrop", "0", FCVAR_NONE,
	"Ignore any packets with the sequence number more than this ahead (0 == no limit)");

constexpr ptrdiff_t PACKET_HEADER_SEQUENCE = 0;
constexpr ptrdiff_t PACKET_HEADER_FLAGS = 8;
constexpr ptrdiff_t PACKET_HEADER_CHOKED = 9;

int CNetChan::ProcessPacketHeader(netpacket_t* pPacket)
{
	if (!pPacket)
		return -1;

	const int nLimit = net_maxpacketdrop.GetInt();
	if (nLimit <= 0)
		return CNetChan__ProcessPacketHeader(this, pPacket);

	const uint8* const pData = reinterpret_cast<const uint8*>(pPacket->message.m_pData);
	const int64 nDataBytes = pPacket->message.m_nDataBytes;
	if (!pData || nDataBytes <= PACKET_HEADER_FLAGS)
		return CNetChan__ProcessPacketHeader(this, pPacket);

	int nSequence;
	memcpy(&nSequence, pData + PACKET_HEADER_SEQUENCE, sizeof(nSequence));
	const uint8 nFlags = pData[PACKET_HEADER_FLAGS];
	const int nChoked = ((nFlags & PACKET_FLAG_CHOKED) && nDataBytes > PACKET_HEADER_CHOKED) ? pData[PACKET_HEADER_CHOKED] : 0;
	const int64 nPacketDrop = int64(nSequence) - (int64(m_nInSequenceNr) + nChoked + 1);
	if (nPacketDrop > nLimit)
	{
		Msg(eDLL_T::ENGINE, "CNetChan::ProcessPacketHeader: Packet drop (%lld) exceeded limit (%d)\n", static_cast<long long>(nPacketDrop), nLimit);
		return -1;
	}
	return CNetChan__ProcessPacketHeader(this, pPacket);
}


DECLARE_HOOK(VNetChanLimits_CNetChan__ProcessPacketHeader, "engine.dll + 0x1F69D0 : 48 89 54 24 10 48 89 4C 24 08 48 81 EC 88 02 00 00 48 8B 84 24 98 02 00 00", &CNetChan__ProcessPacketHeader, &CNetChan::ProcessPacketHeader);
