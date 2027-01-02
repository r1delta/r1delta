//=============================================================================//
//
// Purpose: R1Delta's client settings: archived variables read by the
//          content's scripts and menus, and the commands scripts attach
//          to with RegisterConCommandTriggeredCallback.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "game/client/r2look_dof.h"

#include <algorithm>
#include <cmath>

//-----------------------------------------------------------------------------
// Settings read by scripts and menus
//-----------------------------------------------------------------------------
static ConVar delta_enable_ads_sway("delta_enable_ads_sway", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Enable/disable viewmodel ads sway.");
static ConVar delta_pdata_store("delta_pdata_store", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE | FCVAR_HIDDEN, "Internal: marks profile.cfg persistent data as a mirror of persistent_data.txt. Do not change.");
static ConVar cl_hold_to_rodeo_enable("cl_hold_to_rodeo_enable", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "0: Automatic rodeo. 1: Hold to rodeo ALL titans. 2: Hold to rodeo friendlies, automatically rodeo hostile titans.");
static ConVar delta_improved_colorblind("delta_improved_colorblind", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Allows certain other things to change color depending on your colorblind setting.");
static ConVar delta_hud_grenade_style("delta_hud_grenade_style", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Grenade indicator style. 0: 2D Texture. 1: 3D Model.");
static ConVar delta_hud_objective_opacity("delta_hud_objective_opacity", "255", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Opacity for objective markers on the hud (CTF Flag, Hardpoint control points, etc).");
static ConVar delta_hud_show_AT_hint("delta_hud_show_AT_hint", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show anti-titan weapon hint.");
static ConVar delta_hud_show_challenge_completed("delta_hud_show_challenge_completed", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show challenge completed notification.");
static ConVar delta_hud_show_chat("delta_hud_show_chat", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show chat.");
static ConVar delta_hud_show_flyout("delta_hud_show_flyout", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show information about your weapons when you switch between them.");
static ConVar delta_hud_show_hitmarkers("delta_hud_show_hitmarkers", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show hitmarkers. 0: No hitmarkers. 1: Show all hitmarkers. 2: Only normal hitmarker. 3: Only weak/critical hitmarker.");
static ConVar delta_hud_show_keybind_icons("delta_hud_show_keybind_icons", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show persistent button prompts for your weapons and abilities on the HUD.");
static ConVar delta_hud_show_levelup("delta_hud_show_levelup", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show level-up notification.");
static ConVar delta_hud_show_obituaries("delta_hud_show_obituaries", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show obituaries for player kills and deaths.");
static ConVar delta_hud_show_titan_earnings("delta_hud_show_titan_earnings", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show titan timer earnings below the crosshair.");
static ConVar delta_hud_show_vdu("delta_hud_show_vdu", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show character VDUs on the top right.");
static ConVar delta_hud_show_xpbar("delta_hud_show_xpbar", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show XP bar.");
static ConVar delta_hud_misc_changes("delta_hud_misc_changes", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Enable some small miscellaneous r1delta hud changes.");
static ConVar delta_play_hitsounds("delta_play_hitsounds", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Play hitsounds.");
static ConVar delta_play_killsounds("delta_play_killsounds", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Play killsounds.");
static ConVar delta_hud_show_xpsplash("delta_hud_show_xpsplash", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Show XP splash.");
static ConVar delta_hud_xpsplash_stack("delta_hud_xpsplash_stack", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Stack XP splash lines of the same type.");
static ConVar delta_old_reticles("delta_old_reticles", "0", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Do vanilla reticle behavior, so that theyre kinda broken above 90 fov.");
static ConVar delta_server_browser_style("delta_server_browser_style", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE, "Server browser style. 0: Classic list. 1: Tile grid with a preview of the selected server.");

//-----------------------------------------------------------------------------
// Purpose: body of the commands below; client scripts attach their behavior
//          with RegisterConCommandTriggeredCallback, the command itself only
//          has to exist so it can be bound and run
//-----------------------------------------------------------------------------
static void ScriptTriggeredCommand_f(const CCommand& /*args*/)
{
}

static ConCommand toggleFullscreenMap("+toggleFullscreenMap", ScriptTriggeredCommand_f, "Toggles the fullscreen map.", FCVAR_CLIENTDLL);
static ConCommand voteYes("+voteYes", ScriptTriggeredCommand_f, "Vote yes.", FCVAR_CLIENTDLL);
static ConCommand voteNo("+voteNo", ScriptTriggeredCommand_f, "Vote no.", FCVAR_CLIENTDLL);

//-----------------------------------------------------------------------------
// Purpose: scales viewmodel sway pitch/yaw/roll down by (1 - zoomFrac) while
//          aiming down sights when delta_enable_ads_sway is 0.
//-----------------------------------------------------------------------------
static constexpr ptrdiff_t WEAPON_SWAY_PITCH_OFFSET = 12;
static constexpr ptrdiff_t WEAPON_SWAY_YAW_OFFSET = 16;
static constexpr ptrdiff_t WEAPON_SWAY_ROLL_OFFSET = 20;

DECLARE_HOOK(WeaponSwayUpdate,
	"client.dll + 0x4F45A0 : F3 0F 11 54 24 18 4C 8B DC 55 56 57 48 81 EC 40 01 00 00",
	[](auto& hook, uintp pSwayState, uintp pSwaySettings, float flFrameTime, const float* pVelocity,
		const uint32* pAngles, bool bZoomed, float flZoomFrac, bool bOnGround) -> void
{
	hook.Original(pSwayState, pSwaySettings, flFrameTime, pVelocity, pAngles, bZoomed, flZoomFrac, bOnGround);
	R2LookDof_NoteWeaponZoom(pSwayState, bZoomed, flZoomFrac);

	if (!delta_enable_ads_sway.GetBool() && pSwayState && std::isfinite(flZoomFrac) && flZoomFrac > 0.0f)
	{
		const float flScale = 1.0f - std::clamp(flZoomFrac, 0.0f, 1.0f);
		*reinterpret_cast<float*>(pSwayState + WEAPON_SWAY_PITCH_OFFSET) *= flScale;
		*reinterpret_cast<float*>(pSwayState + WEAPON_SWAY_YAW_OFFSET) *= flScale;
		*reinterpret_cast<float*>(pSwayState + WEAPON_SWAY_ROLL_OFFSET) *= flScale;
	}
}, [] { return !IsDedicated(); });
