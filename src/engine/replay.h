//--------- Copyright (c) 1996-2009, Valve Corporation, All rights reserved. -------------
//
//----------------------------------------------------------------------------------------

#ifndef REPLAY_H
#define REPLAY_H
#ifdef _WIN32
#pragma once
#endif

//----------------------------------------------------------------------------------------
// Is replay enabled?
//----------------------------------------------------------------------------------------
bool Replay_IsEnabled();

//----------------------------------------------------------------------------------------
// Called from CNetChan when a file has been completely sent down to the client.
//----------------------------------------------------------------------------------------
void Replay_OnFileSendComplete( const char *pFilename, int nSize );

#include "tier0/platform.h"
#include "public/engine/maxplayers.h"
#include "public/tier1/bitbuf.h"
#include "engine/client/clientframe.h"
#include "public/igameevents.h"

class CReplayFrame : public CServerClientFrame
{
public:
	CReplayFrame() = delete;
	~CReplayFrame() override;
	bool IsMemPoolAllocated() override; // native +0x1ACD70 returns false
	CReplayFrame(const CReplayFrame&) = delete;
	CReplayFrame& operator=(const CReplayFrame&) = delete;

	// Matches the native heap-frame path; native frame teardown owns the result.
	static CReplayFrame* Create();
	void CopyMessages(const CReplayFrame* pOther);

	static constexpr int STREAMS_PER_CLIENT = 3;
	bf_write m_Messages[MAX_CLIENTS_SDK][STREAMS_PER_CLIENT];
	float m_ReplayTimes[MAX_CLIENTS_SDK];
};
static_assert(offsetof(CReplayFrame, m_Messages) == 0x220);
static_assert(offsetof(CReplayFrame, m_ReplayTimes) == 0x1A80);
static_assert(sizeof(CReplayFrame) == 0x1B88);

// The old embedded frame is intentionally dead after relocation. Native RTTI
// proves IGameEventListener2 +0 and CServerClientFrameManager +8.
class alignas(16) CReplayServer : public IGameEventListener2,
	public CServerClientFrameManager
{
public:
	CReplayServer() = delete;
	~CReplayServer() override;
	void FireGameEvent(IGameEvent* pEvent) override;
	int GetEventDebugID() override;
	CReplayServer(const CReplayServer&) = delete;
	CReplayServer& operator=(const CReplayServer&) = delete;

	static constexpr size_t FRAME_LIST_OFFSET = 0x10;
	static constexpr size_t LAST_TICK_OFFSET = 0x6F0;
	static constexpr size_t STOCK_SIZE = 0x1770;
	static constexpr size_t DOWNLOADING_OFFSET = 0x1764;
	static constexpr int DOWNLOADING_DWORDS = (MAX_CLIENTS_SDK + 31) / 32;
	// Both native entries use the global server, not a CReplayServer receiver.
	// TakeFrame's first register argument is unused by the native implementation.
	static void Start();
	static CReplayFrame* TakeFrame(void* pUnused, const CServerClientFrame* pProxyFrame);

	int m_nEventDebugID; // native +0x48, GetEventDebugID +0x1AD5F0
	uint8 m_OpaqueRecorder[LAST_TICK_OFFSET - 0x4C];
	int32 m_nLastTick;
	uint8 m_ObsoleteFrameAndNativeTail[DOWNLOADING_OFFSET - LAST_TICK_OFFSET - sizeof(int32)];
	uint32 m_Downloading[DOWNLOADING_DWORDS];
	CReplayFrame m_Frame;
	bool m_DoNotRecord[MAX_CLIENTS_SDK];
};
static_assert(offsetof(CReplayServer, m_Frames) == CReplayServer::FRAME_LIST_OFFSET);
static_assert(offsetof(CReplayServer, m_nEventDebugID) == 0x48);
static_assert(offsetof(CReplayServer, m_nLastTick) == CReplayServer::LAST_TICK_OFFSET);
static_assert(offsetof(CReplayServer, m_Downloading) == CReplayServer::DOWNLOADING_OFFSET);
static_assert(offsetof(CReplayServer, m_Frame) == 0x1770);
static_assert(offsetof(CReplayServer, m_DoNotRecord) == 0x32F8);
static_assert(sizeof(CReplayServer) == 0x3340);

// The engine constructs and frees replay frames; never use the SDK allocator.
inline CReplayFrame*(*CReplayFrame__CReplayFrame)(void*);
// SDK label for +0x1ACE60: exact-size copying of every slot's three streams.
// No original-source symbol name has been recovered for this entry.
inline void(*CReplayFrame__CopyMessages)(CReplayFrame*, const CReplayFrame*);
inline CReplayServer** g_ppReplayServer; // engine.dll+0x22FAE98
inline void(*CReplayServer__Start)();
inline CReplayFrame*(*CReplayServer__TakeFrame)(void*, const CServerClientFrame*);

#endif // REPLAY_H
