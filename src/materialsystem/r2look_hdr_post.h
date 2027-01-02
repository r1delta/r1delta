//=============================================================================//
//
// Purpose: Apex-faithful HDR Engine_Post pixel shader override for converted
//          R2/R5 maps: dual-layer wide bloom, native 33^3 ST.2084 PQ HDR 3D
//          LUT (.raw_hdr, maxPqValue = 100.0), and Frostbite blended filmic
//          tonemapping (Apex mat_debug_tonemapping = 6).
//
// Scoped strictly to active converted-map shader packs (ShaderPacks_GetActive).
// Stock Titanfall 1 maps and menus run the native Engine_Post shader untouched.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_HDR_POST_H
#define MATERIALSYSTEM_R2LOOK_HDR_POST_H

// Returns true when the native HDR Engine_Post override is actively handling
// tonemapping for the current frame (so secondary display curves must stay off
// to avoid double-curving).
bool R2LookHdrPost_IsActive();

#endif // MATERIALSYSTEM_R2LOOK_HDR_POST_H
