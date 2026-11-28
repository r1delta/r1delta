//========= Copyright (c) 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//
#if !defined( FRAMESNAPSHOT_H )
#define FRAMESNAPSHOT_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"

#include "tier0/basetypes.h"
#include "tier0/threadtools.h"
#include "tier1/mempool.h"
#include "tier1/utllinkedlist.h"
#include "tier1/utlvector.h"
#include "const.h"
#include "engine/maxplayers.h"
#include "engine/packed_entity.h"


class PackedEntity;
class HLTVEntityData;
class ReplayEntityData;
class ServerClass;
class CEventInfo;

#define INVALID_PACKED_ENTITY_HANDLE (0)
typedef intp PackedEntityHandle_t;

#ifdef _DEBUG
// You can also enable snapshot references debugging in release mode
#define DEBUG_SNAPSHOT_REFERENCES
#endif

//-----------------------------------------------------------------------------
// Purpose: Individual entity data, did the entity exist and what was it's serial number
//-----------------------------------------------------------------------------
class CFrameSnapshotEntry
{
public:
	ServerClass*			m_pClass;
	int						m_nSerialNumber;
	// Keeps track of the fullpack info for this frame for all entities in any pvs:
	PackedEntityHandle_t	m_pPackedData;

	size_t GetMemSize() const;
};

// HLTV needs some more data per entity 
class CHLTVEntityData
{
public:
	vec_t			origin[3];	// entity position
	unsigned int	m_nNodeCluster;  // if (1<<31) is set it's a node, otherwise a cluster
};

// Replay needs some more data per entity 
class CReplayEntityData
{
public:
	vec_t			origin[3];	// entity position
	unsigned int	m_nNodeCluster;  // if (1<<31) is set it's a node, otherwise a cluster
};

typedef struct
{
	PackedEntity	*pEntity;	// original packed entity
	int				counter;	// increaseing counter to find LRU entries
	int				bits;		// uncompressed data length in bits
	ALIGN4 char		data[MAX_PACKEDENTITY_DATA] ALIGN4_POST; // uncompressed data cache
} UnpackedDataCache_t;



constexpr int FRAMESNAPSHOT_SIZE_STOCK = 0x3A8;
constexpr int FRAMESNAPSHOT_REFCOUNT_OFFSET = 0x3A4;
constexpr int FRAMESNAPSHOT_RECORD_SIZE = 40;            // 10 entity indices.
constexpr int FRAMESNAPSHOT_RECORDS_STOCK = 0x60;
constexpr int FRAMESNAPSHOT_COUNTS_STOCK = FRAMESNAPSHOT_RECORDS_STOCK + MAX_CLIENTS_STOCK * FRAMESNAPSHOT_RECORD_SIZE;

static_assert(FRAMESNAPSHOT_COUNTS_STOCK == 0x358);
static_assert(FRAMESNAPSHOT_COUNTS_STOCK + MAX_CLIENTS_STOCK * 4 == FRAMESNAPSHOT_REFCOUNT_OFFSET);

// The readers address record 'slot' as base + 8 * (slot + 4 * (slot + k)),
// i.e. base + 40 * slot + 32 * k, and the constructor as base + 8 * (5 * slot + c),
// so the record array must start at a multiple of 32.
constexpr int FRAMESNAPSHOT_RECORD_INDEX_UNIT = 32;
constexpr int FRAMESNAPSHOT_CTOR_INDEX_UNIT = 8;
static_assert(FRAMESNAPSHOT_RECORDS_STOCK % FRAMESNAPSHOT_RECORD_INDEX_UNIT == 0);

// SDK layout: the stock object unchanged, both arrays behind it for every slot.
constexpr int FRAMESNAPSHOT_POOL_ALIGN = 8; // Alignment field of the pool (+0x6D2104).
constexpr int FrameSnapshot_AlignUp(const int n, const int a) { return (n + a - 1) / a * a; }

constexpr int FRAMESNAPSHOT_RECORDS_SDK = FrameSnapshot_AlignUp(FRAMESNAPSHOT_SIZE_STOCK, FRAMESNAPSHOT_RECORD_INDEX_UNIT);
constexpr int FRAMESNAPSHOT_COUNTS_SDK = FRAMESNAPSHOT_RECORDS_SDK + MAX_CLIENTS_SDK * FRAMESNAPSHOT_RECORD_SIZE;
constexpr int FRAMESNAPSHOT_SIZE_SDK = FrameSnapshot_AlignUp(FRAMESNAPSHOT_COUNTS_SDK + MAX_CLIENTS_SDK * 4, FRAMESNAPSHOT_POOL_ALIGN);

static_assert(FRAMESNAPSHOT_RECORDS_SDK == 0x3C0 && FRAMESNAPSHOT_COUNTS_SDK == 0xDE8 && FRAMESNAPSHOT_SIZE_SDK == 0xEF0);
static_assert(FRAMESNAPSHOT_RECORDS_SDK / FRAMESNAPSHOT_RECORD_INDEX_UNIT <= 127, "imm8");
static_assert(FRAMESNAPSHOT_RECORDS_SDK / FRAMESNAPSHOT_CTOR_INDEX_UNIT <= 127, "disp8");


//-----------------------------------------------------------------------------
// Purpose: For all entities, stores whether the entity existed and what frame the
//  snapshot is for.  Also tracks whether the snapshot is still referenced.  When no
//  longer referenced, it's freed
//-----------------------------------------------------------------------------
class CFrameSnapshot
{

public:
	// Reference-counting.
	void					AddReference();
	void					ReleaseReference();

	size_t					GetMemSize()const;
public:
	static constexpr size_t RECORD_ENTITY_COUNT = FRAMESNAPSHOT_RECORD_SIZE / sizeof(int32);
	int m_nSnapshotSequence;
	// Associated frame. 
	int						m_nTickCount; // = sv.tickcount
	
	// State information
	CFrameSnapshotEntry		*m_pEntities;	
	int						m_nNumEntities; // = sv.num_edicts

	// This list holds the entities that are in use and that also aren't entities for inactive clients.
	unsigned short			*m_pValidEntities; 
	int						m_nValidEntities;

	// Replay stores one flag byte for each valid entity.
	uint8					*m_pReplayEntityFlags;

	CEventInfo				**m_pTempEntities; // temp entities
	int						m_nTempEntities;

	CUtlVector<int>			m_iExplicitDeleteSlots;

	int m_ObsoleteRecords[MAX_CLIENTS_STOCK][RECORD_ENTITY_COUNT];
	int m_ObsoleteCounts[MAX_CLIENTS_STOCK];
	int m_ReferenceCount;
	uint8 m_RecordAlignment[FRAMESNAPSHOT_RECORDS_SDK - FRAMESNAPSHOT_SIZE_STOCK];
	int m_ClientRecords[MAX_CLIENTS_SDK][RECORD_ENTITY_COUNT];
	int m_ClientRecordCounts[MAX_CLIENTS_SDK];

	//don't allow for creation/destruction outside of frame snapshot manager and reference counting
	friend class CFrameSnapshotManager;
	CFrameSnapshot() = delete;
	~CFrameSnapshot() = delete;
	CFrameSnapshot(const CFrameSnapshot&) = delete;
	CFrameSnapshot& operator=(const CFrameSnapshot&) = delete;
};

class CReferencedSnapshotList
{
public:
	~CReferencedSnapshotList()
	{
		for ( int i = 0; i < m_vecSnapshots.Count(); ++i )
		{
			m_vecSnapshots[ i ]->ReleaseReference();
		}
		m_vecSnapshots.RemoveAll();
	}

	CUtlVector< CFrameSnapshot * > m_vecSnapshots;
};

//-----------------------------------------------------------------------------
// Purpose: snapshot manager class
//-----------------------------------------------------------------------------
class CFrameSnapshotManager
{
	friend class CFrameSnapshot;

public:
	CFrameSnapshotManager( void );
	virtual ~CFrameSnapshotManager( void );

	// IFrameSnapshot implementation.
public:

	//the default identifier to use for snapshots that are created
	static const uint32 knDefaultSnapshotSet = 0;

	// Called when a level change happens
	virtual void			LevelChanged();

	// Called once per frame after simulation to store off all entities.
	// Note: the returned snapshot has a recount of 1 so you MUST call ReleaseReference on it. Snapshots are created into different sets,
	// so when enumerating snapshots, you only collect those in the desired set
	CFrameSnapshot*	CreateEmptySnapshot(
#ifdef DEBUG_SNAPSHOT_REFERENCES
		char const *szDebugName,
#endif
		int ticknumber, int maxEntities, uint32 nSnapshotSet = knDefaultSnapshotSet );
	CFrameSnapshot*	TakeTickSnapshot(
#ifdef DEBUG_SNAPSHOT_REFERENCES
		char const *szDebugName,
#endif
		int ticknumber, uint32 nSnapshotSet = knDefaultSnapshotSet );

	// Creates pack data for a particular entity for a particular snapshot
	PackedEntity*	CreatePackedEntity( CFrameSnapshot* pSnapshot, int entity );
	//this is similar to the above, but the packed entity is created locally so that it doesn't interfere with the global last sent packet information
	PackedEntity*	CreateLocalPackedEntity( CFrameSnapshot* pSnapshot, int entity );

	// Returns the pack data for a particular entity for a particular snapshot
	inline PackedEntity*	GetPackedEntity( CFrameSnapshot& Snapshot, int entity );
	PackedEntity*			GetPackedEntity( PackedEntityHandle_t handle  )					{ return m_PackedEntities[ handle ]; }

	// if we are copying a Packed Entity, we have to increase the reference counter 
	void			AddEntityReference( PackedEntityHandle_t handle );

	// if we are removeing a Packed Entity, we have to decrease the reference counter
	void			RemoveEntityReference( PackedEntityHandle_t handle );

	// Uses a previously sent packet
	bool			UsePreviouslySentPacket( CFrameSnapshot* pSnapshot, int entity, int entSerialNumber );

	bool			ShouldForceRepack( CFrameSnapshot* pSnapshot, int entity, PackedEntityHandle_t handle );

	PackedEntity*	GetPreviouslySentPacket( int iEntity, int iSerialNumber );

	// Return the entity sitting in iEntity's slot if iSerialNumber matches its number.
	UnpackedDataCache_t *GetCachedUncompressedEntity( PackedEntity *pPackedEntity );

	// List of entities to explicitly delete
	void			AddExplicitDelete( int iSlot );

	void			BuildSnapshotList( CFrameSnapshot *pCurrentSnapshot, CFrameSnapshot *pLastSnapshot, uint32 nSnapshotSet, CReferencedSnapshotList &list );

private:
	void					DeleteFrameSnapshot( CFrameSnapshot* pSnapshot );
	// Non-threadsafe call, used with BuildSnapshotList which acquires the mutex
	CFrameSnapshot			*NextSnapshot( CFrameSnapshot *pSnapshot );

	// Mutex for m_FrameSnapshots array
	CThreadFastMutex									m_FrameSnapshotsWriteMutex;
	CUtlLinkedList<CFrameSnapshot*, unsigned short>		m_FrameSnapshots;

	CClassMemoryPool< PackedEntity >					m_PackedEntitiesPool;
	CUtlFixedLinkedList<PackedEntity *>					m_PackedEntities; 

	int								m_nPackedEntityCacheCounter;  // increase with every cache access
	CUtlVector<UnpackedDataCache_t>	m_PackedEntityCache;	// cache for uncompressed packed entities

	// The most recently sent packets for each entity
	PackedEntityHandle_t	m_pLastPackedData[ MAX_EDICTS ];
	int						m_pSerialNumber[ MAX_EDICTS ];

	CThreadFastMutex		m_WriteMutex;

	CUtlVector<int>			m_iExplicitDeleteSlots;
};

PackedEntity* CFrameSnapshotManager::GetPackedEntity( CFrameSnapshot& Snapshot, int entity )
{
	Assert( entity < Snapshot.m_nNumEntities );
	PackedEntityHandle_t index = Snapshot.m_pEntities[entity].m_pPackedData;
	if ( index == INVALID_PACKED_ENTITY_HANDLE )
		return NULL;

	Assert( m_PackedEntities[index]->m_nEntityIndex == entity );
	return m_PackedEntities[index];
}

static_assert(sizeof(CFrameSnapshotEntry) == 0x18);
static_assert(offsetof(CFrameSnapshotEntry, m_nSerialNumber) == 0x08);
static_assert(offsetof(CFrameSnapshotEntry, m_pPackedData) == 0x10);
static_assert(offsetof(CFrameSnapshot, m_nSnapshotSequence) == 0x00);
static_assert(offsetof(CFrameSnapshot, m_nTickCount) == 0x04);
static_assert(offsetof(CFrameSnapshot, m_pEntities) == 0x08);
static_assert(offsetof(CFrameSnapshot, m_nNumEntities) == 0x10);
static_assert(offsetof(CFrameSnapshot, m_pValidEntities) == 0x18);
static_assert(offsetof(CFrameSnapshot, m_nValidEntities) == 0x20);
static_assert(offsetof(CFrameSnapshot, m_pReplayEntityFlags) == 0x28);
static_assert(offsetof(CFrameSnapshot, m_pTempEntities) == 0x30);
static_assert(offsetof(CFrameSnapshot, m_nTempEntities) == 0x38);
static_assert(offsetof(CFrameSnapshot, m_iExplicitDeleteSlots) == 0x40);
static_assert(offsetof(CFrameSnapshot, m_ObsoleteRecords) == FRAMESNAPSHOT_RECORDS_STOCK);
static_assert(offsetof(CFrameSnapshot, m_ObsoleteCounts) == FRAMESNAPSHOT_COUNTS_STOCK);
static_assert(offsetof(CFrameSnapshot, m_ReferenceCount) == FRAMESNAPSHOT_REFCOUNT_OFFSET);
static_assert(offsetof(CFrameSnapshot, m_ClientRecords) == FRAMESNAPSHOT_RECORDS_SDK);
static_assert(offsetof(CFrameSnapshot, m_ClientRecordCounts) == FRAMESNAPSHOT_COUNTS_SDK);
static_assert(sizeof(CFrameSnapshot) == FRAMESNAPSHOT_SIZE_SDK);

extern CFrameSnapshotManager *framesnapshotmanager;


#endif // FRAMESNAPSHOT_H
