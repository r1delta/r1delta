//===========================================================================//
//
// Purpose: Discord join secrets: the address of the server the client plays
//          on, as "a.b.c.d:port", and its validation on the receiving side.
//
//===========================================================================//
#ifndef DISCORD_INVITE_H
#define DISCORD_INVITE_H

#include "tier0/platform.h"

// Longest secret Discord accepts, without the terminator.
constexpr size_t DISCORD_SECRET_MAX_LENGTH = 127;

// Validates a join secret ("a.b.c.d:port" with a public or private IPv4
// address and a port from 1 to 65535); 'svTarget' gets the normalized
// target.
bool Discord_ParseServerTarget(const char* const pszSecret, std::string& svTarget);

// The join secret of the server the client is connected to, or an empty
// string when there is none to advertise. Main thread.
std::string Discord_CreateJoinSecret();



#endif // DISCORD_INVITE_H
