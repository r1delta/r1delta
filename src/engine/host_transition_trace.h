//=============================================================================//
//
// Purpose: Logs who makes the host leave or change a game: each disconnect,
//          new game, game shutdown, level change and queued level or
//          connection command prints its event and the caller's stack to the
//          console, so an unexpected reload or disconnect names the code that
//          asked for it.
//
//          Also holds the lightweight map load, shutdown and client join/leave
//          profiler (delta_load_profile): phase timings and process memory
//          counters at each milestone.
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

//-----------------------------------------------------------------------------
// Load / transition profiler (delta_load_profile 1)
//-----------------------------------------------------------------------------
bool HostTransition_ProfileEnabled();

// Records a named milestone with the time since the previous milestone, the
// time since the map started and the process private/working set.
void HostTransition_ProfileMark(const char* pszPhase);

// Records a named milestone with an explicit measured duration in seconds
// (per-call hook timings). pszDetail may be null.
void HostTransition_ProfileMarkMs(const char* pszPhase, double flMilliseconds, const char* pszDetail);

// Starts a new map-load bracket; logs map start and, for a lobby map after a
// game map, the return-to-lobby transition.
void HostTransition_ProfileMapStart(const char* pszMapName);

// Ends the current map-load bracket. Returns false without logging when no
// map bracket is open.
bool HostTransition_ProfileMapEnd(const char* pszMapName, const char* pszReason);

// Logs the process memory before and after the host's native game shutdown.
void HostTransition_ProfileShutdownBegin();
void HostTransition_ProfileShutdownEnd();

// Host frame callback: reports the deferred shutdown end and the first client
// reaching SIGNONSTATE_FULL on a server.
void HostTransition_ProfileFrame(double flRealTime);

// Feeds engine log lines (E_NMLOG_* level load milestones) into the profiler.
void HostTransition_ProfileLogLine(const char* pszLine);

#endif // HOST_TRANSITION_TRACE_H
