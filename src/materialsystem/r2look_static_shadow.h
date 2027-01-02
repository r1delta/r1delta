//=============================================================================//
//
// Purpose: One-time GPU-baked whole-map static sun shadow map (t29 + b5) for
//          converted R2/R5 maps so giant canyon cliffs, towers, arches, and
//          buildings cast continuous sun shadows all the way to the horizon
//          beyond Titanfall 1's short 3-cascade CSM range.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_STATIC_SHADOW_H
#define MATERIALSYSTEM_R2LOOK_STATIC_SHADOW_H

// Called once per frame on the D3D11 render thread; lazily bakes the whole-map
// static sun shadow map once per converted map and keeps PS t29 / b5 bound.
void R2LookStaticShadow_EnsureBound();

// Releases GPU shadow resources on device shutdown or level unload.
void R2LookStaticShadow_Release();

#endif // MATERIALSYSTEM_R2LOOK_STATIC_SHADOW_H
