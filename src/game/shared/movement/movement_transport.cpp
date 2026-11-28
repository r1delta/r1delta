//=============================================================================//
//
// Purpose: Snapshot transport of the movement VM (movement_transport.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/shared/movement/movement_recovery.h"
#include "engine/baseserver.h"
#include "engine/server/sv_client.h"
#include "engine/client/clientframe.h"
#include "tier1/bitbuf.h"

static void(*CGameClient__SetupPackInfo)(CGameClient*, CFrameSnapshot*);
static int(*CBaseServer__WriteDeltaEntities)(CBaseServer*, CBaseClient*, CServerClientFrame*, CServerClientFrame*, bf_write*, int, uint32);

namespace
{

// The TFO engine frames every net message as: type (6 bits), the message's
// name as a string, its payload, and a 31 bit end marker of ones
// (docs/re/movement.md, CNetMessage write 0x205ED0, read 0x206260).
constexpr unsigned NET_MESSAGE_BITS = 6;
constexpr unsigned NET_STRING_CMD = 4;
constexpr char NET_STRING_CMD_NAME[] = "net_StringCmd";
constexpr unsigned NET_MESSAGE_END_BITS = 31;
constexpr uint32 NET_MESSAGE_END_MARK = 0x7FFFFFFF;

std::atomic<bool> s_bReady{ false };
std::mutex s_TransportWarnMutex;
MovementRateLimiter_t s_MissingFrameWarn;
MovementRateLimiter_t s_BufferFullWarn;

void WarnTransportSkipped(MovementRateLimiter_t& limiter, const char* const pszReason, const int nSlot, const uint32 nTick)
{
	std::lock_guard<std::mutex> lock(s_TransportWarnMutex);
	uint32 nSuppressed = 0;

	if (!limiter.ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
		return;

	if (nSuppressed)
		Warning(eDLL_T::SERVER, "Movement transport: skipped authority command for slot %d tick %u (%s; %u suppressed)\n", nSlot, nTick, pszReason, nSuppressed);
	else
		Warning(eDLL_T::SERVER, "Movement transport: skipped authority command for slot %d tick %u (%s)\n", nSlot, nTick, pszReason);
}

} // namespace

//-----------------------------------------------------------------------------
// Purpose: freezes the program state of the client's player under the tick of
//          the frame the engine just captured
//-----------------------------------------------------------------------------
void CGameClient::SetupPackInfo(CFrameSnapshot* const pSnapshot)
{
	CGameClient__SetupPackInfo(this, pSnapshot);
	if (!s_bReady.load(std::memory_order_acquire))
		return;
	const CServerClientFrame* const frame = m_pCurrentFrame;
	if (frame && frame->GetSnapshot() == pSnapshot)
		Movement_CaptureAuthorityForSnapshot(m_nClientSlot, static_cast<uint32>(frame->m_nTickCount));
}

//-----------------------------------------------------------------------------
// Purpose: appends the frozen state to the entity snapshot written for the
//          client. This is the real snapshot buffer, before the caller's
//          common overflow decision and either the unreliable send or the
//          reliable full block copy. If the frozen frame is missing (e.g. a
//          snapshot captured before opt-in or evicted from history) or the
//          snapshot buffer has no room, skip the authority command instead of
//          forcing m_bOverflow (which drops reliable full snapshots and kicks
//          the client); the client falls back to native prediction for that
//          frame and resyncs on the next snapshot.
//-----------------------------------------------------------------------------
int CBaseServer::WriteDeltaEntities(CBaseServer* const server, CBaseClient* const client, CServerClientFrame* const frame,
	CServerClientFrame* const baseline, bf_write* const pBuffer, const int nCurrentTick, const uint32 nDeltaSequence)
{
	const int nResult = CBaseServer__WriteDeltaEntities(server, client, frame, baseline, pBuffer, nCurrentTick, nDeltaSequence);

	if (!s_bReady.load(std::memory_order_acquire) || !pBuffer || pBuffer->IsOverflowed() || !client || !frame)
		return nResult;

	const int nSlot = client->m_nClientSlot;
	const uint32 nTick = static_cast<uint32>(frame->m_nTickCount);
	char szCommand[MOVEMENT_AUTHORITY_BYTES];
	const size_t nLength = Movement_CopyAuthorityCommand(nSlot, nTick, szCommand, sizeof(szCommand));

	if (!nLength)
		return nResult;

	if (nLength == SIZE_MAX || nLength >= sizeof(szCommand) || szCommand[nLength] != '\0')
	{
		WarnTransportSkipped(s_MissingFrameWarn, "frozen frame missing from history", nSlot, nTick);
		return nResult;
	}

	const int nBits = static_cast<int>((nLength + 1) * 8);
	const int nTotalBits = static_cast<int>(NET_MESSAGE_BITS + sizeof(NET_STRING_CMD_NAME) * 8 + NET_MESSAGE_END_BITS) + nBits;

	if (pBuffer->GetNumBitsLeft() < nTotalBits)
	{
		WarnTransportSkipped(s_BufferFullWarn, "snapshot buffer full", nSlot, nTick);
		return nResult;
	}

	pBuffer->WriteUBitLong(NET_STRING_CMD, NET_MESSAGE_BITS);
	pBuffer->WriteBits(NET_STRING_CMD_NAME, sizeof(NET_STRING_CMD_NAME) * 8);
	pBuffer->WriteBits(szCommand, nBits);
	pBuffer->WriteBits(&NET_MESSAGE_END_MARK, NET_MESSAGE_END_BITS);
	return nResult;
}

bool Movement_IsSnapshotTransportReady()
{
	return s_bReady.load(std::memory_order_acquire);
}

DECLARE_HOOK(MovementTransportCaptureFrame, "engine.dll + 0x142EB0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B F9 48 8B DA 48 83 C1 28 E8 17 1F 00",
	&CGameClient__SetupPackInfo, &CGameClient::SetupPackInfo);
DECLARE_HOOK(MovementTransportWriteSnapshot, "engine.dll + 0x146B00 : 48 8B C4 4C 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48",
	&CBaseServer__WriteDeltaEntities, static_cast<decltype(CBaseServer__WriteDeltaEntities)>(&CBaseServer::WriteDeltaEntities));

ON_DLL_LOAD("engine.dll", MovementSnapshotTransport, [](CModule&)
{
	s_bReady.store(true, std::memory_order_release);
});
ON_DLL_UNLOAD("engine.dll", MovementSnapshotTransportShutdown, [](CModule&)
{
	s_bReady.store(false, std::memory_order_release);
});
