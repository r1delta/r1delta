//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef VPHYSICS_PHYSICS_COLLIDE_H
#define VPHYSICS_PHYSICS_COLLIDE_H

#include "tier0/platform.h"
#include "mathlib/vector.h"
#include "tier1/utlvector.h"
#include "vcollide.h"

class IVP_SurfaceManager;
class IVP_Compact_Ledge;
class IVP_Compact_Surface;
template <class T> class IVP_U_BigVector;
struct collidemap_t;
struct Ray_t;
class CGameTrace;
class IConvexInfo;

// Original vphysics/physics_trace.h interface. The full native sequence is
// retained; the TFO CPhysCollide extension has 17 slots (table +0x131A80).
class IPhysCollide
{
protected:
	virtual ~IPhysCollide() = 0;
	IPhysCollide() = delete;
	IPhysCollide(const IPhysCollide&) = delete;
	IPhysCollide& operator=(const IPhysCollide&) = delete;

public:
	virtual IVP_SurfaceManager* CreateSurfaceManager(int16& collideType, float scale = 1.0f) const = 0;
	virtual void GetAllLedges(IVP_U_BigVector<IVP_Compact_Ledge>& ledges) const = 0;
	virtual uint GetSerializationSize() const = 0;
	virtual uint SerializeToBuffer(char* pDest, bool bSwap = false) const = 0;
	virtual int GetVCollideIndex() const = 0;
	virtual Vector GetMassCenter() const = 0;
	virtual void SetMassCenter(const Vector& massCenter) = 0;
	virtual Vector GetOrthographicAreas() const = 0;
	virtual void SetOrthographicAreas(const Vector& areas) = 0;
	virtual float GetSphereRadius() const = 0;
	virtual void OutputDebugInfo() const = 0;
};

class CPhysCollide : public IPhysCollide
{
public:
	virtual const IVP_Compact_Surface* GetCompactSurface() const = 0;
	// TFO additions: +0xB880 returns the active scaled surface at object+0x10;
	// +0xB8A0 returns the active scaled map at +0x50. Descriptive recovered names.
	virtual const IVP_Compact_Surface* GetScaledCompactSurface() const = 0;
	virtual void ComputeOrthographicAreas(float epsilon) = 0;
	virtual const collidemap_t* GetCollideMap() const = 0;
	virtual const collidemap_t* GetScaledCollideMap() const = 0;

protected:
	CPhysCollide() = delete;
	CPhysCollide(const CPhysCollide&) = delete;
	CPhysCollide& operator=(const CPhysCollide&) = delete;
	~CPhysCollide() override;
};

// Concrete compact-surface owner. TFO caches every quantized scale until
// destruction; the active scaled surface alone does not describe that lifetime.
class CPhysCollideCompactSurface : public CPhysCollide
{
public:
	static void Destruct(CPhysCollideCompactSurface* pThis);

private:
	struct scaled_surface_t
	{
		int m_nScale;
		IVP_Compact_Surface* m_pSurface;
	};

	CPhysCollideCompactSurface() = delete;
	CPhysCollideCompactSurface(const CPhysCollideCompactSurface&) = delete;
	CPhysCollideCompactSurface& operator=(const CPhysCollideCompactSurface&) = delete;
	~CPhysCollideCompactSurface() override;

	IVP_Compact_Surface* m_pCompactSurface;
	IVP_Compact_Surface* m_pScaledCompactSurface;
	CUtlVector<scaled_surface_t> m_ScaledSurfaces;
	Vector m_orthoAreas;
	collidemap_t* m_pCollideMap;
	collidemap_t* m_pScaledCollideMap;
};
static_assert(sizeof(CPhysCollideCompactSurface) == 0x58);

// Opaque native-owned receiver, not a second IPhysicsCollision vtable model.
// Static explicit receivers detour the actual native implementations, including
// the virtual-entry thunk targets, without fabricating an SDK-owned object.
class CPhysicsCollision
{
public:
	static void TraceBox(CPhysicsCollision* pThis, const Ray_t* pRay, uint contentsMask,
		IConvexInfo* pConvexInfo, const CPhysCollide* pCollide, const Vector* pOrigin,
		const QAngle* pAngles, float scale, CGameTrace* pTrace);

private:
	CPhysicsCollision() = delete;
	CPhysicsCollision(const CPhysicsCollision&) = delete;
	CPhysicsCollision& operator=(const CPhysicsCollision&) = delete;
	~CPhysicsCollision() = delete;
};

#endif // VPHYSICS_PHYSICS_COLLIDE_H
