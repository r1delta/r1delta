//=============================================================================//
//
// Purpose: Out-of-band crash notification and disconnect reason reporting.
//
// A fatal exception runs on the faulting thread, where calling into the live
// netchannel (locks, allocations, engine state) is not safe. The session sets
// up the notification path ahead of time: the endpoint address, socket handle
// and a per-session token are published lock-free, and a notifier thread waits
// on an event. The crash filter only writes the request and signals that
// thread, waiting a bounded time for the datagram to leave. Controlled fatal
// engine errors run on the engine thread and use the same transport before
// the engine tears down.
//
//=============================================================================//
#ifndef CRASH_NOTIFY_H
#define CRASH_NOTIFY_H

#include <cstddef>
#include <cstdint>

// Departure reasons carried from the server to the client HUD. Must match
// PlayerConnectedOrDisconnected in scripts/vscripts/client/cl_player.nut.
enum PlayerDisconnectReason_t : int
{
	PLAYER_DISCONNECT_LEFT = 0,
	PLAYER_DISCONNECT_TIMEDOUT = 1,
	PLAYER_DISCONNECT_CRASHED = 2,
};

inline constexpr const char* DISCONNECT_REASON_CRASHED = "#DISCONNECT_CRASHED";
inline constexpr const char* DISCONNECT_REASON_SERVER_CRASHED = "#DISCONNECT_SERVER_CRASHED";

// Connectionless packet types. Both are bytes the engine's own server and
// client OOB switches do not handle (server: A/H/I/N, client: B/I/J/K/L/M).
inline constexpr uint8_t C2S_CRASH_NOTIFY = 'Z';
inline constexpr uint8_t S2C_SERVER_CRASH = 'Y';
inline constexpr uint8_t CRASH_NOTIFY_VERSION = 1;

// 4 header + 1 type + 1 version + 2 reserved + 8 token + 4 exception code +
// 4 kind + 8 fault address + 64 message bytes.
inline constexpr size_t CRASH_NOTIFY_PACKET_SIZE = 96;

// Runs in the top-level exception filter on the faulting thread. Only
// publishes the request, signals the pre-created notifier thread and waits a
// bounded time; safe to call from any thread.
void CrashNotify_OnFatalException(uint32_t nExceptionCode, uint64_t nFaultAddress);

// Runs on the engine thread from the Sys_ErrorV hook: notifies connected
// peers with the error text, and on a client closes the connection with the
// crash reason.
void CrashNotify_OnEngineError(const char* pszMessage, bool bDedicated);

// Server: consumes the per-session token command from a client connection.
// Returns true when the command belongs to the crash notifier.
bool CrashNotify_HandleClientCommand(void* pClient, const char* pszCommand);

// Records and reads the reason a server client disconnected, keyed by userid.
// Authoritative classification: only verified token crash packets yield
// CRASHED and only server-initiated engine timeouts yield TIMEDOUT.
void CrashNotify_RecordDisconnectReason(int nUserID, const char* pszReason);
int CrashNotify_GetDisconnectReason(int nUserID);

// RAII scope marking an admin kick (kick/kickid) on the current thread so
// custom kick messages can never be misclassified as timeout or crash.
class CCrashNotifyAdminKickScope
{
public:
	CCrashNotifyAdminKickScope();
	~CCrashNotifyAdminKickScope();
	CCrashNotifyAdminKickScope(const CCrashNotifyAdminKickScope&) = delete;
	CCrashNotifyAdminKickScope& operator=(const CCrashNotifyAdminKickScope&) = delete;
private:
	bool m_bPrev;
};

#endif // CRASH_NOTIFY_H
