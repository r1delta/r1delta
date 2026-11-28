//=============================================================================//
//
// Purpose: Settings of the movement VM and of the slide and grapple program
//          (CORE scripts/vscripts/movement/*.nut). The tuning variables keep
//          the names and units of the single player slide; the physics ones are
//          replicated, so a server decides for its clients, and the movement
//          program reads the same value on both peers.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_runtime.h"
#include "tier1/convar.h"

constexpr int MOVEMENT_PHYSICS_FLAGS = FCVAR_GAMEDLL | FCVAR_REPLICATED | FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE;
constexpr int MOVEMENT_VIEW_FLAGS = FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE;

// _autobhop.nut and the slide's jump rules read it.
static ConVar sv_autobunnyhopping("sv_autobunnyhopping", "0", FCVAR_GAMEDLL | FCVAR_REPLICATED, "Allow automatic bunnyhopping.");

// pilot_server.nut opts every pilot into the slide and grapple program on
// converted R2 maps (_r2, default on) and on stock R1 maps (_r1, default off).
static ConVar delta_pilot_movement_auto_r2("delta_pilot_movement_auto_r2", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Automatically enable the slide/grapple movement program for every pilot on converted R2 maps.", true, 0.0f, true, 1.0f);
static ConVar delta_pilot_movement_auto_r1("delta_pilot_movement_auto_r1", "0", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Automatically enable the slide/grapple movement program for every pilot on stock R1 maps.", true, 0.0f, true, 1.0f);
// pilot.nut stops sending the grapple button while this is 0.
static ConVar delta_pilot_grapple_enabled("delta_pilot_grapple_enabled", "0", FCVAR_GAMEDLL | FCVAR_REPLICATED | FCVAR_RELEASE,
	"Allow the grapple (+scriptCommand3) of the slide/grapple movement program. Replicated: a server decides for its clients.", true, 0.0f, true, 1.0f);
// slide_body.nut and pilot_server.nut honour it; 0 also releases any override left set.
static ConVar delta_pilot_slide_body("delta_pilot_slide_body", "1", FCVAR_GAMEDLL | FCVAR_REPLICATED | FCVAR_RELEASE,
	"Third-person slide body animation of the slide movement program (1 = on, 0 = off and releases any stuck override). Replicated.", true, 0.0f, true, 1.0f);

bool Movement_IsSlideBodyEnabled()
{
	return delta_pilot_slide_body.GetBool();
}

static ConVar delta_sp_landing_slowdown_scale("delta_sp_landing_slowdown_scale", "0", MOVEMENT_PHYSICS_FLAGS,
	"Landing movement slowdown multiplier (0=off, 1=full).", true, 0.0f, true, 1.0f);
static ConVar delta_sp_slide_friction_scale("delta_sp_slide_friction_scale", "1", MOVEMENT_PHYSICS_FLAGS,
	"Slide linear deceleration and exponential velocity-decay multiplier.", true, 0.0f, true, 4.0f);
static ConVar delta_sp_slide_ground_acceleration("delta_sp_slide_ground_acceleration", "300", MOVEMENT_PHYSICS_FLAGS,
	"Ground input acceleration while sliding, in native movement units (SP default 50, MP default 300).", true, 0.0f, true, 2000.0f);
static ConVar delta_sp_slide_retain_crouch("delta_sp_slide_retain_crouch", "1", MOVEMENT_PHYSICS_FLAGS,
	"Retain the crouched hull while sliding above the native fast-slide threshold.", true, 0.0f, true, 1.0f);

static ConVar delta_sp_slide_viewmodel_forward("delta_sp_slide_viewmodel_forward", "-2", MOVEMENT_VIEW_FLAGS, "Slide viewmodel forward offset.", true, -20.0f, true, 20.0f);
static ConVar delta_sp_slide_viewmodel_right("delta_sp_slide_viewmodel_right", "1", MOVEMENT_VIEW_FLAGS, "Slide viewmodel right offset.", true, -20.0f, true, 20.0f);
static ConVar delta_sp_slide_viewmodel_up("delta_sp_slide_viewmodel_up", "-1", MOVEMENT_VIEW_FLAGS, "Slide viewmodel up offset.", true, -20.0f, true, 20.0f);
static ConVar delta_sp_slide_viewmodel_pitch("delta_sp_slide_viewmodel_pitch", "2", MOVEMENT_VIEW_FLAGS, "Slide viewmodel pitch offset.", true, -90.0f, true, 90.0f);
static ConVar delta_sp_slide_viewmodel_yaw("delta_sp_slide_viewmodel_yaw", "0", MOVEMENT_VIEW_FLAGS, "Slide viewmodel yaw offset.", true, -90.0f, true, 90.0f);
static ConVar delta_sp_slide_viewmodel_roll("delta_sp_slide_viewmodel_roll", "-15", MOVEMENT_VIEW_FLAGS, "Slide viewmodel roll offset.", true, -90.0f, true, 90.0f);
