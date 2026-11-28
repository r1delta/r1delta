//=============================================================================//
//
// Purpose: Logs who makes the host leave or change a game (disconnect, new
//          game, game shutdown) with the caller's stack.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/callstack_text.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host_transition_trace.h"

static ConVar delta_transition_trace("delta_transition_trace", "0", FCVAR_RELEASE,
	"Log host/room transitions and queued transition commands with caller stacks.");

// Commands that end, reload or replace the running game, and the ones that
// queue more commands (a config or the launch line's '+map'). A queued one is
// logged with the stack of whoever queued it: by the time the buffer runs it
// the requester is gone from the stack.
static const char* const s_TransitionCommands[] =
{
	"changelevel", "map", "reload", "restart", "disconnect", "retry", "connect", "playlist", "stuffcmds", "exec",
};

//-----------------------------------------------------------------------------
// Purpose: true when any ';' or newline separated statement in pText starts
//          with a transition command
//-----------------------------------------------------------------------------
static bool HostTransition_IsTransitionCommand(const char* pText)
{
	while (*pText)
	{
		while (*pText == ' ' || *pText == '\t' || *pText == ';' || *pText == '\n' || *pText == '\r')
			pText++;

		for (const char* const pszCommand : s_TransitionCommands)
		{
			const size_t nLength = strlen(pszCommand);
			if (_strnicmp(pText, pszCommand, nLength) != 0)
				continue;

			const char chAfter = pText[nLength];
			if (chAfter == '\0' || chAfter == ' ' || chAfter == '\t' || chAfter == ';' || chAfter == '\n' || chAfter == '\r')
				return true;
		}

		while (*pText && *pText != ';' && *pText != '\n')
			pText++;
	}

	return false;
}

// The console command this thread is running, innermost first; null outside
// command execution. A command callback that tail-calls into the engine has no
// frame of its own on the stack, so the command names it instead.
static thread_local const CCommand* s_pExecutingCommand = nullptr;

void HostTransition_LogCaller(const eDLL_T context, const char* const pszEvent)
{
	if (!delta_transition_trace.GetBool())
		return;

	// One skipped frame leaves out this function; the first line is the hook.
	const string svStack = CallStack_Text(1);
	const char* const pszCommand = s_pExecutingCommand ? s_pExecutingCommand->GetCommandString() : "(none)";
	Msg(context, "[transition] %s, while running command \"%.256s\", called from:\n%s", pszEvent, pszCommand, svStack.c_str());
}

CHostTransitionCommandScope::CHostTransitionCommandScope(const CCommand& command)
	: m_pPreviousCommand(s_pExecutingCommand)
{
	s_pExecutingCommand = &command;
}

CHostTransitionCommandScope::~CHostTransitionCommandScope()
{
	s_pExecutingCommand = m_pPreviousCommand;
}

//-----------------------------------------------------------------------------
// Purpose: logs the disconnect and its caller
//-----------------------------------------------------------------------------
void HostTransition_LogDisconnect(bool bShowMainMenu, const char* pszReason)
{
	if (!delta_transition_trace.GetBool())
		return;

	char szEvent[320];
	snprintf(szEvent, sizeof(szEvent), "Host_Disconnect(showMainMenu=%d, reason=\"%s\")",
		bShowMainMenu ? 1 : 0, pszReason ? pszReason : "");
	HostTransition_LogCaller(eDLL_T::ENGINE, szEvent);
}

//-----------------------------------------------------------------------------
// Purpose: logs who queues a transition command
//-----------------------------------------------------------------------------
void HostTransition_LogQueuedCommand(const char* pText)
{
	if (!delta_transition_trace.GetBool())
		return;

	if (pText && HostTransition_IsTransitionCommand(pText))
	{
		char szEvent[320];
		snprintf(szEvent, sizeof(szEvent), "Cbuf_AddText(\"%.256s\")", pText);
		HostTransition_LogCaller(eDLL_T::ENGINE, szEvent);
	}
}

//-----------------------------------------------------------------------------
// Purpose: logs the level change and its caller
//-----------------------------------------------------------------------------
void HostTransition_LogChangelevel(const CCommand& args)
{
	if (!delta_transition_trace.GetBool())
		return;

	char szEvent[320];
	snprintf(szEvent, sizeof(szEvent), "changelevel \"%.256s\"", args.ArgS());
	HostTransition_LogCaller(eDLL_T::ENGINE, szEvent);
}

