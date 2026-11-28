//=============================================================================//
//
// Purpose: What the rest of the SDK uses from the P2P layer (NAT traversal
//          and alternative transports, networksystem/p2p): attested
//          addresses for the ban filter and Discord invite secrets.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_H
#define NETWORKSYSTEM_P2P_H
#include "tier0/platform.h"

// Longest Discord secret, without the terminator (Discord's buffer is 128).
constexpr size_t P2P_INVITE_SECRET_MAX_LENGTH = 127;

//-----------------------------------------------------------------------------
// Identity (any thread)
//-----------------------------------------------------------------------------
// The public IPv4 (host order) the master server attested for a peer whose
// own address is not a usable ban key: an EOS (3ffe::/16) or overlay
// (3ffd::/16) fake address, or a private / CGNAT IPv4 (IPv4-mapped). False
// for every other address and for peers that did not identify.
bool P2P_GetAttestedIPv4(const uint8 pAddress[16], uint32& nIPv4);

//-----------------------------------------------------------------------------
// Discord invites (main thread)
//-----------------------------------------------------------------------------
// The portable join secret for the server this client is connected to,
// given the remote address of its net channel (IPv6 bytes, IPv4 as
// IPv4-mapped) and port (host order): the address the server is listed
// under when delta_connect picked another route, "r1di1|<iroh|tailcat>|..."
// for an overlay-only server, "[3ffe:...]:port" for an EOS server. Empty
// when the P2P layer has nothing to add (a server joined directly by its
// IPv4) or the secret would exceed P2P_INVITE_SECRET_MAX_LENGTH.
std::string P2P_GetInviteSecret(const uint8 pAddress[16], const uint16 nPort);

// The join secret of a server this client hosts when the master server cannot
// route a joiner to it (hide_server 1, or not listed yet): the best portable
// invite of the services the server runs (iroh, then tailcat, then EOS), at
// most P2P_INVITE_SECRET_MAX_LENGTH bytes. Empty when the plain "ip:port"
// secret should be used (p2p off, no overlay up, or a confirmed public router
// mapping); with 'bPending' set the services are still starting and the
// caller should publish nothing yet and ask again.
std::string P2P_GetHostInviteSecret(const uint16 nPort, bool& bPending);

// Validates a received join secret ("a.b.c.d[:port]", "[3ffe:...]:port" or
// an r1di1 overlay invite) and writes the console command that joins it
// ("disconnect;delta_connect ..." followed by a newline). False for a
// malformed or unsupported secret.
bool P2P_GetInviteCommand(const char* const pszSecret, std::string& svCommand);

#endif // NETWORKSYSTEM_P2P_H
