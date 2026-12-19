//=============================================================================//
//
// Purpose: Logs who makes the host leave or change a game (disconnect, new
//          game, game shutdown) with the caller's stack.
//
//          Also the lightweight load/transition profiler (delta_load_profile):
//          it records phase timings and process private/working set at map
//          start, VPK prefetch, world/entity/collision/lightmap load, native
//          shutdown before/after, the first full client signon and the return
//          to the lobby. Every call is a no-op while the convar is off.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/callstack_text.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host_transition_trace.h"
#include "engine/server/sv_server.h"
#include "engine/baseclient.h"
#include "common/protocol.h"
#include <psapi.h>
#include <chrono>
#include <cstring>
#include <mutex>

#pragma comment(lib, "psapi.lib")

static ConVar delta_transition_trace("delta_transition_trace", "0", FCVAR_RELEASE,
	"Log host/room transitions and queued transition commands with caller stacks.");

static ConVar delta_load_profile("delta_load_profile", "0", FCVAR_RELEASE,
	"Log map-load, shutdown and join/leave phase timings and process private/working set memory.");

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
	// host_state.cpp reports the map shutdown here while delta_transition_trace
	// may be off; the profiler is independent of that trace.
	if (pszEvent && strcmp(pszEvent, "CHostState::State_GameShutdown") == 0)
		HostTransition_ProfileShutdownBegin();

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

//#############################################################################
// Load / transition profiler
//#############################################################################

namespace
{
	using ProfileClock = std::chrono::steady_clock;

	struct ProfileMemory_t
	{
		uint64 nPrivateBytes = 0;
		uint64 nWorkingSetBytes = 0;
		uint64 nPeakWorkingSetBytes = 0;
		bool bValid = false;
	};

	std::mutex s_ProfileMutex;

	ProfileClock::time_point s_tProfilerStart;
	bool s_bProfilerStarted = false;

	ProfileClock::time_point s_tMapStart;
	ProfileClock::time_point s_tLastMark;
	ProfileClock::time_point s_tShutdownStart;
	ProfileClock::time_point s_tLobbyTransitionStart;
	bool s_bMapActive = false;
	bool s_bShutdownPending = false;
	bool s_bShutdownEndPending = false;
	bool s_bShutdownSeen = false;
	bool s_bLobbyTransition = false;
	bool s_bLoggedFirstServerFull = false;
	char s_szMapName[128] = {};
	char s_szPreviousMapName[128] = {};
	ProfileMemory_t s_MapStartMemory;
	ProfileMemory_t s_ShutdownBeginMemory;

	bool Profile_Enabled()
	{
		return delta_load_profile.GetBool();
	}

	bool Profile_ReadMemory(ProfileMemory_t& memory)
	{
		PROCESS_MEMORY_COUNTERS_EX counters = {};
		counters.cb = sizeof(counters);

		if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
			return false;

		memory.nPrivateBytes = counters.PrivateUsage;
		memory.nWorkingSetBytes = counters.WorkingSetSize;
		memory.nPeakWorkingSetBytes = counters.PeakWorkingSetSize;
		memory.bValid = true;
		return true;
	}

	// A map name without a directory or extension, as written to the profile.
	void Profile_ShortMapName(const char* pszMapName, char* pszOut, const size_t nOutSize)
	{
		if (!pszOut || !nOutSize)
			return;

		if (!pszMapName)
		{
			pszOut[0] = '\0';
			return;
		}

		const char* pszBase = pszMapName;
		for (const char* p = pszMapName; *p; ++p)
		{
			if (*p == '/' || *p == '\\')
				pszBase = p + 1;
		}

		size_t nLength = strlen(pszBase);
		if (nLength > 4 && _stricmp(pszBase + nLength - 4, ".bsp") == 0)
			nLength -= 4;
		if (nLength >= nOutSize)
			nLength = nOutSize - 1;

		memcpy(pszOut, pszBase, nLength);
		pszOut[nLength] = '\0';
	}

	bool Profile_IsLobbyMap(const char* pszMapName)
	{
		return pszMapName && (_stricmp(pszMapName, "mp_lobby") == 0 || _stricmp(pszMapName, "mp_lobby_02") == 0);
	}

	const char* Profile_MemoryText(const ProfileMemory_t& memory, char* pszBuffer, const size_t nSize)
	{
		if (!memory.bValid)
		{
			snprintf(pszBuffer, nSize, "private=(unavailable)");
			return pszBuffer;
		}

		constexpr double PROFILE_BYTES_PER_MB = 1024.0 * 1024.0;
		snprintf(pszBuffer, nSize, "private=%.1fMB ws=%.1fMB peak=%.1fMB",
			static_cast<double>(memory.nPrivateBytes) / PROFILE_BYTES_PER_MB,
			static_cast<double>(memory.nWorkingSetBytes) / PROFILE_BYTES_PER_MB,
			static_cast<double>(memory.nPeakWorkingSetBytes) / PROFILE_BYTES_PER_MB);
		return pszBuffer;
	}

	const char* Profile_MemoryDeltaText(const ProfileMemory_t& before, const ProfileMemory_t& after, char* pszBuffer, const size_t nSize)
	{
		if (!before.bValid || !after.bValid)
		{
			snprintf(pszBuffer, nSize, "delta=(unavailable)");
			return pszBuffer;
		}

		constexpr double PROFILE_BYTES_PER_MB = 1024.0 * 1024.0;
		snprintf(pszBuffer, nSize, "delta private=%+.1fMB ws=%+.1fMB",
			static_cast<double>(static_cast<int64>(after.nPrivateBytes) - static_cast<int64>(before.nPrivateBytes)) / PROFILE_BYTES_PER_MB,
			static_cast<double>(static_cast<int64>(after.nWorkingSetBytes) - static_cast<int64>(before.nWorkingSetBytes)) / PROFILE_BYTES_PER_MB);
		return pszBuffer;
	}
}

bool HostTransition_ProfileEnabled()
{
	return Profile_Enabled();
}

void HostTransition_ProfileMark(const char* pszPhase)
{
	if (!Profile_Enabled() || !pszPhase)
		return;

	const ProfileClock::time_point now = ProfileClock::now();
	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	double flSinceLast = 0.0;
	double flSinceMap = 0.0;
	double flTotal = 0.0;
	char szMap[128];

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (!s_bProfilerStarted)
		{
			s_bProfilerStarted = true;
			s_tProfilerStart = now;
		}
		if (s_bMapActive)
		{
			flSinceLast = std::chrono::duration<double>(now - s_tLastMark).count();
			flSinceMap = std::chrono::duration<double>(now - s_tMapStart).count();
			s_tLastMark = now;
		}
		flTotal = std::chrono::duration<double>(now - s_tProfilerStart).count();
		snprintf(szMap, sizeof(szMap), "%s", s_szMapName[0] ? s_szMapName : "(none)");
	}

	char szMemory[160];
	Msg(eDLL_T::ENGINE, "[profile] %s: +%.1f ms (map '%s' %.2f s, total %.2f s) %s\n",
		pszPhase, flSinceLast * 1000.0, szMap, flSinceMap, flTotal,
		Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
}

void HostTransition_ProfileMarkMs(const char* pszPhase, double flMilliseconds, const char* pszDetail)
{
	if (!Profile_Enabled() || !pszPhase)
		return;

	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	double flSinceMap = 0.0;
	char szMap[128];

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (s_bMapActive)
			flSinceMap = std::chrono::duration<double>(ProfileClock::now() - s_tMapStart).count();
		snprintf(szMap, sizeof(szMap), "%s", s_szMapName[0] ? s_szMapName : "(none)");
	}

	char szMemory[160];
	Msg(eDLL_T::ENGINE, "[profile] %s: %.2f ms (map '%s' %.2f s) %s%s%s\n",
		pszPhase, flMilliseconds, szMap, flSinceMap,
		pszDetail ? pszDetail : "", (pszDetail && pszDetail[0]) ? " " : "",
		Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
}

void HostTransition_ProfileMapStart(const char* pszMapName)
{
	if (!Profile_Enabled())
		return;

	char szMap[128];
	Profile_ShortMapName(pszMapName, szMap, sizeof(szMap));

	const ProfileClock::time_point now = ProfileClock::now();
	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	char szPrev[128] = {};
	bool bLobbyTransition = false;
	bool bShutdownSeen = false;
	ProfileClock::time_point tShutdownStart;

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (!s_bProfilerStarted)
		{
			s_bProfilerStarted = true;
			s_tProfilerStart = now;
		}
		snprintf(szPrev, sizeof(szPrev), "%s", s_szPreviousMapName);
		bLobbyTransition = Profile_IsLobbyMap(szMap) && szPrev[0] && !Profile_IsLobbyMap(szPrev);
		bShutdownSeen = s_bShutdownSeen;
		tShutdownStart = s_tShutdownStart;

		s_bMapActive = true;
		s_tMapStart = now;
		s_tLastMark = now;
		s_MapStartMemory = memory;
		s_bShutdownSeen = false;
		s_bLobbyTransition = bLobbyTransition;
		s_bLoggedFirstServerFull = false;
		if (bLobbyTransition)
			s_tLobbyTransitionStart = bShutdownSeen ? tShutdownStart : now;

		snprintf(s_szMapName, sizeof(s_szMapName), "%s", szMap);
		snprintf(s_szPreviousMapName, sizeof(s_szPreviousMapName), "%s", szMap);
	}

	char szMemory[160];
	if (bLobbyTransition)
	{
		Msg(eDLL_T::ENGINE, "[profile] map-start '%s' (return-to-lobby from '%s') %s\n",
			szMap, szPrev, Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
	}
	else
	{
		Msg(eDLL_T::ENGINE, "[profile] map-start '%s' %s\n",
			szMap, Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
	}
}

bool HostTransition_ProfileMapEnd(const char* pszMapName, const char* pszReason)
{
	if (!Profile_Enabled())
		return false;

	const ProfileClock::time_point now = ProfileClock::now();
	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	char szMap[128];
	Profile_ShortMapName(pszMapName, szMap, sizeof(szMap));

	double flLoad = 0.0;
	double flLobby = 0.0;
	bool bLobby = false;
	ProfileMemory_t startMemory;

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (!s_bMapActive)
			return false;

		bLobby = s_bLobbyTransition;
		startMemory = s_MapStartMemory;
		flLoad = std::chrono::duration<double>(now - s_tMapStart).count();
		if (bLobby)
			flLobby = std::chrono::duration<double>(now - s_tLobbyTransitionStart).count();
		if (!szMap[0])
			snprintf(szMap, sizeof(szMap), "%s", s_szMapName);
		s_bMapActive = false;
	}

	char szMemory[160];
	char szDelta[128];
	if (bLobby)
	{
		Msg(eDLL_T::ENGINE, "[profile] map-end '%s' (%s): load %.2f s, return-to-lobby %.2f s %s %s\n",
			szMap, pszReason ? pszReason : "", flLoad, flLobby,
			Profile_MemoryText(memory, szMemory, sizeof(szMemory)),
			Profile_MemoryDeltaText(startMemory, memory, szDelta, sizeof(szDelta)));
	}
	else
	{
		Msg(eDLL_T::ENGINE, "[profile] map-end '%s' (%s): load %.2f s %s %s\n",
			szMap, pszReason ? pszReason : "", flLoad,
			Profile_MemoryText(memory, szMemory, sizeof(szMemory)),
			Profile_MemoryDeltaText(startMemory, memory, szDelta, sizeof(szDelta)));
	}
	return true;
}

void HostTransition_ProfileShutdownBegin()
{
	if (!Profile_Enabled())
		return;

	const ProfileClock::time_point now = ProfileClock::now();
	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		s_tShutdownStart = now;
		s_bShutdownPending = true;
		s_bShutdownEndPending = true;
		s_bShutdownSeen = true;
		s_ShutdownBeginMemory = memory;
	}

	char szMemory[160];
	Msg(eDLL_T::ENGINE, "[profile] native-shutdown-begin %s\n",
		Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
}

void HostTransition_ProfileShutdownEnd()
{
	if (!Profile_Enabled())
		return;

	const ProfileClock::time_point now = ProfileClock::now();
	ProfileMemory_t memory;
	Profile_ReadMemory(memory);

	double flDuration = 0.0;
	bool bWasPending = false;
	ProfileMemory_t beginMemory;

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (s_bShutdownPending)
		{
			bWasPending = true;
			beginMemory = s_ShutdownBeginMemory;
			flDuration = std::chrono::duration<double>(now - s_tShutdownStart).count();
		}
		s_bShutdownPending = false;
		s_bShutdownEndPending = false;
	}

	char szMemory[160];
	char szDelta[128];
	if (bWasPending)
	{
		Msg(eDLL_T::ENGINE, "[profile] native-shutdown-end: %.2f s %s %s\n", flDuration,
			Profile_MemoryText(memory, szMemory, sizeof(szMemory)),
			Profile_MemoryDeltaText(beginMemory, memory, szDelta, sizeof(szDelta)));
	}
	else
	{
		Msg(eDLL_T::ENGINE, "[profile] native-shutdown-end %s\n",
			Profile_MemoryText(memory, szMemory, sizeof(szMemory)));
	}
}

void HostTransition_ProfileFrame(double /*flRealTime*/)
{
	if (!Profile_Enabled())
		return;

	bool bShutdownEnd = false;
	bool bLogServerFull = false;
	int nServerSlot = -1;

	{
		std::lock_guard<std::mutex> lock(s_ProfileMutex);
		if (s_bShutdownEndPending)
		{
			// ShutdownEnd clears the flag itself; do it here to avoid a lock.
			s_bShutdownEndPending = false;
			bShutdownEnd = true;
		}
		if (!s_bLoggedFirstServerFull && g_pServer && g_pSvClientSlots)
		{
			const int nClients = SV_GetClientCount();
			for (int i = 0; i < nClients; ++i)
			{
				IClient* const pClient = SV_GetClient(i);
				if (!pClient)
					continue;
				CBaseClient* const pBase = CBaseClient::FromIClient(pClient);
				if (pBase && pBase->GetSignonState() == SIGNONSTATE::SIGNONSTATE_FULL)
				{
					bLogServerFull = true;
					nServerSlot = i;
					s_bLoggedFirstServerFull = true;
					break;
				}
			}
		}
	}

	if (bShutdownEnd)
		HostTransition_ProfileShutdownEnd();

	if (bLogServerFull)
	{
		char szDetail[48];
		snprintf(szDetail, sizeof(szDetail), "slot=%d", nServerSlot);
		HostTransition_ProfileMarkMs("first-client-signon-full", 0.0, szDetail);
	}
}

void HostTransition_ProfileLogLine(const char* pszLine)
{
	if (!Profile_Enabled() || !pszLine)
		return;

	static const struct { const char* pszToken; const char* pszPhase; } s_Markers[] =
	{
		{ "E_NMLOG_INIT_HOST", "engine-init-host" },
		{ "E_NMLOG_LOADLEVEL", "engine-loadlevel" },
		{ "E_NMLOG_CRCMAP", "engine-crcmap-done" },
		{ "E_NMLOG_CRC_CLIENTDLL", "engine-crc-clientdll-done" },
		{ "E_NMLOG_LOAD_END", "engine-load-end" },
		{ "E_NMLOG_READY_TO_PLAY", "engine-ready-to-play" },
	};

	for (const auto& marker : s_Markers)
	{
		if (strstr(pszLine, marker.pszToken))
		{
			HostTransition_ProfileMark(marker.pszPhase);
			return;
		}
	}
}
