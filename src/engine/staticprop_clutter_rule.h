//=============================================================================//
//
// Purpose: The clutter prop rule used by CStaticPropMgr::UnserializeModels:
//          world bounds of a placed prop and the solid + small + isolated test
//
// Pure computation on prop bounds; the same inputs give the same set in every
// process (client, listen server, dedicated server).
//
//=============================================================================//
#ifndef ENGINE_STATICPROP_CLUTTER_RULE_H
#define ENGINE_STATICPROP_CLUTTER_RULE_H

#include "tier0/platform.h"
#include <vector>

struct ClutterProp_t
{
	float vecMins[3];   // world bounds
	float vecMaxs[3];
	bool bCounted;      // bounds known and not part of a prop cluster: a candidate and a neighbour
	bool bSolid;        // collides (sprp solid type the engine keeps)
};

//-----------------------------------------------------------------------------
// Purpose: world bounds of a model's bounds placed with Source angles
//          (pitch, yaw, roll in degrees), a uniform scale and an origin;
//          false when the result is not finite
//-----------------------------------------------------------------------------
bool ClutterProps_WorldBounds(const float vecOrigin[3], const float vecAngles[3], const float flScale,
	const float vecModelMins[3], const float vecModelMaxs[3], float vecOutMins[3], float vecOutMaxs[3]);

//-----------------------------------------------------------------------------
// Purpose: marks every counted, solid prop whose longest world side is under
//          flMaxSize and whose bounds grown by flGap touch no other counted
//          prop's bounds; returns the number marked (vbSkip is resized to
//          the prop count)
//-----------------------------------------------------------------------------
int ClutterProps_Select(const std::vector<ClutterProp_t>& vProps, const float flMaxSize, const float flGap, std::vector<uint8>& vbSkip);

#endif // ENGINE_STATICPROP_CLUTTER_RULE_H
