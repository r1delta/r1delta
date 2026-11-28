//=============================================================================//
//
// Purpose: Native material-combo adapters for external shader packs.
//
// The selectors run the native shader class first, then replace only the pixel
// shader name/static index when an enabled addon's explicit map selection
// supplies the corresponding program. Native vertex formats, shadow state and
// dynamic combo layouts are preserved. VertexLitGeneric runs after the required
// R1-content combo translation.
//
// No pack, a nonmatching map or the menu leaves native selector output intact.
// Program sources, shading terms and map lists belong to addon content; the
// SDK has no default R2_UBER policy. See docs/re/r2look.md.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_SHADEROVERRIDE_H
#define MATERIALSYSTEM_R2LOOK_SHADEROVERRIDE_H

#include "tier0/platform.h"

// Render flags the LightmappedGeneric and VertexLitGeneric selectors read
// (dword at byte_1802A91C0 + 60): 0x400000 real-time light texture path,
// 0x1000000 its opposite, 0x2000000 shadow-array statics.
inline const uint32* g_pnShaderRenderFlags;


#endif // MATERIALSYSTEM_R2LOOK_SHADEROVERRIDE_H
