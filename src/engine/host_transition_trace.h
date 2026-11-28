//=============================================================================//
//
// Purpose: Logs who makes the host leave or change a game: each disconnect,
//          new game, game shutdown, level change and queued level or
//          connection command prints its event and the caller's stack to the
//          console, so an unexpected reload or disconnect names the code that
//          asked for it.
//
//=============================================================================//
#ifndef HOST_TRANSITION_TRACE_H
#define HOST_TRANSITION_TRACE_H

#include "tier0/dbg.h"

class CCommand;

// Prints "[transition] <event>" and the stack of the function calling this.
void HostTransition_LogCaller(const eDLL_T context, const char* const pszEvent);

// Records the innermost command while its native callback is running.
class CHostTransitionCommandScope
{
public:
	explicit CHostTransitionCommandScope(const CCommand& command);
	~CHostTransitionCommandScope();
	CHostTransitionCommandScope(const CHostTransitionCommandScope&) = delete;
	CHostTransitionCommandScope& operator=(const CHostTransitionCommandScope&) = delete;

private:
	const CCommand* m_pPreviousCommand;
};

void HostTransition_LogQueuedCommand(const char* pText);
void HostTransition_LogDisconnect(bool bShowMainMenu, const char* pszReason);
void HostTransition_LogChangelevel(const CCommand& args);

#endif // HOST_TRANSITION_TRACE_H
