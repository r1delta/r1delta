#ifndef CULLING_REGION_H
#define CULLING_REGION_H

#include "tier0/platform.h"
#include "game/client/culling_region_core.h"

/* ==== REGION CULL TASK ================================================================================================================================ */
// Globals the task reads (TFO client.dll; see culling_region_core.h).
inline const region_cull::HierarchyNode* const* g_ppRegionCullNodes;
inline const region_cull::ItemBounds* const* g_ppRegionCullItems;
inline const uint8* g_pRegionCullArena;
inline region_cull::CullTask* g_pRegionCullTasks;
inline uint8* g_pRegionCullWorkerOutputs;
inline const uint32* g_pRegionCullSilhouetteCodes;
inline const uint32* g_pRegionCullEdgeEvents;
inline const region_cull::Vec4* g_pRegionCullAbsoluteValueMask;
inline const region_cull::Vec4* g_pRegionCullCornerSelectMasks;
inline const region_cull::Vec4* g_pRegionCullXyzMask;
inline const region_cull::Vec4* g_pRegionCullViewOrigin;
inline const region_cull::Vec4* g_pRegionCullProjectionNormal;
inline const region_cull::Vec4* g_pRegionCullSidePlanes;
inline const uint32* g_pRegionCullSidePlaneCount;
inline const uint32* g_pRegionCullIndividualTestThreshold;
inline const uint32* g_pRegionCullTaskSplitThreshold;
inline const region_cull::Vec4* g_pRegionCullEdgePlanes;

// client.dll import address table slots of the vstdlib scheduler entry points
// the task calls. Bound by the loader after the hook context attaches, so they
// are read from the host init callback.
inline void* const* g_ppWT_TryDoTaskItem;
inline void* const* g_ppWT_DefaultAbortCondition;
inline void* const* g_ppWT_AppendTaskItems_Begin;
inline void* const* g_ppWT_AppendTaskItems_End;


#endif // CULLING_REGION_H
