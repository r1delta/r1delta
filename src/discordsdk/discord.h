//===========================================================================//
//
// Purpose: Discord integration through the Discord Game SDK: rich presence,
//          join invites, the Discord user id as platform_user_id, and the
//          Discord login to the master server.
//
// The SDK ('discord_game_sdk.dll' next to r1delta.dll) is optional: without
// it, or without a running Discord, every function here does nothing. It
// is never used on the dedicated server. All SDK calls happen on one worker
// thread; the functions below may be called from any thread.
//
//===========================================================================//
#ifndef DISCORD_H
#define DISCORD_H

#include "tier0/platform.h"

#include "discordsdk/discord_game_sdk.h"

// R1Delta's Discord application.
constexpr DiscordClientId DISCORD_APPLICATION_ID = 1304910395013595176;

// Presence text and image shared by the UI and client VM bindings.
constexpr char DISCORD_ACTIVITY_NAME[] = "R1Delta";
constexpr char DISCORD_LOGO_IMAGE[] = "logo";

// True once the SDK core exists.
bool Discord_IsRunning();

// Queues an activity (rich presence) update.
void Discord_UpdateActivity(const DiscordActivity& activity);

// The public IPv4 address the worker thread looked up at start, or an empty
// string before that or when the lookup failed. Never blocks.
std::string Discord_GetPublicIP();

// Copies a string into a fixed size SDK field, truncating it.
template <size_t N>
inline void Discord_SetField(char(&szField)[N], const char* const pszValue)
{
	strncpy_s(szField, pszValue ? pszValue : "", _TRUNCATE);
}

/* ==== DISCORD ========================================================================================================================================= */
// Starts the worker thread after the engine initialized and stops it at
// engine shutdown. Hooks nothing.

#endif // DISCORD_H
