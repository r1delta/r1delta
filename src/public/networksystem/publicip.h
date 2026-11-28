//=============================================================================//
//
// Purpose: The machine's public IPv4 address as seen from the internet.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_PUBLICIP_H
#define NETWORKSYSTEM_PUBLICIP_H

// Asks checkip.amazonaws.com, eth0.me and api.ipify.org in turn (plain HTTP
// GET /) and returns the first non-empty answer; "0.0.0.0" when none answers.
// Blocks on the first call (a few seconds at most), then returns the cached
// value. Any thread; do not call it from the main thread.
std::string NET_GetPublicIPv4(void);

#endif // NETWORKSYSTEM_PUBLICIP_H
