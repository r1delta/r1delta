//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef ENTS_SHARED_H
#define ENTS_SHARED_H

#include "tier0/platform.h"
#include "const.h"
#include "tier1/bitbuf.h"
#include "iclientnetworkable.h"

class Snapshot;

#ifdef _WIN32
#pragma once
#endif

typedef intp SerializedEntityHandle_t;

enum
{
	SERIALIZED_ENTITY_HANDLE_INVALID = (SerializedEntityHandle_t)0,
};

abstract_class ISerializedEntities
{
public:
	virtual SerializedEntityHandle_t AllocateSerializedEntity( char const *pFile, int nLine ) = 0;
	virtual void ReleaseSerializedEntity( SerializedEntityHandle_t handle ) = 0;
	virtual SerializedEntityHandle_t CopySerializedEntity( SerializedEntityHandle_t handle, char const *pFile, int nLine ) = 0;
};

extern ISerializedEntities *g_pSerializedEntities;

enum
{
	ENTITY_SENTINEL = 9999	// larger number than any real entity number
};

// Used to classify entity update types in DeltaPacketEntities.
enum UpdateType
{
	CreateEntity = 0,	// Entity came back into pvs, create new entity if one doesn't exist

	DeleteEntity,		// Entity left pvs

	DeltaEnt,		// There is a delta for this entity.
	PreserveEnt,	// Entity stays alive but no delta ( could be LOD, or just unchanged )

	Finished,		// finished parsing entities successfully
	Failed,			// parsing error occured while reading entities
};

// Flags for delta encoding header
enum EntityHeaderFlags : int
{
	FHDR_ZERO			= 0x0000,
	FHDR_LEAVEPVS		= 0x0001,
	FHDR_DELETE			= 0x0002,
	FHDR_ENTERPVS		= 0x0004,
};


class CEntityInfo
{
public:

	CEntityInfo() = delete;
	virtual ~CEntityInfo();
	CEntityInfo(const CEntityInfo&) = delete;
	CEntityInfo& operator=(const CEntityInfo&) = delete;

	bool			m_bAsDelta;
	Snapshot		*m_pFrom;
	Snapshot		*m_pTo;
	UpdateType		m_UpdateType;

	int				m_nOldEntity;	// current entity index in m_pFrom
	int				m_nNewEntity;	// current entity index in m_pTo

	int				m_nHeaderBase;
	int				m_nHeaderCount;

};

// PostDataUpdate calls are stored in a list until all ents have been updated.
class CPostDataUpdateCall
{
public:
	int					m_iEnt;
	DataUpdateType_t	m_UpdateType;
};


// Passed around the read functions.
class CEntityReadInfo : public CEntityInfo
{

public:

	CEntityReadInfo() = delete;
	~CEntityReadInfo() override;
	CEntityReadInfo(const CEntityReadInfo&) = delete;
	CEntityReadInfo& operator=(const CEntityReadInfo&) = delete;
	
	bf_read			*m_pBuf;
	EntityHeaderFlags	m_UpdateFlags;	// from the subheader
	bool			m_bIsEntity;

	int				m_nBaseline;	// what baseline index do we use (0/1)
	bool			m_bUpdateBaselines; // update baseline while parsing snaphsot
		
	int				m_nLocalPlayerBits; // profiling data
	int				m_nOtherPlayerBits; // profiling data

};

static_assert(offsetof(CEntityInfo, m_bAsDelta) == 0x08);
static_assert(offsetof(CEntityInfo, m_pFrom) == 0x10);
static_assert(offsetof(CEntityInfo, m_pTo) == 0x18);
static_assert(offsetof(CEntityInfo, m_UpdateType) == 0x20);
static_assert(offsetof(CEntityInfo, m_nOldEntity) == 0x24);
static_assert(offsetof(CEntityInfo, m_nNewEntity) == 0x28);
static_assert(offsetof(CEntityInfo, m_nHeaderBase) == 0x2C);
static_assert(offsetof(CEntityInfo, m_nHeaderCount) == 0x30);
static_assert(sizeof(CEntityInfo) == 0x38);
static_assert(offsetof(CEntityReadInfo, m_pBuf) == 0x38);
static_assert(offsetof(CEntityReadInfo, m_UpdateFlags) == 0x40);
static_assert(offsetof(CEntityReadInfo, m_bIsEntity) == 0x44);
static_assert(offsetof(CEntityReadInfo, m_nBaseline) == 0x48);
static_assert(offsetof(CEntityReadInfo, m_bUpdateBaselines) == 0x4C);
static_assert(offsetof(CEntityReadInfo, m_nLocalPlayerBits) == 0x50);
static_assert(offsetof(CEntityReadInfo, m_nOtherPlayerBits) == 0x54);
static_assert(sizeof(CEntityReadInfo) == 0x58);

#endif // ENTS_SHARED_H
