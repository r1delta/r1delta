//=============================================================================//
//
// Purpose: Shared configuration and convars for the mp_wargames-style
//          diegetic world border (box or cylinder arena ring).
//
// Replicated convars keep server enforcement (sv_r1delta_worldborder.nut) and
// client 3D holographic wall rendering (worldborder_render.cpp) in sync with
// zero extra network messages.
//
//=============================================================================//
#ifndef GAME_SHARED_WORLDBORDER_H
#define GAME_SHARED_WORLDBORDER_H

#include "game/shared/worldborder_logic.h"
#include "tier1/convar.h"

// Replicated convars (shared between client and server).
extern ConVar r1d_border_enable;
extern ConVar r1d_border_shape;
extern ConVar r1d_border_min_x;
extern ConVar r1d_border_max_x;
extern ConVar r1d_border_min_y;
extern ConVar r1d_border_max_y;
extern ConVar r1d_border_center_x;
extern ConVar r1d_border_center_y;
extern ConVar r1d_border_radius;
extern ConVar r1d_border_z_min;
extern ConVar r1d_border_z_max;
extern ConVar r1d_border_vis_dist;
extern ConVar r1d_border_pushback;
extern ConVar r1d_border_oob_time;
extern ConVar r1d_border_color;
extern ConVar r1d_border_material;
extern ConVar r1d_border_glow_width;
extern ConVar r1d_border_glow_brightness;

// Server-side ring shrink request convars (consumed by sv_r1delta_worldborder.nut).
extern ConVar r1d_border_shrink_seq;
extern ConVar r1d_border_shrink_target;
extern ConVar r1d_border_shrink_duration;
extern ConVar r1d_border_shrink_delay;

// Builds the current live config snapshot from the replicated convars.
WorldBorderConfig_t WorldBorder_ReadConfig(const char* pszMapName);

#endif // GAME_SHARED_WORLDBORDER_H
