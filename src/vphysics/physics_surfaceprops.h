//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef VPHYSICS_PHYSICS_SURFACEPROPS_H
#define VPHYSICS_PHYSICS_SURFACEPROPS_H

#include "tier0/platform.h"

struct surfacedata_t;
struct surfacephysicsparams_t;
class ISaveRestoreOps;

// Native-owned records/tables exposed by the TFO extension. Their storage remains
// opaque; neither is an SDK allocation or an alias for the public surfacedata_t.
struct SurfacePropEntry_t;
struct WorldMaterialIndexTable_t;

// Complete TFO VPhysicsSurfaceProps001 table (vphysics.dll+0x1331C0).
// Slots 0..10 preserve the original public/vphysics_interface.h API. Extension
// names 11..15 describe the observed native operations, not claimed Source names.
class IPhysicsSurfaceProps
{
protected:
	virtual ~IPhysicsSurfaceProps() = 0;
	IPhysicsSurfaceProps() = delete;
	IPhysicsSurfaceProps(const IPhysicsSurfaceProps&) = delete;
	IPhysicsSurfaceProps& operator=(const IPhysicsSurfaceProps&) = delete;

public:
	virtual int ParseSurfaceData(const char* pFilename, const char* pTextfile) = 0;
	virtual int SurfacePropCount() const = 0;
	virtual int GetSurfaceIndex(const char* pSurfacePropName) const = 0;
	virtual void GetPhysicsProperties(int surfaceDataIndex, float* density, float* thickness, float* friction, float* elasticity) const = 0;
	virtual surfacedata_t* GetSurfaceData(int surfaceDataIndex) = 0;
	virtual const char* GetString(uint16 stringTableIndex) const = 0;
	virtual const char* GetPropName(int surfaceDataIndex) const = 0;
	virtual void SetWorldMaterialIndexTable(int* pMapArray, int mapSize) = 0;
	virtual void GetPhysicsParameters(int surfaceDataIndex, surfacephysicsparams_t* pParamsOut) const = 0;
	virtual ISaveRestoreOps* GetMaterialIndexDataOps() const = 0;
	virtual const SurfacePropEntry_t* GetSurfaceEntry(int surfaceDataIndex) const = 0;
	virtual int GetSurfaceEntryIndex(const SurfacePropEntry_t* pEntry) const = 0;
	virtual const WorldMaterialIndexTable_t* GetWorldMaterialIndexTable() const = 0;
	virtual int RemapWorldMaterialIndex(int materialIndex) const = 0;
	virtual const char* GetReservedMaterialName(int materialIndex) const = 0;
};

#endif // VPHYSICS_PHYSICS_SURFACEPROPS_H
