//=============================================================================//
//
// Purpose: Scene depth snapshot for translucent water depth-blend in the
//          R2/R5 LightmappedGeneric and VertexLitGeneric uber shaders.
//
// D3D11 forbids reading a depth-stencil texture as an SRV while it is bound
// as a DSV. On the first depth-blend water draw of a frame (or when the bound
// depth texture changes), this helper copies the currently bound depth buffer
// into a separate read-only Texture2D<float> (resolving sample 0 via a tiny
// fullscreen pass when MSAA is active) and binds it at PS slot t30 without
// disturbing depth testing. Non-water draws are untouched.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_WATER_DEPTH_H
#define MATERIALSYSTEM_R2LOOK_WATER_DEPTH_H

#include "tier0/platform.h"

struct ID3D11DeviceContext;

// Snapshots the currently bound depth-stencil buffer (once per frame/pass)
// and binds its Texture2D<float> SRV at PS slot t30 for R2_WATER shaders.
void R2LookWaterDepth_PrepareForDraw(ID3D11DeviceContext* pContext);

// Releases owned D3D11 resources before device shutdown.
void R2LookWaterDepth_Shutdown(void);

#endif // MATERIALSYSTEM_R2LOOK_WATER_DEPTH_H
