//=============================================================================//
//
// Purpose: Adjustments to the commands and variables the game ships with.
//          They are applied while a game module registers the command, so
//          every later lookup already sees the adjusted object.
//
//=============================================================================//
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/cvar_engine.h"
#include "security/command_policy.h"
// Flags that keep a command out of the console: the engine refuses to run or
// set development only commands, and hidden ones are left out of listings and
// auto completion.
constexpr int FCVAR_CONSOLE_HIDING_MASK = FCVAR_DEVELOPMENTONLY | FCVAR_HIDDEN;

// Lowest mouse sensitivity the options menu and the console accept; the game
// ships with a minimum of 1.
constexpr float M_SENSITIVITY_MIN = 0.01f;

// 'sv_portal_players' reads as this number whatever it is set to. The shipped
// configuration (cfg/autoexec_delta.cfg) sets it to 12.
constexpr float SV_PORTAL_PLAYERS_FORCED = 18.0f;

// R1Delta's graphics defaults (docs/FEATURES.md REND-04): the values are in
// cfg/autoexec_delta.cfg; these variables ship as cheats (flags 0x4000 in
// materialsystem_dx11.dll, engine.dll and client.dll), which a config could
// not set. r_lod_switch_scale (engine flags 0x10) only needs the hiding flags
// cleared, as every client variable. docs/RENDER_PARITY.md, "mp_colony bushes".
static const char* const s_ConfigSettableCheats[] =
{
	"mat_rimlightnearstrength",
	"mat_rimlightfarstrength",
	"model_fadeRangeFraction",
	"model_defaultFadeDistMin",
	"model_defaultFadeDistScale",
};

// The server's rules for when an NPC Titan raises its Vortex Shield or puts
// down its Particle Wall ship as cheats (flags 0x4000 in server_local.dll), so
// a server could only tune them with sv_cheats on, and they went back to their
// defaults when it was turned off. They steer the server's own AI and nothing
// else: a game mode's scripts (ServerCommand) or a server config may set them.
static const char* const s_ServerSettableCheats[] =
{
	"npc_titan_vortex_use_damage_min",
	"npc_titan_vortex_use_damage_max",
	"npc_titan_vortex_min_time",
	"npc_titan_block_projectile_chance",
	"npc_titan_always_block_projectile_health",
};

// 'cl_cmdrate' ships with a maximum of 100 (engine.dll 0x1615C6); R1Delta
// sets 9999 (cfg/autoexec_delta.cfg, docs/FEATURES.md NET-23), so the client
// sends one command packet per frame.
constexpr float CL_CMDRATE_MAX = 9999.0f;

// 'sv_maxclientframes' ships at 300 (engine.dll 0x180020C30): a client's
// history of sent frames, read by CBaseClient::SendSnapshot to delta from the
// tick the client acknowledged; a missing frame forces another full update.
// A late joiner's full update on a large map can take seconds to deliver
// (data block) and apply, so the window is 30 seconds at 60 updates/s.
static constexpr const char* SV_MAXCLIENTFRAMES_DEFAULT = "1800";

// TFO's net_lowBandwidthConnect overrides sv_minrate with its own data-rate
// convars (engine.dll+0x13CF10); 64000 B/s made Kings Canyon late joins and
// map transitions accumulate bandwidth choke. The tested live settings are:
// 300000 B/s connecting and fully connected, packet compression on, and the
// accumulated send debt capped at 0.1 s instead of 4 s.
struct NetworkDefault_t
{
	const char* pszName;
	const char* pszValue;
};

static constexpr NetworkDefault_t s_NetworkDefaults[] =
{
	{ "net_connectingDataRate", "300000" },
	{ "net_fullyConnectedDataRate", "300000" },
	{ "net_compresspackets", "1" },
	{ "net_maxcleartime", "0.1" },
};

//-----------------------------------------------------------------------------
// Purpose: change callback of 'sv_portal_players'
//-----------------------------------------------------------------------------
static void SvPortalPlayers_Changed(IConVar* pIConVar, const char* /*pOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	static_cast<ConVar*>(pIConVar)->SetNumericValueDirect(SV_PORTAL_PLAYERS_FORCED);
}

//-----------------------------------------------------------------------------
// Purpose: change callback of 'physics_pp_broadphase': the engine's command
//          buffer sets it to 1 when the main loop starts, after registration
//          (no plain cfg names it; likely the encrypted CPU level config), so
//          the serial path is kept here
//-----------------------------------------------------------------------------
static void PhysicsPPBroadphase_Changed(IConVar* pIConVar, const char* /*pOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	ConVar* const pConVar = static_cast<ConVar*>(pIConVar);

	if (pConVar->GetInt() != 0)
		pConVar->SetValue(0);
}

//-----------------------------------------------------------------------------
// Purpose: true for the commands the SDK itself registers, which keep the
//          flags they were declared with
//-----------------------------------------------------------------------------
static bool ConVar_IsOwnedBySDK(const ConCommandBase* const pCommandBase)
{
	return pCommandBase->GetDLLIdentifier() == ConVar_GetDLLIdentifier();
}

//-----------------------------------------------------------------------------
// Purpose: adjusts a command of the game before the cvar system registers it
// Input  : *pCommandBase - command a module passed to RegisterConCommand
//-----------------------------------------------------------------------------
void ConVar_AdjustShipped(ConCommandBase* const pCommandBase)
{
	if (ConVar_IsOwnedBySDK(pCommandBase))
		return;

	const char* const pszName = pCommandBase->GetName();

	if (!pszName)
		return;

	// Development only and hidden commands are usable from the console and
	// configs and show up in 'find' on both client and dedicated server
	// (e.g. fps_max, sv_portal_players, save_enable, fatal_script_errors,
	// sv_stressbots). The split screen commands keep the flag: a remote
	// client's 'ss_disconnect <n>' reads past the client table on a listen
	// host (docs/HARDENING.md row 15).
	if (strcmp(pszName, "ss_connect") != 0 && strcmp(pszName, "ss_disconnect") != 0)
		pCommandBase->RemoveFlags(FCVAR_CONSOLE_HIDING_MASK);

	if (!pCommandBase->IsCommand() && !strcmp(pszName, "m_sensitivity"))
	{
		static_cast<ConVar*>(pCommandBase)->SetMin(M_SENSITIVITY_MIN);
	}

	// Legacy Source net_File transfers are dead in TFO, yet cl_allowupload 1 lets a
	// server force SMB/UNC file opens (IP + NTLM leak). Default upload/download off.
	if (!pCommandBase->IsCommand() &&
		(!strcmp(pszName, "cl_allowupload") || !strcmp(pszName, "sv_allowupload") || !strcmp(pszName, "sv_allowdownload")))
	{
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
		pConVar->SetDefault("0");
		pConVar->SetValue(0);
	}

	if (!pCommandBase->IsCommand() && !strcmp(pszName, "sv_maxclientframes"))
	{
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
		pConVar->SetDefault(SV_MAXCLIENTFRAMES_DEFAULT);
		pConVar->SetValue(SV_MAXCLIENTFRAMES_DEFAULT);
	}

	if (!pCommandBase->IsCommand())
	{
		for (const NetworkDefault_t& entry : s_NetworkDefaults)
		{
			if (!strcmp(pszName, entry.pszName))
			{
				ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
				pConVar->SetDefault(entry.pszValue);
				pConVar->SetValue(entry.pszValue);
				break;
			}
		}
	}

	// vphysics.dll's parallel broadphase (physics_pp_broadphase 1, the shipped
	// default; +0xBA410 hands each simulation island to a worker, +0xBA180)
	// updates the object pairs of objects in different islands from several
	// threads. A pair keeps its slot in both objects' pair lists in two 16-bit
	// indexes it picks by value (+0x9DA40 add, +0x9D950 remove), and each list
	// has its own lock, so two workers can rewrite the same pair's indexes at
	// once; a later remove then stops the game with "vphysics error. cannot
	// find elem on IVP_U_FVector". The serial path runs the same updates on
	// one thread; ConVar_AdjustShippedRegistered keeps it selected.
	if (!pCommandBase->IsCommand() && !strcmp(pszName, "physics_pp_broadphase"))
	{
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
		pConVar->SetDefault("0");
		pConVar->SetValue(0);
	}

	if (!pCommandBase->IsCommand())
	{
		for (const char* const pszCheat : s_ServerSettableCheats)
		{
			if (!strcmp(pszName, pszCheat))
			{
				pCommandBase->RemoveFlags(FCVAR_CHEAT);
				break;
			}
		}
	}

	if (!IsDedicated() && !pCommandBase->IsCommand())
	{
		for (const char* const pszCheat : s_ConfigSettableCheats)
		{
			if (!strcmp(pszName, pszCheat))
			{
				pCommandBase->RemoveFlags(FCVAR_CHEAT);
				break;
			}
		}

		if (!strcmp(pszName, "cl_cmdrate"))
			static_cast<ConVar*>(pCommandBase)->SetMax(CL_CMDRATE_MAX);

		// Addons may replace autoexec_delta.cfg without setting con_enable.
		// Make console access a client default; later user/config values,
		// including an explicit 0, still take precedence.
		if (!strcmp(pszName, "con_enable"))
		{
			ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);
			pConVar->SetDefault("1");
			pConVar->SetValue(1);
		}
	}

	// Commands servers send that must run under the server-command
	// restriction (security/command_policy.h).
	if (SecServerCmd_NeedsServerCanExecute(pszName))
		pCommandBase->AddFlags(FCVAR_SERVER_CAN_EXECUTE);
}

//-----------------------------------------------------------------------------
// Purpose: adjusts a command of the game after the cvar system registered it;
//          a variable that shares its name with an earlier one is linked to
//          that one by now
// Input  : *pCommandBase - command a module passed to RegisterConCommand
//-----------------------------------------------------------------------------
void ConVar_AdjustShippedRegistered(ConCommandBase* const pCommandBase)
{
	SecConVar_OnRegistered(pCommandBase);

	if (ConVar_IsOwnedBySDK(pCommandBase) || pCommandBase->IsCommand())
		return;

	const char* const pszName = pCommandBase->GetName();

	if (pszName && !strcmp(pszName, "sv_portal_players"))
	{
		// The client and the server module both declare this variable; the
		// callback lands on the one they share and is installed once.
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);

		if (!pConVar->HasChangeCallback(&SvPortalPlayers_Changed, nullptr))
		{
			pConVar->InstallChangeCallback(&SvPortalPlayers_Changed, nullptr, false);
		}
	}

	if (pszName && !strcmp(pszName, "physics_pp_broadphase"))
	{
		ConVar* const pConVar = static_cast<ConVar*>(pCommandBase);

		if (!pConVar->HasChangeCallback(&PhysicsPPBroadphase_Changed, nullptr))
			pConVar->InstallChangeCallback(&PhysicsPPBroadphase_Changed, nullptr, false);
	}
}
