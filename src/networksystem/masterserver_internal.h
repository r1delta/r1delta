//=============================================================================//
//
// Purpose: Master server client internals shared by the client and the
//          script natives.
//
//=============================================================================//
#ifndef MASTERSERVER_INTERNAL_H
#define MASTERSERVER_INTERNAL_H

#include "networksystem/masterserver.h"

// What the server script hands over with SendDataToCppServer.
struct MasterServerHeartbeat_t
{
	std::string m_svHostName;
	std::string m_svMapName;
	std::string m_svGameMode;
	std::string m_svDescription;
	std::string m_svPlaylist;
	std::string m_svPlaylistDisplayName;
	int m_nMaxPlayers = 0;
	std::vector<MasterServerPlayer_t> m_Players;
};

// Creates hide_server and registers the host callbacks; called once when
// engine.dll is mapped.
void MasterServer_Init(void);

// Fills empty fields from convars (hostname, host_map, mp_gamemode, playlist,
// maxplayers, server_description), stores the heartbeat and starts listing
// the server. Main thread.
void MasterServer_UpdateHeartbeat(MasterServerHeartbeat_t& heartbeat);

// Dispatches a server list request (DispatchServerListReq): clears the list
// and fetches it from delta_ms_url. Script thread.
void MasterServer_RequestServerList(void);

// masterserver_list.cpp

// Starts the next numbered request for the list at 'pszUrl'.
void MasterServer_ListDispatch(const char* const pszUrl);

// Stops the list thread. Main thread, host shutdown.
void MasterServer_ListShutdown(void);

// Fetches the answer of the newest request; false while it is pending. An
// answer is a list, or an empty list when the fetch failed (the reason is
// MasterServer_GetServerListError). A request not answered within its
// deadline is answered as failed. Script thread.
bool MasterServer_PollServerList(std::vector<MasterServerEntry_t>& serverList);

// Why the newest answered request has no servers; empty when it succeeded,
// is pending, or no request was made. Script thread.
std::string MasterServer_GetServerListError(void);

#endif // MASTERSERVER_INTERNAL_H
