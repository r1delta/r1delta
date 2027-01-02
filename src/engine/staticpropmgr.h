//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
// $Revision: $
// $NoKeywords: $
//
// This file contains a little interface to deal with static prop collisions
//
//===========================================================================//

#ifndef STATICPROPMGR_H
#define STATICPROPMGR_H

#include "tier0/platform.h"
#include "mathlib/vector.h"
#include "engine/IStaticPropMgr.h"

// FIXME: Remove! Only here for the test against old code
#include "engine/ienginetrace.h"
#include "tier0/logging.h"


//-----------------------------------------------------------------------------
// foward declarations
//-----------------------------------------------------------------------------
class ICollideable;
FORWARD_DECLARE_HANDLE( LightCacheHandle_t );
class IPooledVBAllocator;

DECLARE_LOGGING_CHANNEL( LOG_StaticPropManager );

//-----------------------------------------------------------------------------
// The engine's static prop manager
//-----------------------------------------------------------------------------
abstract_class IStaticPropMgrEngine
{
public:
	virtual bool Init() = 0;
	virtual void Shutdown() = 0;

	// Call at the beginning of the level, will unserialize all static
	// props and add them to the main collision tree
	virtual void LevelInit() = 0;

	// Call this when there's a client, *after* LevelInit, and after the world entity is loaded
	virtual void LevelInitClient() = 0;

	// Call this when there's a client, *before* LevelShutdown
	virtual void LevelShutdownClient() = 0;

	// Call at the end of the level, cleans up the static props
	virtual void LevelShutdown() = 0;

	// Call this to recompute static prop lighting when necessary
	virtual void RecomputeStaticLighting() = 0;

	// Check if a static prop is in a particular PVS.
	virtual bool IsPropInPVS( IHandleEntity *pHandleEntity, const byte *pVis ) const = 0;

	// temp - loadtime setting of flag to disable CSM rendering for static prop.
	virtual void DisableCSMRenderingForStaticProp( int staticPropIndex ) = 0;

	// returns a collideable interface to static props
	virtual ICollideable *GetStaticProp( IHandleEntity *pHandleEntity ) = 0;

	// returns the lightcache handle associated with a static prop
	virtual LightCacheHandle_t GetLightCacheHandleForStaticProp( IHandleEntity *pHandleEntity ) = 0;

	// Is a base handle a static prop?
	virtual bool IsStaticProp( IHandleEntity *pHandleEntity ) const = 0;
	virtual bool IsStaticProp( CBaseHandle handle ) const = 0;

	// Returns the static prop index (useful for networking)
	virtual int GetStaticPropIndex( IHandleEntity *pHandleEntity ) const = 0;

	virtual void ConfigureSystemLevel( int nCPULevel, int nGPULevel ) = 0;

	virtual void RestoreStaticProps() = 0;
};


//-----------------------------------------------------------------------------
// Singleton access
//-----------------------------------------------------------------------------
IStaticPropMgrEngine* StaticPropMgr();


struct model_t;

struct StaticPropDrawRequest
{
	uint16 m_Unknown00;
	uint16 m_nTaggedProp;
	uint32 m_Unknown04;
};
static_assert(sizeof(StaticPropDrawRequest) == 8);
static_assert(offsetof(StaticPropDrawRequest, m_nTaggedProp) == 2);

struct StaticPropDrawList
{
	static constexpr uint32 MAX_ENTRIES = 0x3FC1;
	static constexpr unsigned int BASE_SHIFT = 6;
	uint8 m_Opaque00[0x8024];
	uint32 m_nTransEntryCount;
	uint32 m_nEntryCount;
	uint8 m_Opaque802C[4];
	const uint16* m_pEntryMap;
	uint8 m_Opaque8038[196720 - 0x8038];
	uint32 m_nBaseWords;
	uint32 GetPropIndexBase() const { return m_nBaseWords << BASE_SHIFT; }
private:
	StaticPropDrawList() = delete;
	StaticPropDrawList(const StaticPropDrawList&) = delete;
	StaticPropDrawList& operator=(const StaticPropDrawList&) = delete;
	~StaticPropDrawList() = delete;
};
static_assert(offsetof(StaticPropDrawList, m_nEntryCount) == 0x8028);
static_assert(offsetof(StaticPropDrawList, m_pEntryMap) == 0x8030);
static_assert(offsetof(StaticPropDrawList, m_nBaseWords) == 196720);

class CStaticProp
{
public:
	static constexpr int INDEX_TAG = 0x40000000;
	bool Init(int nIndex, const void* pRecord, void* pModel);
	int GetTaggedIndex() const { return m_nTaggedIndex; }
	float& FadeDistanceSquared() { return m_flFadeDistanceSquared; }
	float FadeDistanceSquared() const { return m_flFadeDistanceSquared; }
	const float* GetOrigin() const { return m_vecOrigin; }
	const float* GetAngles() const { return m_vecAngles; }
	float GetScale() const { return m_flScale; }
	model_t* GetModel() const { return m_pModel; }
	const float* GetWorldMins() const { return m_vecWorldMins; }
	const float* GetWorldMaxs() const { return m_vecWorldMaxs; }
	const float* GetLightingOrigin() const { return m_vecLightingOrigin; }
	const float* GetDiffuseModulation() const { return m_flDiffuseModulation; }
	uint16 GetCubemap() const { return m_nCubemap; }
private:
	CStaticProp() = delete;
	CStaticProp(const CStaticProp&) = delete;
	CStaticProp& operator=(const CStaticProp&) = delete;
	~CStaticProp() = delete;
	// Init +0x1BBE10 copies origin/angles, scale and model, builds the 3x4
	// scaled model-to-world matrix at +80 and transforms bounds to +128/+140.
	uint8 m_Unknown00[16];
	float m_vecOrigin[3];
	float m_vecAngles[3];
	float m_flScale;
	uint8 m_Unknown2C[4];
	model_t* m_pModel;
	uint8 m_Unknown38[12];
	uint32 m_nContents;
	int m_nTaggedIndex;
	uint8 m_Unknown4C[4];
	float m_ModelToWorld[3][4];
	float m_vecWorldMins[3];
	float m_vecWorldMaxs[3];
	float m_vecLightingOrigin[3];
	float m_flDiffuseModulation[4];
	uint8 m_UnknownB4[92];
	uint16 m_nCubemap;
	uint8 m_Unknown112[2];
	float m_flFadeDistanceSquared;
	uint8 m_Unknown118[8];
	friend struct CStaticPropLayoutCheck;
};
class CStaticPropMgr
{
public:
	static constexpr int MAX_STATIC_PROPS = 40960; // UnserializeModels map limit
	// Static to preserve the original nullable receiver guard without invoking
	// a C++ instance method on a null object.
	static int64 DrawStaticProps(CStaticPropMgr* pMgr, void* pList, const void* pRequests, unsigned int nCount);
	void UnserializeModels(void* pBuf);
	bool DistanceTest(int nProp, const float* vecOrigin, float flMaxDistSqr);
	CStaticProp* GetProps() const { return m_pProps; }
	int GetPropCount() const { return m_nPropCount; }
	int GetFirstClass() const { return m_nFirstClass; }
	int GetSecondClass() const { return m_nSecondClass; }
	model_t** GetModels() const { return m_ppModels; }
	int GetModelCount() const { return m_nModelCount; }
private:
	uint8 m_Unknown00[24];
	model_t** m_ppModels;
	uint8 m_Unknown20[16];
	int m_nModelCount;
	uint8 m_Unknown34[4];
	CStaticPropMgr() = delete;
	CStaticPropMgr(const CStaticPropMgr&) = delete;
	CStaticPropMgr& operator=(const CStaticPropMgr&) = delete;
	~CStaticPropMgr() = delete;
	CStaticProp* m_pProps;
	uint8 m_Unknown40[16];
	int m_nPropCount;
	uint8 m_Unknown54[4];
	int m_nFirstClass;
	int m_nSecondClass;
	friend struct CStaticPropLayoutCheck;
};
struct CStaticPropLayoutCheck
{
	static_assert(offsetof(CStaticProp, m_nTaggedIndex) == 72);
	static_assert(offsetof(CStaticProp, m_vecOrigin) == 16);
	static_assert(offsetof(CStaticProp, m_vecAngles) == 28);
	static_assert(offsetof(CStaticProp, m_flScale) == 40);
	static_assert(offsetof(CStaticProp, m_pModel) == 48);
	static_assert(offsetof(CStaticProp, m_nContents) == 68);
	static_assert(offsetof(CStaticProp, m_ModelToWorld) == 80);
	static_assert(offsetof(CStaticProp, m_vecWorldMins) == 128);
	static_assert(offsetof(CStaticProp, m_vecWorldMaxs) == 140);
	static_assert(offsetof(CStaticProp, m_vecLightingOrigin) == 152);
	static_assert(offsetof(CStaticProp, m_flDiffuseModulation) == 164);
	static_assert(offsetof(CStaticProp, m_nCubemap) == 272);
	static_assert(offsetof(CStaticProp, m_flFadeDistanceSquared) == 276);
	static_assert(sizeof(CStaticProp) == 288);
	static_assert(offsetof(CStaticPropMgr, m_pProps) == 56);
	static_assert(offsetof(CStaticPropMgr, m_ppModels) == 24);
	static_assert(offsetof(CStaticPropMgr, m_nModelCount) == 48);
	static_assert(offsetof(CStaticPropMgr, m_nFirstClass) == 88);
	static_assert(offsetof(CStaticPropMgr, m_nSecondClass) == 92);
	static_assert(offsetof(CStaticPropMgr, m_nPropCount) == 80);
};

// Shared native trampolines; each binding/hook is in the owning implementation.
inline bool(*v_CStaticProp__Init)(CStaticProp* pProp, int nIndex, const void* pRecord, void* pModel);
inline bool(*CStaticPropMgr__DistanceTest)(CStaticPropMgr* pMgr, int nProp, const float* vecOrigin, float flMaxDistSqr);
inline int64(*v_CStaticPropMgr__DrawStaticProps)(CStaticPropMgr* pMgr, void* pList, const void* pRequests, unsigned int nCount);
inline CStaticPropMgr* g_pStaticPropMgr;

// SDK converted-map batch policy. Uses the native (model, skin) batch key on
// converted maps, restoring (model, skin, cubemap) for stock maps.
void StaticProp_ApplyBatchPolicy(const char* pszMap, bool bConverted);

// Fade distance scale applied to static props on the current level (1.0 on stock maps).
float R2LookPropFade_GetAppliedScale();

#endif	// STATICPROPMGR_H
