//=============================================================================//
//
// Purpose: Reconstructed full build of the node graph (.ain). The TFO server
//          keeps the build stages but lost the function that runs them; the
//          SDK runs the stages in order, then rebuilds the path clusters and
//          cluster links, which have no native builder left.
//          Addresses are recorded in docs/re/server_features.md.
//
//=============================================================================//
#ifndef AI_NETWORKBUILDER_H
#define AI_NETWORKBUILDER_H
#include "tier0/platform.h"
#include "game/server/ai_network.h"
#include "game/server/ai_networkmanager.h"

//-----------------------------------------------------------------------------
// Build passes (ai_networkbuilder*.cpp)
//-----------------------------------------------------------------------------
// Runs every stage of the build on the network; with bRunScriptCallback the
// server script's CodeCallback_AINFileBuilt runs before the cleanup.
bool AIN_RunFullBuild(CAI_Network* const pNetwork, const bool bRunScriptCallback);

// Recomputes the per hull safety values of every node.
void AIN_ComputeNodeSafety(CAI_Network* const pNetwork);

// Logs a build stage (developer output).
void AIN_LogBuildStage(const char* const pszStage, const CAI_Network* const pNetwork);

// Map entity passes (ai_networkbuilder_entities.cpp).
void AIN_AddPathPointNodes(CAI_Network* const pNetwork);
void AIN_AddTraverseNodes(CAI_Network* const pNetwork);
void AIN_MarkIndoorNodes(CAI_Network* const pNetwork);

// Zone pass (ai_networkbuilder_zones.cpp), in place of InitZones (0x367EE0).
// The loader reads a hull's zone bit count (zones^2) as a signed short, so a
// graph loads with at most AI_MAX_ZONES_PER_HULL zones per hull.
constexpr int AI_MAX_ZONES_PER_HULL = 181;
void AIN_InitZones(CAI_Network* const pNetwork);

// Link test cache (ai_linkcache.cpp), on with -r1delta_ain_link_cache <file>:
// ComputeConnection results of the previous build are reused and this
// build's are written back (AIN_LinkCacheSave, after the link stage).
bool AIN_LinkCacheWanted();
void AIN_LinkCacheSave();

// Path clusters (ai_networkbuilder_clusters.cpp), their repair
// (ai_networkbuilder_clusterrepair.cpp) and their links
// (ai_networkbuilder_clusterlinks.cpp).
bool AIN_BuildClusters(CAI_Network* const pNetwork);
bool AIN_RefineClusters(CAI_Network* const pNetwork);
bool AIN_RepairClusterConnectivity(CAI_Network* const pNetwork);
bool AIN_BuildClusterLinks(CAI_Network* const pNetwork);

// Cluster membership; the cluster's centroid and safety follow its members.
bool AIN_AddNodeToCluster(const CAI_Network* const pNetwork, CAI_Node* const pNode, CAI_Cluster* const pCluster);
void AIN_RemoveNodeFromCluster(const CAI_Network* const pNetwork, CAI_Node* const pNode, CAI_Cluster* const pCluster);

// Squared distance, summed z, y, x as the server does.
inline float AIN_DistanceSqr(const AIVector_t& a, const AIVector_t& b)
{
	const float dx = a.x - b.x;
	const float dy = a.y - b.y;
	const float dz = a.z - b.z;
	return ((dz * dz) + (dy * dy)) + (dx * dx);
}

//-----------------------------------------------------------------------------
// Builder tables (ai_networkbuilder.cpp)
//-----------------------------------------------------------------------------
bool AIN_TestTableBit(const CServerUtlVector<CAI_VarBitVec>* const pTable, const int nRow, const int nBit);
void AIN_SetTableBit(CServerUtlVector<CAI_VarBitVec>* const pTable, const int nRow, const int nBit, const bool bValue);

// Hull 0 connectivity between two nodes, cached in the builder's tables.
bool AIN_IsGroundConnected(CAI_Node* const pNodeA, CAI_Node* const pNodeB);

// Appends to one of the server's CUtlVector<int>.
bool AIN_AppendInt(CServerUtlVector<int>* const pVector, const int nValue);

// Path cluster by index, or null.
CAI_Cluster* AIN_GetCluster(const int nIndex);


inline void(*CUtlVector_CVarBitVec__Purge)(CServerUtlVector<CAI_VarBitVec>* thisptr);
inline int(*CUtlVector_CVarBitVec__InsertMultipleBefore)(CServerUtlVector<CAI_VarBitVec>* thisptr, int nElem, int nNum);
inline void(*CUtlMemory_int__Grow)(CServerUtlVector<int>* thisptr, int nNum);

// These operate on the global vectors below; the first argument is unused.
inline void(*AIPathClusters__Purge)(void);
inline void(*AIClusterLinks__Purge)(void);
inline void(*AIPathClusters__Grow)(void* unused, int64 nNum);
inline void(*AIClusterLinks__EnsureCapacity)(void* unused, int64 nNum);
inline void(*AITraverseNodes__Grow)(void* unused, int64 nNum);

inline void(*v_UTIL_TraceLine)(const AIVector_t* pStart, const AIVector_t* pEnd, int64 nMask, int64 pIgnore, int nCollisionGroup, void* pTrace);

// Hull definitions (Hull_t*[MAX_HULLS]).
inline const uintp* g_pAIHulls;
// IEngineTrace*.
inline void** g_ppEngineTraceServer;

// Builder tables, one bit vector per node.
inline CServerUtlVector<CAI_VarBitVec>* g_pAINearbyTable;          // Pairs the neighbor seeding marked.
inline CServerUtlVector<CAI_VarBitVec>* g_pAIHullTestedTable;      // Pairs with a cached hull 0 test.
inline CServerUtlVector<CAI_VarBitVec>* g_pAIHullConnectedTable;   // Result of that test.
inline CServerUtlVector<CAI_VarBitVec>* g_pAINeighborsTable;
inline CAI_VarBitVec* g_pAIDidSetNeighborsTable;
inline int64* g_pAIBuildContext;      // Result of CAI_NetworkBuilder::BeginBuild.
inline CAI_Network** g_ppAIBuildNetwork; // Network being built.
inline bool* g_pbAIDynamicLinksInitialized;

inline CServerUtlVector<CAI_TraverseNode>* g_pAITraverseNodes;
inline CServerUtlVector<CAI_Cluster*>* g_pAIPathClusters;
inline CServerUtlVector<CAI_ClusterLink*>* g_pAIClusterLinks;


#endif // AI_NETWORKBUILDER_H
