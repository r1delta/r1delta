//=============================================================================//
//
// Purpose: Script functions of the client's UI VM.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "game/client/cdll_client_int.h"
#include "game/client/vscript_ui.h"
#include "game/client/delta_version.h"
#include "game/client/loadingprogress.h"
#include "vscript/vscript.h"
#include "localize/localize.h"
#include "discordsdk/discord.h"

#include <ctime>

// Archived player-profile convars matching R1's training state persistence
// (removed in TFO client.dll). Both UI and CLIENT script natives read/write
// these convars so both VMs stay in sync and persist via savePlayerConfig.
static ConVar training_hasEverBeenStarted("training_hasEverBeenStarted", "0",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Whether the local player has ever started training.");
static ConVar training_hasEverFinished("training_hasEverFinished", "0",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Whether the local player has ever finished training.");
static ConVar training_resumeChoice("training_resumeChoice", "-1",
	FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Training module resume choice for the local player (-1 = start from beginning).");

bool Training_GetHasEverBeenStarted()
{
	return training_hasEverBeenStarted.GetBool();
}

void Training_SetHasEverBeenStarted()
{
	if (!training_hasEverBeenStarted.GetBool())
	{
		training_hasEverBeenStarted.SetValue(1);
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "savePlayerConfig\n");
	}
}

bool Training_GetHasEverFinished()
{
	return training_hasEverFinished.GetBool();
}

void Training_SetHasEverFinished()
{
	if (!training_hasEverFinished.GetBool())
	{
		training_hasEverFinished.SetValue(1);
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "savePlayerConfig\n");
	}
}

int Training_GetResumeChoice()
{
	return training_resumeChoice.GetInt();
}

void Training_SetResumeChoice(const int nResumeChoice)
{
	if (training_resumeChoice.GetInt() != nResumeChoice)
	{
		training_resumeChoice.SetValue(nResumeChoice);
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "savePlayerConfig\n");
	}
}

ON_DLL_LOAD_CLIENT("client.dll", VScriptUIBindings, [](CModule&)
{
	g_pScriptClientCommandConnectedCheck = Module_CheckedRVA(g_ClientDll, 0x35B89B, "75 11 48 8D 0D ?? ?? ?? ?? 48 83 C4 20 5B E9");
	LogVarAdr("g_pScriptClientCommandConnectedCheck", g_pScriptClientCommandConnectedCheck);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VScriptUIPatches, VScriptUIBindings, [](CModule&)
{
	// The UI script function 'ClientCommand' raises "Can't send client
	// command; not connected to a server" while disconnected. The game's
	// menu scripts send client commands from the main menu, so the 'jnz'
	// that skips the error when connected becomes a 'jmp'.
	g_pScriptClientCommandConnectedCheck.Patch({ 0xEB }); // jnz short -> jmp short
});

//-----------------------------------------------------------------------------
// Purpose: R1Delta's connection compatibility version
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetR1DVersion(HSQUIRRELVM v)
{
	sq_pushstring_lit(v, R1D_VERSION);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: R1Delta's human-readable release label
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetR1DDisplayVersion(HSQUIRRELVM v)
{
	sq_pushstring_lit(v, R1D_DISPLAY_VERSION);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: oldest server version the server browser lists
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetMinimumR1DVersion(HSQUIRRELVM v)
{
	sq_pushstring_lit(v, R1D_MINIMUM_VERSION);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: last loading status text of the engine
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetLoadingStatusText(HSQUIRRELVM v)
{
	sq_pushstring(v, LoadingProgress_GetStatusText(), -1);
	return 1;
}

// R1Delta's Discord server.
static const wchar_t DISCORD_INVITE_URL[] = L"https://discord.gg/tUVWPp4Hv3";

//-----------------------------------------------------------------------------
// Purpose: main menu presence, or "Loading <level>" while a level loads
// Input  : levelName - level being loaded, or null for the main menu
//-----------------------------------------------------------------------------
static SQInteger UIScript_SendDiscordUI(HSQUIRRELVM v)
{
	if (!Discord_IsRunning())
		return 0;

	const SQChar* pszLevelName = nullptr;

	if (sq_gettype(v, 2) == OT_STRING)
		sq_getstring(v, 2, &pszLevelName);

	DiscordActivity activity;
	memset(&activity, 0, sizeof(activity));
	Discord_SetField(activity.name, DISCORD_ACTIVITY_NAME);
	activity.type = DiscordActivityType_Playing;
	activity.supported_platforms = DiscordActivitySupportedPlatformFlags_Desktop;
	activity.party.size.current_size = 1;
	activity.party.size.max_size = 1;
	activity.timestamps.start = static_cast<DiscordTimestamp>(time(nullptr));

	if (pszLevelName)
	{
		Msg(eDLL_T::UI, "Discord: SendDiscordUI: Level name: %s\n", pszLevelName);

		std::string svLevelText;
		Localize_FindUTF8(pszLevelName, svLevelText);

		Discord_SetField(activity.state, "Loading");
		Discord_SetField(activity.details, ("Loading " + svLevelText + "...").c_str());
		Discord_SetField(activity.assets.large_image, pszLevelName);
		Discord_SetField(activity.assets.large_text, svLevelText.c_str());
		Discord_SetField(activity.assets.small_image, DISCORD_LOGO_IMAGE);
		Discord_SetField(activity.assets.small_text, DISCORD_ACTIVITY_NAME);
	}
	else
	{
		Discord_SetField(activity.state, "Main Menu");
		Discord_SetField(activity.details, "Playing Titanfall");
		Discord_SetField(activity.assets.large_image, DISCORD_LOGO_IMAGE);
		Discord_SetField(activity.assets.large_text, DISCORD_ACTIVITY_NAME);
		Discord_SetField(activity.party.id, DISCORD_ACTIVITY_NAME);
		activity.party.privacy = DiscordActivityPartyPrivacy_Private;
	}

	Discord_UpdateActivity(activity);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: opens R1Delta's Discord server in the default browser
//-----------------------------------------------------------------------------
static SQInteger UIScript_OpenDiscordURL(HSQUIRRELVM v)
{
	wchar_t wszCommandLine[256];
	swprintf_s(wszCommandLine, L"explorer.exe %s", DISCORD_INVITE_URL);

	STARTUPINFOW startupInfo = {};
	startupInfo.cb = sizeof(startupInfo);
	PROCESS_INFORMATION processInfo = {};

	if (!CreateProcessW(nullptr, wszCommandLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startupInfo, &processInfo))
		return sq_throwerror(v, "Failed to open URL");

	CloseHandle(processInfo.hProcess);
	CloseHandle(processInfo.hThread);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: training progress queries and mutators for the UI VM
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetTrainingHasEverBeenStartedUI(HSQUIRRELVM v)
{
	sq_pushbool(v, Training_GetHasEverBeenStarted() ? SQTrue : SQFalse);
	return 1;
}

static SQInteger UIScript_SetTrainingHasEverBeenStarted(HSQUIRRELVM /*v*/)
{
	Training_SetHasEverBeenStarted();
	return 0;
}

static SQInteger UIScript_GetTrainingHasEverFinished(HSQUIRRELVM v)
{
	sq_pushbool(v, Training_GetHasEverFinished() ? SQTrue : SQFalse);
	return 1;
}

static SQInteger UIScript_SetTrainingHasEverFinished(HSQUIRRELVM /*v*/)
{
	Training_SetHasEverFinished();
	return 0;
}

static SQInteger UIScript_GetPlayerTrainingResumeChoiceUI(HSQUIRRELVM v)
{
	sq_pushinteger(v, Training_GetResumeChoice());
	return 1;
}

static SQInteger UIScript_SetPlayerTrainingResumeChoice(HSQUIRRELVM v)
{
	SQInteger nResumeChoice = -1;

	if (SQ_FAILED(sq_getinteger(v, 2, &nResumeChoice)))
		return sq_throwerror(v, "resumeChoice must be an integer");

	Training_SetResumeChoice(static_cast<int>(nResumeChoice));
	return 0;
}

static void LoadingProgress_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetLoadingStatusText, "Get the loading progres status text from engine vgui.", "string", "", "..ss", 0);
}

static void TrainingScript_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetTrainingHasEverBeenStartedUI, "Returns true if the convar has been set.", "bool", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, SetTrainingHasEverBeenStarted, "Sets the convar true.", "void", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetTrainingHasEverFinished, "Returns true if the convar has been set.", "bool", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, SetTrainingHasEverFinished, "Sets the convar true.", "void", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetPlayerTrainingResumeChoiceUI, "Get the player's 'training_resumeChoice' convar setting.", "int", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, SetPlayerTrainingResumeChoice, "Set the local player's 'training_resumeChoice' convar setting.", "void", "int resumeChoice", ".i", 2);
}

// The UI VM cannot access client entities. Keep the connection ID alongside
// the slot so a menu left open across a reconnect cannot target a new player.
static SQInteger UIScript_GetVoteKickTargets(HSQUIRRELVM v)
{
	sq_newarray(v, 0);
	IVEngineClient* const pEngineClient = *g_ppEngineClient;
	if (!pEngineClient || !pEngineClient->IsConnected())
		return 1;

	const int local = pEngineClient->GetLocalClientPlayer();
	const int maxClients = pEngineClient->GetMaxClients();
	for (int index = 1; index <= maxClients; ++index)
	{
		player_info_t info;
		if (index == local || !pEngineClient->GetPlayerInfo(index, &info) || info.fakeplayer || info.isreplay)
			continue;
		info.szName[MAX_PLAYER_NAME_LENGTH - 1] = '\0';
		sq_newtable(v);
		sq_pushstring_lit(v, "name");
		sq_pushstring(v, info.szName, -1);
		sq_newslot(v, -3, false);
		sq_pushstring_lit(v, "index");
		sq_pushinteger(v, index);
		sq_newslot(v, -3, false);
		sq_pushstring_lit(v, "userId");
		sq_pushinteger(v, info.userID);
		sq_newslot(v, -3, false);
		sq_arrayappend(v, -2);
	}
	return 1;
}

static void ScriptUI_RegisterFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetVoteKickTargets, "Other human players on the current server", "array", "()", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetR1DVersion, "Get R1Delta version", "string", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetR1DDisplayVersion, "Get the human-readable R1Delta release label", "string", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetMinimumR1DVersion, "Get r1d minimum server for filtering", "string", "", ".", 1);
}

static void DiscordScript_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, SendDiscordUI, "Send discord UI", "void", "string levelName", ".", 2);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, OpenDiscordURL, "Open a discord URL", "void", "", ".", 1);
}

ON_DLL_LOAD_CLIENT("client.dll", VDiscordUIScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &DiscordScript_RegisterUIFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VLoadingProgressScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &LoadingProgress_RegisterUIFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VTrainingUIScriptPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &TrainingScript_RegisterUIFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VScriptUIFunctionsPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &ScriptUI_RegisterFunctions);
});
