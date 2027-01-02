//=============================================================================//
//
// Purpose: Snapshot of the delta_p2p_* convars.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_P2P_SETTINGS_H
#define NETWORKSYSTEM_P2P_P2P_SETTINGS_H

#include <string>

namespace p2p
{

// Snapshot of the delta_p2p_* convars (see p2p.cpp for defaults/help).
struct Settings
{
	bool enable = true;

	// Server side
	bool serverUpnp = true;
	bool serverPunch = true;
	bool serverEos = true;
	bool serverIroh = true;
	bool serverTailcat = true;
	bool serverTurn = false;
	int punchSpray = 2;

	// Client side
	int connectTimeoutMs = 3800;
	int probeMs = 1400;
	int probeIntervalMs = 50;
	float maxLoss = 0.25f;
	float failoverLoss = 0.15f;
	int relayPenaltyMs = 20;
	std::string prefer;

	// 0 = never, 1 = when the master server issues identities, 2 = always.
	int requireIdentity = 1;
	std::string identityPublicKeyHex;

	std::string irohRelayUrl;
	std::string tailcatDerpMapUrl;
	std::string masterServerUrl;
	bool debug = false;
};

// Returns the latest snapshot. Convar strings may only be read on the engine
// thread, so the snapshot is refreshed there (RefreshSettings, called from the
// recvfrom hook at most once per second and by console commands).
Settings GetSettings();
void RefreshSettings();

// Re-reads only the numeric convars (plain int reads, safe on any thread); the
// string fields keep the engine thread's last snapshot. The server services
// call it when they start so values from the command line or a cfg are
// honoured before the engine thread's first periodic refresh.
void RefreshSettingsNumeric();

} // namespace p2p

#endif // NETWORKSYSTEM_P2P_P2P_SETTINGS_H
