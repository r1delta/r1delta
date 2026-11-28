//=============================================================================//
//
// Purpose: Faster vphysics box traces against large collision models (the
//          solid prop clusters of converted maps) for every caller: player
//          movement on the client and the server, bullets, AI, graph builds.
//
// Every hull trace of a player's move code, the server's AI move probe and
// the AI graph build reaches CPhysicsCollision::TraceBox once per static prop
// whose box the trace crosses. The stock traversal of a collide's ledge tree
// (CTraceSolver::SweepLedgeTree, 0x3FB60) descends into every node whose
// bounding sphere comes within the swept box's bounding sphere radius of the
// infinite line through the ray, and runs the exact per ledge sweep (0x3F960,
// a GJK-style test) on every leaf it reaches; on Kings Canyon's large props
// and solid prop clusters most of those sweeps miss. Standing or jumping
// beside a wall in a dense prop area costs milliseconds per frame, and a
// wallrun or wall hang traces several times per tick on both the client
// (prediction) and the server (docs/WALL_JUMP_LAG.md).
//
// The traversal of TraceBox is replaced: the swept box is moved
// into the model's coordinates (inverse of the prop's angles, origin and
// scale; a rotated box by its bounding box there), a bounding volume
// hierarchy over the ledges' exact boxes picks the ledges that box can touch
// (swept box against ledge box, then a separating axis test against each
// flat triangle), and each goes, nearest first, to the stock per ledge sweep.
// A ledge is skipped only when the swept box provably cannot touch it, so the
// result is the stock result; phys_trace_index_verify N re-runs every Nth
// trace with the stock traversal and counts differences. The index of a
// collide is built on its first trace and dropped by its compact-surface
// destructor before native storage is freed. Collides with few ledges keep the
// stock traversal. The AI graph build (game/server/ai_graphbuild.cpp) is one
// user: it reads the statistics and frees the indexes when it is done.
// docs/WALL_JUMP_LAG.md, docs/re/ai_graph.md "Trace index".
//
//=============================================================================//
#ifndef VPHYSICS_PHYSICSCOLLISION_TRACEINDEX_H
#define VPHYSICS_PHYSICSCOLLISION_TRACEINDEX_H

#include "tier0/platform.h"

// Statistics of the traces since the last call (or since the start); the AI
// graph build logs them per stage.
struct PhysTraceIndexStats_t
{
	int64 m_nTraceBox;          // CPhysicsCollision::TraceBox calls.
	int64 m_nAccelerated;       // Of them, handled by the accelerated traversal.
	int64 m_nLedgeCandidates;   // Ledges whose box the swept box overlaps.
	int64 m_nLedgeSweeps;       // Ledges handed to the stock per ledge sweep.
	int64 m_nVerified;          // Traces compared with the stock traversal.
	int64 m_nVerifyMismatch;    // Of them, with a different result.
	int64 m_nCollidesIndexed;   // Collision models indexed.
};

// Returns the statistics gathered since the previous call and resets them.
PhysTraceIndexStats_t PhysTraceIndex_TakeStats();

// Frees the collision indexes (the build is over).
void PhysTraceIndex_Shutdown();

class IVP_Compact_Ledgetree_Node;

// Native-owned solver view. Construction, storage and teardown belong to vphysics.
class CTraceSolver
{
public:
	int64 SweepLedge(const IVP_Compact_Ledgetree_Node* pNode);

private:
	CTraceSolver() = delete;
	CTraceSolver(const CTraceSolver&) = delete;
	CTraceSolver& operator=(const CTraceSolver&) = delete;
	~CTraceSolver() = delete;
};

#endif // VPHYSICS_PHYSICSCOLLISION_TRACEINDEX_H
