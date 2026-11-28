//=============================================================================//
//
// Purpose: Start-up of the P2P layer: NAT traversal and alternative
//          transports (UPnP / NAT-PMP, hole punching, LAN, Tailscale, EOS,
//          iroh, tailcat, TURN) for the client and the dedicated server.
//
// With -nop2p nothing starts: no socket hooks, no delta_p2p_* convars, no
// delta_connect commands and no heartbeat transports.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_H
#define NETWORKSYSTEM_P2P_P2P_H

namespace p2p
{

// True unless the process was started with -nop2p (known once VP2P attached).
bool IsEnabled();

} // namespace p2p

///////////////////////////////////////////////////////////////////////////////
// No engine addresses: attaching this context when engine.dll is mapped is
// the start-up point of the P2P layer. The convars must exist before the
// engine executes config.cfg in Host_Init (three of them are archived), and
// the heartbeat extension must be set before the first heartbeat.
///////////////////////////////////////////////////////////////////////////////

#endif // NETWORKSYSTEM_P2P_P2P_H
