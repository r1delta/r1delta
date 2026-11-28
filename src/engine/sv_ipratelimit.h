//=============================================================================//
//
// Purpose: Server connectionless query-rate policy context.
//
//=============================================================================//
#pragma once

// ProcessConnectionlessPacket scopes this flag around the native dispatch;
// the nested query limiter consumes it on the same thread.
inline thread_local bool g_bConnectionlessClientAck = false;
