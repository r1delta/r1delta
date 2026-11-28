//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef CLIENTFRAME_H
#define CLIENTFRAME_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include <bitvec.h>
#include <tier1/mempool.h>

class CFrameSnapshot;
class CModule;

#define MAX_CLIENT_FRAMES	128

// The client snapshot chain consumed by CClientState's entity application
// routine (engine + 0xAA050), distinct from CServerClientFrame below.
class Snapshot
{
public:
	Snapshot() = delete;
	Snapshot(const Snapshot&) = delete;
	Snapshot& operator=(const Snapshot&) = delete;

	byte m_Unknown0000[0x18];
	int m_nTickCount; // entity frame accepted by prediction
	byte m_Unknown001C[0x14];
	Snapshot* m_pNext;
};
static_assert(offsetof(Snapshot, m_nTickCount) == 0x18);
static_assert(offsetof(Snapshot, m_pNext) == 0x30);

class CServerClientFrame
{
public:

	CServerClientFrame() = delete;
	CServerClientFrame(const CServerClientFrame&) = delete;
	CServerClientFrame& operator=(const CServerClientFrame&) = delete;
	virtual ~CServerClientFrame();
	static constexpr size_t TRANSMIT_BYTES = 0x200;

	// Accessors to snapshots. The data is protected because the snapshots are reference-counted.
	inline CFrameSnapshot*	GetSnapshot() const { return m_pSnapshot; };
	void					SetSnapshot( CFrameSnapshot *pSnapshot );
	void					CopyFrame( const CServerClientFrame *frame );
	virtual bool			IsMemPoolAllocated();

public:

	// State of entities this frame from the POV of the client.
	int					m_nTickCount;	// server tick of this snapshot
	CServerClientFrame*	m_pNext;

	// Used by server to indicate if the entity was in the player's pvs
	CBitVec<4096>		m_TransmitEntity; // if bit n is set, entity n will be send to client

	// Index of snapshot entry that stores the entities that were active and the serial numbers
	// for the frame number this packed entity corresponds to
	// Updates must use SetSnapshot(), see reference counters
	CFrameSnapshot		*m_pSnapshot;
};

class CServerClientFrameManager
{
public:
	CServerClientFrameManager() = delete;
	CServerClientFrameManager(const CServerClientFrameManager&) = delete;
	CServerClientFrameManager& operator=(const CServerClientFrameManager&) = delete;
	virtual ~CServerClientFrameManager();

	int						AddClientFrame( CServerClientFrame *pFrame ); // returns current count
	CServerClientFrame		*GetClientFrame( int nTick, bool bExact = true );
	void			DeleteClientFrames( int nTick );	// -1 for all
	int				CountClientFrames( void );	// returns number of frames in list
	void			RemoveOldestFrame( void );  // removes the oldest frame in list
	bool					DeleteUnusedClientFrame( CServerClientFrame* pFrame );
	int						GetOldestTick()const{ return m_Frames ? m_Frames->m_nTickCount : 0; }

	CServerClientFrame*		AllocateFrame();
	CServerClientFrame*		AllocateAndInitFrame( int nTick );

	CServerClientFrame* GetFirstFrame() { return m_Frames; }
	const CServerClientFrame* GetFirstFrame() const { return m_Frames; }
	int GetFrameCount() const { return m_FrameMemory.Count(); }

private:
	void					FreeFrame( CServerClientFrame* pFrame );

public:
	CServerClientFrame		*m_Frames;		// updates can be delta'ed from here
	CUtlMemoryPool			m_FrameMemory;
};

static_assert(offsetof(CServerClientFrame, m_nTickCount) == 0x08);
static_assert(offsetof(CServerClientFrame, m_pNext) == 0x10);
static_assert(offsetof(CServerClientFrame, m_TransmitEntity) == 0x18);
static_assert(offsetof(CServerClientFrame, m_pSnapshot) == 0x218);
static_assert(sizeof(CServerClientFrame) == 0x220);
static_assert(offsetof(CServerClientFrameManager, m_Frames) == 0x08);
static_assert(offsetof(CServerClientFrameManager, m_FrameMemory) == 0x10);
static_assert(sizeof(CServerClientFrameManager) == 0x40);

inline void(*CServerClientFrame__SetSnapshot)(CServerClientFrame*, CFrameSnapshot*);
inline void(*CServerClientFrame__CopyFrame)(CServerClientFrame*, const CServerClientFrame*);

// Invoked by the existing VMaxPlayersReplayBindings load callback. Keeping the
// binding implementation here preserves native ownership without a new tag.
void ClientFrame_BindNativeFunctions(CModule& module);

#endif // CLIENTFRAME_H
