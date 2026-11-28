//=============================================================================//
//
// Purpose: Cached AABB evaluation for vphysics compact ledge trees.
//
// During map load on large converted maps (Kings Canyon: 35,198 static props
// and 1,456 solid prop clusters), vphysics recomputes transformed world AABBs
// by walking every ledge and triangle edge of every collide instance:
//   - CPhysicsCollision::CollideGetAABB (0x456C0 -> 0x453F0 -> 0x3EE10) during
//     CStaticProp::Init (engine.dll+0x1BC8F3).
//   - ComputeLedgeTreeTransformedAABB (0x9EF30 -> 0x9EBC0) during static
//     physics BVH construction on both server and client.
//
// Both traverse the same IVP_Compact_Ledgetree_Node tree and compute exact
// min/max of M * v + t over the ledge vertices. Caching the deduplicated
// vertex set and local IVP AABB per ledge-tree root gives an O(1) exact result
// for axis-aligned/90-degree rotations (all prop clusters and unrotated props)
// and a 4-wide SSE scan over unique vertices for arbitrary rotations. Entries
// are evicted by CPhysCollideCompactSurface's native destructor before it frees
// the original surface and every cached scaled copy. See docs/re/vphysics_aabb.md.
//
//=============================================================================//
#ifndef VPHYSICS_PHYSICSCOLLISION_AABB_H
#define VPHYSICS_PHYSICSCOLLISION_AABB_H

class IVP_Compact_Surface;

// Evicts the ledge-tree root of one surface before its native owner frees it.
void PhysAabbCache_ForgetSurface(const IVP_Compact_Surface* pSurface);

// Frees all cached AABB entries.
void PhysAabbCache_Shutdown();


#endif // VPHYSICS_PHYSICSCOLLISION_AABB_H
