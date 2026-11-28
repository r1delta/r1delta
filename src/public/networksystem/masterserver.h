//=============================================================================//
//
// Purpose: R1Delta master server client: authentication, server listing
//          (heartbeat), delisting and the server browser list.
//
// Wire contract (unchanged from the original, see docs/re/network.md):
//   POST   {delta_ms_url}/heartbeat          JSON server entry; 200 or 429 is success
//   DELETE {delta_ms_url}/heartbeat/<port>   removes the entry; 200 is success
//   GET    {delta_ms_url}/servers            JSON array of server entries
//   GET    {delta_ms_url}/discord-auth?token=<OAuth2 token>   master auth token/error
//
//=============================================================================//
#ifndef NETWORKSYSTEM_MASTERSERVER_H
#define NETWORKSYSTEM_MASTERSERVER_H

#include <nlohmann/json_fwd.hpp>

struct MasterServerPlayer_t
{
	std::string m_svName;
	int m_nGen = 0;
	int m_nLevel = 0;
	int m_nTeam = 0;
};

// One entry of the server browser list.
struct MasterServerEntry_t
{
	std::string m_svHostName;
	std::string m_svMapName;
	std::string m_svGameMode;
	std::string m_svIp;
	std::string m_svDescription;
	std::string m_svPlaylist;
	std::string m_svPlaylistDisplayName;
	std::string m_svVersion;
	int m_nMaxPlayers = 0;
	int m_nPort = 0;
	bool m_bHasPassword = false;
	bool m_bHasAuth = false;
	std::string m_svTransports;     // Keys of the "transports" object, comma separated ("eos,iroh").
	std::string m_svTransportsJson; // The "transports" object as JSON text, empty if absent.
	std::vector<MasterServerPlayer_t> m_Players;
};

//-----------------------------------------------------------------------------
// State (any thread)
//-----------------------------------------------------------------------------
// The current delta_ms_url value (refreshed from the main thread).
std::string MasterServer_GetUrl(void);

// True once the last heartbeat was accepted by the master server; false
// after a failed heartbeat or a delist.
bool MasterServer_IsHeartbeatValid(void);

// True when the hosted server is hidden from the browser (hide_server is not 0).
bool MasterServer_IsHostedServerHidden(void);

// Copy of the last fetched server list.
std::vector<MasterServerEntry_t> MasterServer_GetServerList(void);

// Finds a server of the last fetched list by its address.
bool MasterServer_FindServer(const std::string& svIp, const int nPort, MasterServerEntry_t& entry);

//-----------------------------------------------------------------------------
// Authentication (worker thread)
//-----------------------------------------------------------------------------
// Exchanges a Discord OAuth2 token using the URL captured when auth was
// requested. Blocks for the existing HTTP timeouts; the result is published
// through the master's persistent convars on the next host frame.
void MasterServer_AuthenticateDiscord(const std::string& svMasterUrl, const char* pszAccessToken);

//-----------------------------------------------------------------------------
// Heartbeat extension for alternative transports (set once, before the
// first heartbeat). All callbacks run on the master server worker thread:
// 'pfnAddFields' may add fields to the heartbeat JSON before it is sent,
// 'pfnOnResponse' gets the body of each heartbeat answered with HTTP 200,
// 'pfnWhileHidden' is called on every worker tick while the hosted server is
// hidden (no heartbeat is sent then) with the port the server listens on.
//-----------------------------------------------------------------------------
typedef void(*MasterServerHeartbeatFieldsFn)(nlohmann::json& heartbeat, const int nPort);
typedef void(*MasterServerHeartbeatResponseFn)(const std::string& svBody);
typedef void(*MasterServerHiddenFn)(const int nPort);

void MasterServer_SetHeartbeatExtension(const MasterServerHeartbeatFieldsFn pfnAddFields,
	const MasterServerHeartbeatResponseFn pfnOnResponse, const MasterServerHiddenFn pfnWhileHidden);

#endif // NETWORKSYSTEM_MASTERSERVER_H
