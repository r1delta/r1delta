//=============================================================================//
//
// Purpose: 'say' and 'say_team' console commands.
//
// -----------------------------------------------------------------------------
// The 2015 engine's 'say' / 'say_team' are what the default config binds to
// T and Y (cfg/config_default_pc.cfg, kb_act.lst): pressed on a key they open
// the chat box for all or team chat. TFO's client has neither command and no
// way into those chat modes (TFO's own chat input was the Coherent UI chat,
// which the SDK does not render): only the 'always on' mode exists. So:
//  - without text the commands open the VGUI chat panel's input line in the
//    'always on' way (CBaseHudChat::StartMessageModeAlwaysOn, chatcommands.h)
//    and then do what the 2015 client's StartMessageMode (R1 client.dll
//    +0x17D650, reached from ClientModeShared::KeyInput for keys bound to
//    'say' / 'say_team') does beyond that: switch to the say or say_team
//    mode, so that Enter sends with the right team flag and closes the line
//    again (the input line's key handler client.dll+0x1E1FC0 calls Send and
//    then StopMessageMode, which closes every mode but 'always on'), take the
//    mouse input away from the panel (only the 'always on' mode keeps it) and
//    request the keyboard focus for the input line, without which typed keys
//    never reach its text entry;
//  - with text they send it the way the chat box does: CBaseHudChat::Send
//    (client.dll+0x1E2DF0) trims the line and calls IVEngineClient slot 193
//    (engine.dll+0x6CC70) with the text and the team flag, which sends
//    'clc_ClientSayText' (text up to 127 characters) to the server, where
//    CServerGameDLL::OnReceivedSayTextMessage handles it.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/cvar.h"
#include "localize/localize.h"
#include "game/client/hud_basechat.h"
#include "game/client/localchatwriter.h"
#include "game/client/cdll_client_int.h"
#include "cdll_int.h"
#include "vgui_controls/Label.h"



//-----------------------------------------------------------------------------
// Purpose: the chat line of a 'say' command: its arguments without
//          surrounding whitespace and without one pair of enclosing quotes
//-----------------------------------------------------------------------------
static string Chat_GetCommandText(const CCommand& args)
{
	string svText = args.ArgS();

	const size_t nFirst = svText.find_first_not_of(" \t\r\n\v\f");

	if (nFirst == string::npos)
		return {};

	svText = svText.substr(nFirst, svText.find_last_not_of(" \t\r\n\v\f") - nFirst + 1);

	if (svText.size() >= 2 && svText.front() == '"' && svText.back() == '"')
		svText = svText.substr(1, svText.size() - 2);

	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: opens the input line of the chat panel that has message modes
//
// Every HUD and menu creates a chat panel; those in the 'always on' mode
// show their input line all the time. The in-game HUD's panel is the one
// that starts closed.
//-----------------------------------------------------------------------------
static void Chat_StartMessageMode(const int nMode)
{
	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
	{
		if (pHud->MessageMode() == MESSAGE_MODE_ALWAYS_ON)
			continue;

		if (pHud->MessageMode() != MESSAGE_MODE_NONE)
			return; // Already open.

		pHud->StartMessageModeAlwaysOn();
		pHud->MessageMode() = nMode;

		if (nMode == MESSAGE_MODE_SAY_TEAM)
		{
			if (const wchar_t* const pwszPrompt = Localize_Find("#CHAT_SAY_TEAM"))
				pHud->InputLine()->GetPrompt()->SetText(pwszPrompt, true);
		}

		// Match the native base entries, not a derived panel override.
		reinterpret_cast<vgui::Panel*>(pHud)->vgui::Panel::SetMouseInputEnabled(false);
		reinterpret_cast<vgui::Panel*>(pHud->InputLine())->vgui::Panel::RequestFocus(0);

		return;
	}
}

//-----------------------------------------------------------------------------
// Purpose: opens the chat box, or sends a chat line to the server the client
//          is connected to
//-----------------------------------------------------------------------------
static void Chat_Say(const CCommand& args, const bool bTeam)
{
	IVEngineClient* const pEngineClient = g_ppEngineClient ? *g_ppEngineClient : nullptr;

	if (!pEngineClient || !g_ppChatHudListHead)
	{
		Warning(eDLL_T::CLIENT, "%s: no game client in this process\n", args.Arg(0));
		return;
	}

	const string svText = Chat_GetCommandText(args);

	if (svText.empty())
	{
		Chat_StartMessageMode(bTeam ? MESSAGE_MODE_SAY_TEAM : MESSAGE_MODE_SAY);
		return;
	}

	pEngineClient->ClientSayText(svText.c_str(), bTeam);
}

static void Chat_Say_f(const CCommand& args)
{
	Chat_Say(args, false);
}

static void Chat_SayTeam_f(const CCommand& args)
{
	Chat_Say(args, true);
}

static ConCommand say("say", Chat_Say_f, "Display player message", FCVAR_CLIENTDLL);
static ConCommand say_team("say_team", Chat_SayTeam_f, "Display player message to team", FCVAR_CLIENTDLL);

