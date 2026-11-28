//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Shared util code between client and server.
//
//=============================================================================//

#ifndef UTIL_SHARED_H
#define UTIL_SHARED_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "mathlib/vector.h"
#include "tier1/utlvector.h"
#include "engine/ienginetrace.h"

class CBaseEntity;
class C_BaseEntity;
class IHandleEntity;

//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------
class CGameTrace;
class CBasePlayer;
typedef CGameTrace trace_t;
/* ==== CLIENT ENTITIES ================================================================================================================================= */
// C_BasePlayer for an entity index (1 to maxclients), else null.
inline void*(*v_UTIL_PlayerByIndex)(int nIndex);



//-----------------------------------------------------------------------------
// Language IDs.
//-----------------------------------------------------------------------------
#define LANGUAGE_ENGLISH				0
#define LANGUAGE_GERMAN					1
#define LANGUAGE_FRENCH					2
#define LANGUAGE_BRITISH				3



typedef bool (*ShouldHitFunc_t)( IHandleEntity *pHandleEntity, int contentsMask );

//-----------------------------------------------------------------------------
// traceline methods
//-----------------------------------------------------------------------------
// TFO has five slots: ShouldHitEntity, GetTraceType, and the three setters.
// Its ITraceFilter has no destructor or trace-info slots.
class CTraceFilterSimple : public CTraceFilter
{
public:
	CTraceFilterSimple(const IHandleEntity* passentity = nullptr, int collisionGroup = 0)
		: m_pPassEnt(passentity), m_tracingEnt(nullptr), m_collisionGroup(collisionGroup)
	{
	}
	bool ShouldHitEntity(IHandleEntity* pHandleEntity, int contentsMask) override;
	virtual void SetPassEntity(const IHandleEntity* pPassEntity) { m_pPassEnt = pPassEntity; }
	virtual void SetCollisionGroup(int iCollisionGroup) { m_collisionGroup = iCollisionGroup; }
	virtual void SetTracingEntity(const CBaseEntity* pTracingEntity) { m_tracingEnt = pTracingEntity; }

	const IHandleEntity *GetPassEntity( void ){ return m_pPassEnt;}

public:
	const IHandleEntity *m_pPassEnt;
	const CBaseEntity *m_tracingEnt;
	int m_collisionGroup;

};

static_assert(offsetof(CTraceFilterSimple, m_pPassEnt) == 8);
static_assert(offsetof(CTraceFilterSimple, m_tracingEnt) == 16);
static_assert(offsetof(CTraceFilterSimple, m_collisionGroup) == 24);
static_assert(sizeof(CTraceFilterSimple) == 32);

// The client has the same TFO layout but a different native collision policy
// and tracing-entity type. Keep it distinct in the combined client/server SDK.
class C_TraceFilterSimple : public CTraceFilter
{
public:
	C_TraceFilterSimple(const IHandleEntity* passentity = nullptr, int collisionGroup = 0)
		: m_pPassEnt(passentity), m_tracingEnt(nullptr), m_collisionGroup(collisionGroup)
	{
	}
	bool ShouldHitEntity(IHandleEntity* pHandleEntity, int contentsMask) override;
	virtual void SetPassEntity(const IHandleEntity* pPassEntity) { m_pPassEnt = pPassEntity; }
	virtual void SetCollisionGroup(int iCollisionGroup) { m_collisionGroup = iCollisionGroup; }
	virtual void SetTracingEntity(const C_BaseEntity* pTracingEntity) { m_tracingEnt = pTracingEntity; }

	const IHandleEntity* GetPassEntity(void) { return m_pPassEnt; }

public:
	const IHandleEntity* m_pPassEnt;
	const C_BaseEntity* m_tracingEnt;
	int m_collisionGroup;
};

static_assert(offsetof(C_TraceFilterSimple, m_pPassEnt) == 8);
static_assert(offsetof(C_TraceFilterSimple, m_tracingEnt) == 16);
static_assert(offsetof(C_TraceFilterSimple, m_collisionGroup) == 24);
static_assert(sizeof(C_TraceFilterSimple) == 32);

//--------------------------------------------------------------------------------------------------------------
/**
 * Given a position and a ray, return the shortest distance between the two.
 * If 'pos' is beyond either end of the ray, the returned distance is negated.
 */
inline float DistanceToRay( const Vector &pos, const Vector &rayStart, const Vector &rayEnd, float *along = NULL, Vector *pointOnRay = NULL )
{
	Vector to = pos - rayStart;
	Vector dir = rayEnd - rayStart;
	float length = dir.NormalizeInPlace();

	float rangeAlong = DotProduct( dir, to );
	if (along)
	{
		*along = rangeAlong;
	}

	float range;

	if (rangeAlong < 0.0f)
	{
		// off start point
		range = -(pos - rayStart).Length();

		if (pointOnRay)
		{
			*pointOnRay = rayStart;
		}
	}
	else if (rangeAlong > length)
	{
		// off end point
		range = -(pos - rayEnd).Length();

		if (pointOnRay)
		{
			*pointOnRay = rayEnd;
		}
	}
	else // within ray bounds
	{
		Vector onRay = rayStart + rangeAlong * dir;
		range = (pos - onRay).Length();

		if (pointOnRay)
		{
			*pointOnRay = onRay;
		}
	}

	return range;
}


//--------------------------------------------------------------------------------------------------------------
/**
* Macro for creating an interface that when inherited from automatically maintains a list of instances
* that inherit from that interface.
*/

// interface for entities that want to a auto maintained global list
#define DECLARE_AUTO_LIST( interfaceName ) \
	class interfaceName; \
	abstract_class interfaceName \
	{ \
	public: \
		interfaceName( bool bAutoAdd = true ); \
		virtual ~interfaceName(); \
		static void AddToAutoList( interfaceName *pElement ) { m_##interfaceName##AutoList.AddToTail( pElement ); } \
		static void RemoveFromAutoList( interfaceName *pElement ) { m_##interfaceName##AutoList.FindAndFastRemove( pElement ); } \
		static const CUtlVector< interfaceName* >& AutoList( void ) { return m_##interfaceName##AutoList; } \
	private: \
		static CUtlVector< interfaceName* > m_##interfaceName##AutoList; \
	};

// Creates the auto add/remove constructor/destructor...
// Pass false to the constructor to not auto add
#define IMPLEMENT_AUTO_LIST( interfaceName ) \
	CUtlVector< class interfaceName* > interfaceName::m_##interfaceName##AutoList; \
	interfaceName::interfaceName( bool bAutoAdd ) \
	{ \
		if ( bAutoAdd ) \
		{ \
			AddToAutoList( this ); \
		} \
	} \
	interfaceName::~interfaceName() \
	{ \
		RemoveFromAutoList( this ); \
	}

//--------------------------------------------------------------------------------------------------------------
// You can use this if you need an autolist without an extra interface type involved.
// To use this, just inherit (class Mine : public TAutoList<Mine> {)
template< class T >
class TAutoList
{
public:
	typedef CUtlVector< T* > AutoListType;

	static AutoListType &GetAutoList()
	{
		return m_autolist;
	}

protected:
	TAutoList()
	{
		m_autolist.AddToTail( static_cast< T* >( this ) );
	}

	virtual ~TAutoList()
	{
		m_autolist.FindAndFastRemove( static_cast< T* >( this ) );
	}

private:
	static AutoListType m_autolist;
};

template< class T >
CUtlVector< T* > TAutoList< T >::m_autolist;

#endif // UTIL_SHARED_H
