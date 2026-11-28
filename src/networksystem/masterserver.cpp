//=============================================================================//
//
// Purpose: R1Delta master server client.
//
// One worker thread owns every heartbeat and delist request, so they never
// use the connection concurrently and a request can never re-list a server
// after its delist. The server browser list has its own threads
// (masterserver_list.cpp), so a refresh never waits behind a heartbeat.
// Authentication exchanges also publish their results here for the host frame.
// Convars are read on the main thread only: the host frame copies what the
// worker needs into a snapshot every 250 ms.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cvar.h"
#include "engine/host.h"
#include "engine/host_state.h"
#include "engine/net_ws.h"
#include "networksystem/httpclient.h"
#include "networksystem/masterserver_internal.h"
#include "r1dversion.h"

#include <condition_variable>
#include <random>
#include <nlohmann/json.hpp>

static constexpr int MASTERSERVER_MIN_PORT = 1025;
static constexpr int MASTERSERVER_MAX_PORT = 0xFFFF;
static constexpr HttpTimeouts_t MASTERSERVER_TIMEOUTS = { 3000, 5000 };
static constexpr HttpTimeouts_t MASTERSERVER_AUTH_TIMEOUTS = { 2000, 2000 };
static constexpr std::chrono::milliseconds MASTERSERVER_TICK(250);
static constexpr double MASTERSERVER_SNAPSHOT_INTERVAL = 0.25;
static constexpr std::chrono::seconds MASTERSERVER_HIBERNATE_AFTER(60);
static constexpr int MASTERSERVER_FIRST_DELAY_MIN = 1; // Seconds.
static constexpr int MASTERSERVER_FIRST_DELAY_MAX = 3;
static constexpr int MASTERSERVER_INTERVAL_MIN = 5;
static constexpr int MASTERSERVER_INTERVAL_MAX = 7;
static constexpr int HTTP_STATUS_TOO_MANY_REQUESTS = 429;

//-----------------------------------------------------------------------------
// Convars
//-----------------------------------------------------------------------------
static ConVar delta_ms_url("delta_ms_url", "https://ms.r1delta.net", FCVAR_CLIENTDLL, "Url for r1d masterserver");
static ConVar server_description("server_description", "", FCVAR_NONE, "Server description");
static ConVar delta_persistent_master_auth_token("delta_persistent_master_auth_token", "DEFAULT",
	FCVAR_ARCHIVE | FCVAR_SERVER_CANNOT_QUERY | FCVAR_DONTRECORD | FCVAR_PROTECTED | FCVAR_HIDDEN, "Persistent master server authentication token");
static ConVar delta_persistent_master_auth_token_failed_reason("delta_persistent_master_auth_token_failed_reason", "",
	FCVAR_ARCHIVE | FCVAR_SERVER_CANNOT_QUERY | FCVAR_DONTRECORD | FCVAR_PROTECTED | FCVAR_HIDDEN, "Persistent master server authentication token");

// Created by MasterServer_Init: its default depends on the mode (a dedicated
// server is public, a client-hosted server starts hidden), which is only
// known once the SDK was initialized.
static ConVar* s_pHideServer = nullptr;

//-----------------------------------------------------------------------------
// Shared state; everything below is guarded by s_MasterServerMutex
//-----------------------------------------------------------------------------
struct MasterServerConfig_t
{
	std::string m_svUrl;
	int m_nPort = 0;
	bool m_bHidden = true;
	bool m_bHasPassword = false;
	bool m_bHasAuth = false;
};

static std::mutex s_MasterServerMutex;
static std::condition_variable s_WakeWorker;
// Heap allocated: a joinable std::thread destroyed at process exit (after a
// crash or an exit without Host_Shutdown) would call std::terminate.
static std::thread* s_pMasterServerWorker = nullptr;
static bool s_bStopWorker = false;

static MasterServerConfig_t s_Config;
static MasterServerHeartbeat_t s_LastHeartbeat;
static std::chrono::steady_clock::time_point s_LastHeartbeatTime;
static bool s_bHeartbeatActive = false;
static uint32 s_nHeartbeatGeneration = 0; // Bumped on every activation.
static bool s_bShutdownDelist = false;

static bool s_bAuthResultPending = false;
static std::string s_svAuthToken;
static std::string s_svAuthError;

static MasterServerHeartbeatFieldsFn s_pfnHeartbeatFields = nullptr;
static MasterServerHeartbeatResponseFn s_pfnHeartbeatResponse = nullptr;
static MasterServerHiddenFn s_pfnWhileHidden = nullptr;

static std::atomic<bool> s_bListedOnMaster{ false };
static std::atomic<bool> s_bHeartbeatValid{ false };
static std::atomic<bool> s_bHidden{ true };

//-----------------------------------------------------------------------------
// Purpose: engine convar lookups (main thread)
//-----------------------------------------------------------------------------
static ConVar* MasterServer_FindVar(const char* const pszName)
{
	return g_pCVar ? g_pCVar->FindVar(pszName) : nullptr;
}

static const char* MasterServer_CVarString(const char* const pszName)
{
	const ConVar* const pVar = MasterServer_FindVar(pszName);
	return pVar ? pVar->GetString() : "";
}

static int MasterServer_CVarInt(const char* const pszName)
{
	const ConVar* const pVar = MasterServer_FindVar(pszName);
	return pVar ? pVar->GetInt() : 0;
}

static bool MasterServer_IsPortValid(const int nPort)
{
	return nPort >= MASTERSERVER_MIN_PORT && nPort <= MASTERSERVER_MAX_PORT;
}

//-----------------------------------------------------------------------------
// Purpose: the port the master server advertises: the bound game socket,
//          else hostport (main thread)
//-----------------------------------------------------------------------------
static int MasterServer_ResolvePort()
{
	const int nBoundPort = NET_GetBoundServerPort();
	if (MasterServer_IsPortValid(nBoundPort))
		return nBoundPort;

	const int nHostPort = MasterServer_CVarInt("hostport");
	if (MasterServer_IsPortValid(nHostPort))
		return nHostPort;

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: copies the convars the worker reads into the snapshot (main thread)
//-----------------------------------------------------------------------------
static void MasterServer_RefreshConfig()
{
	MasterServerConfig_t config;
	config.m_svUrl = delta_ms_url.GetString();
	config.m_nPort = MasterServer_ResolvePort();
	config.m_bHidden = !s_pHideServer || s_pHideServer->GetInt() != 0;
	config.m_bHasPassword = MasterServer_CVarString("sv_password")[0] != '\0';
	config.m_bHasAuth = MasterServer_CVarInt("delta_online_auth_enable") != 0;

	s_bHidden.store(config.m_bHidden, std::memory_order_release);

	std::lock_guard<std::mutex> lock(s_MasterServerMutex);
	s_Config = std::move(config);
}

//-----------------------------------------------------------------------------
// Purpose: removes the server from the master server (worker thread)
// Output : false only when a request was sent and did not succeed
//-----------------------------------------------------------------------------
static bool MasterServer_SendDelist(const MasterServerConfig_t& config)
{
	if (config.m_svUrl.empty() || !MasterServer_IsPortValid(config.m_nPort))
		return true;

	s_bListedOnMaster.store(false, std::memory_order_release);
	s_bHeartbeatValid.store(false, std::memory_order_release);

	const std::string svPath = "/heartbeat/" + std::to_string(config.m_nPort);
	HttpResponse_t response;
	HTTP_Request(config.m_svUrl.c_str(), "DELETE", svPath.c_str(), nullptr, std::string(), MASTERSERVER_TIMEOUTS, response);

	if (response.m_nStatus == 0)
		DevWarning(eDLL_T::ENGINE, "MasterServerClient: DELETE %s: %s\n", svPath.c_str(), response.m_svError.c_str());

	return response.m_nStatus == HTTP_STATUS_OK;
}

//-----------------------------------------------------------------------------
// Purpose: sends one heartbeat (worker thread)
//-----------------------------------------------------------------------------
static void MasterServer_SendHeartbeat(const MasterServerConfig_t& config, const MasterServerHeartbeat_t& heartbeat,
	const bool bHibernating, const MasterServerHeartbeatFieldsFn pfnAddFields, const MasterServerHeartbeatResponseFn pfnOnResponse)
{
	if (config.m_svUrl.empty())
	{
		Warning(eDLL_T::ENGINE, "MasterServerClient: delta_ms_url not set\n");
		return;
	}

	if (!MasterServer_IsPortValid(config.m_nPort))
	{
		Warning(eDLL_T::ENGINE, "MasterServerClient: Heartbeat skipped - no valid bound server port\n");
		return;
	}

	nlohmann::json j;
	j["host_name"] = heartbeat.m_svHostName;
	j["map_name"] = heartbeat.m_svMapName;
	j["game_mode"] = heartbeat.m_svGameMode;
	j["max_players"] = heartbeat.m_nMaxPlayers;
	j["port"] = config.m_nPort;
	j["has_auth"] = config.m_bHasAuth;
	j["version"] = R1D_VERSION;
	j["has_password"] = config.m_bHasPassword;
	j["description"] = heartbeat.m_svDescription;
	j["playlist"] = heartbeat.m_svPlaylist;
	j["playlist_display_name"] = heartbeat.m_svPlaylistDisplayName;
	j["players"] = nlohmann::json::array();

	if (!bHibernating)
	{
		for (const MasterServerPlayer_t& player : heartbeat.m_Players)
		{
			nlohmann::json playerJson;
			playerJson["name"] = player.m_svName;
			playerJson["gen"] = player.m_nGen;
			playerJson["lvl"] = player.m_nLevel;
			playerJson["team"] = player.m_nTeam;
			j["players"].push_back(std::move(playerJson));
		}
	}

	if (pfnAddFields)
		pfnAddFields(j, config.m_nPort);

	// Names are player-controlled: replace invalid UTF-8 instead of throwing.
	const std::string svBody = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);

	HttpResponse_t response;
	HTTP_Request(config.m_svUrl.c_str(), "POST", "/heartbeat", "application/json", svBody, MASTERSERVER_TIMEOUTS, response);

	if (response.m_nStatus != HTTP_STATUS_OK && response.m_nStatus != HTTP_STATUS_TOO_MANY_REQUESTS)
	{
		if (response.m_nStatus == 0)
			DevWarning(eDLL_T::ENGINE, "MasterServerClient: POST /heartbeat: %s\n", response.m_svError.c_str());

		Warning(eDLL_T::ENGINE, "MasterServerClient: Heartbeat failed - %s\n",
			response.m_nStatus ? response.m_svBody.c_str() : "Connection failed");
		s_bHeartbeatValid.store(false, std::memory_order_release);
		return;
	}

	if (response.m_nStatus == HTTP_STATUS_OK && pfnOnResponse)
		pfnOnResponse(response.m_svBody);

	s_bHeartbeatValid.store(true, std::memory_order_release);
	s_bListedOnMaster.store(true, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: the worker thread
//-----------------------------------------------------------------------------
static void MasterServer_WorkerThread()
{
	std::mt19937 rng(std::random_device{}());
	std::uniform_int_distribution<int> firstDelay(MASTERSERVER_FIRST_DELAY_MIN, MASTERSERVER_FIRST_DELAY_MAX);
	std::uniform_int_distribution<int> interval(MASTERSERVER_INTERVAL_MIN, MASTERSERVER_INTERVAL_MAX);

	uint32 nActiveGeneration = 0;
	bool bWasHidden = true;
	std::chrono::steady_clock::time_point nextHeartbeat;

	std::unique_lock<std::mutex> lock(s_MasterServerMutex);

	for (;;)
	{
		s_WakeWorker.wait_for(lock, MASTERSERVER_TICK, []
		{
			return s_bStopWorker || s_bShutdownDelist;
		});

		const MasterServerConfig_t config = s_Config;

		if (s_bShutdownDelist)
		{
			s_bShutdownDelist = false;

			lock.unlock();
			if (!MasterServer_SendDelist(config))
				Warning(eDLL_T::ENGINE, "MasterServerClient: Shutdown notification failed\n");
			lock.lock();
		}

		if (s_bHeartbeatActive)
		{
			const auto now = std::chrono::steady_clock::now();

			if (s_nHeartbeatGeneration != nActiveGeneration)
			{
				nActiveGeneration = s_nHeartbeatGeneration;
				bWasHidden = config.m_bHidden;
				nextHeartbeat = now + std::chrono::seconds(firstDelay(rng));

				Msg(eDLL_T::ENGINE, "MasterServerClient: server is %s\n", bWasHidden ? "hidden" : "public");
			}

			if (config.m_bHidden != bWasHidden)
			{
				bWasHidden = config.m_bHidden;
				Msg(eDLL_T::ENGINE, "MasterServerClient: server is now %s\n", bWasHidden ? "hidden" : "public");

				if (!bWasHidden)
					nextHeartbeat = now;
			}

			if (config.m_bHidden)
			{
				// No heartbeat, but the server must still accept p2p joins (EOS login,
				// overlays, UPnP); a visible server starts these from its heartbeat.
				if (s_pfnWhileHidden && MasterServer_IsPortValid(config.m_nPort))
				{
					const MasterServerHiddenFn pfnWhileHidden = s_pfnWhileHidden;

					lock.unlock();
					pfnWhileHidden(config.m_nPort);
					lock.lock();
				}

				if (s_bListedOnMaster.load(std::memory_order_acquire))
				{
					lock.unlock();
					if (!MasterServer_SendDelist(config))
						Warning(eDLL_T::ENGINE, "MasterServerClient: Delist after hiding failed\n");
					lock.lock();
				}
			}
			else if (now >= nextHeartbeat)
			{
				MasterServerHeartbeat_t heartbeat = s_LastHeartbeat;
				const bool bHibernating = now - s_LastHeartbeatTime > MASTERSERVER_HIBERNATE_AFTER;
				const MasterServerHeartbeatFieldsFn pfnAddFields = s_pfnHeartbeatFields;
				const MasterServerHeartbeatResponseFn pfnOnResponse = s_pfnHeartbeatResponse;

				lock.unlock();
				MasterServer_SendHeartbeat(config, heartbeat, bHibernating, pfnAddFields, pfnOnResponse);
				lock.lock();

				nextHeartbeat = std::chrono::steady_clock::now() + std::chrono::seconds(interval(rng));
			}
		}

		// Pending delists ran above, so stopping cannot leave a stale entry.
		if (s_bStopWorker && !s_bShutdownDelist)
			break;
	}
}

//-----------------------------------------------------------------------------
// Purpose: starts the worker if it does not run yet (main thread)
//-----------------------------------------------------------------------------
static void MasterServer_EnsureWorker()
{
	if (s_pMasterServerWorker)
		return;

	MasterServer_RefreshConfig();

	{
		std::lock_guard<std::mutex> lock(s_MasterServerMutex);
		s_bStopWorker = false;
	}

	s_pMasterServerWorker = new std::thread(&MasterServer_WorkerThread);
	SetThreadDescription(s_pMasterServerWorker->native_handle(), L"MasterServerClient");
}

//-----------------------------------------------------------------------------
// Purpose: stops the heartbeat and queues a delist (main thread)
//-----------------------------------------------------------------------------
static void MasterServer_StopHeartbeat()
{
	std::lock_guard<std::mutex> lock(s_MasterServerMutex);

	if (!s_bHeartbeatActive)
		return;

	s_bHeartbeatActive = false;
	s_bShutdownDelist = true;
	s_WakeWorker.notify_one();
}

//-----------------------------------------------------------------------------
// Purpose: applies a completed authentication exchange on the main thread
//-----------------------------------------------------------------------------
static void MasterServer_ApplyAuthResult()
{
	std::string svAuthToken, svAuthError;
	{
		std::lock_guard<std::mutex> lock(s_MasterServerMutex);

		if (!s_bAuthResultPending)
			return;

		svAuthToken.swap(s_svAuthToken);
		svAuthError.swap(s_svAuthError);
		s_bAuthResultPending = false;
	}

	if (!svAuthError.empty())
	{
		delta_persistent_master_auth_token_failed_reason.SetValue(svAuthError.c_str());
	}
	else
	{
		delta_persistent_master_auth_token.SetValue(svAuthToken.c_str());
		delta_persistent_master_auth_token_failed_reason.SetValue("");
		Msg(eDLL_T::CLIENT, "MasterServerClient: Successfully authenticated\n");
	}
}

//-----------------------------------------------------------------------------
// Host callbacks
//-----------------------------------------------------------------------------
static void MasterServer_OnHostFrame(const double flRealTime)
{
	MasterServer_ApplyAuthResult();

	static double s_flNextRefresh = 0.0;

	if (flRealTime < s_flNextRefresh)
		return;

	s_flNextRefresh = flRealTime + MASTERSERVER_SNAPSHOT_INTERVAL;
	MasterServer_RefreshConfig();
}

static void MasterServer_OnHostShutdown()
{
	MasterServer_ListShutdown();

	if (!s_pMasterServerWorker)
		return;

	MasterServer_RefreshConfig();
	MasterServer_StopHeartbeat();

	{
		std::lock_guard<std::mutex> lock(s_MasterServerMutex);
		s_bStopWorker = true;
		s_WakeWorker.notify_one();
	}

	s_pMasterServerWorker->join();
	delete s_pMasterServerWorker;
	s_pMasterServerWorker = nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: a running game ends through the host state machine (map, reload,
//          disconnect, quit; not changelevel): delist at once, clear
//          host_map and start the next client-hosted server hidden
//-----------------------------------------------------------------------------
static void MasterServer_OnGameShutdown()
{
	ConVar* const pHostMap = MasterServer_FindVar("host_map");

	if (!pHostMap || strlen(pHostMap->GetString()) <= 2)
		return;

	MasterServer_RefreshConfig();
	MasterServer_StopHeartbeat();
	pHostMap->SetValue("");

	// A value set while no server runs (main menu, autoexec) is meant for the
	// server about to start, so this only happens where a map was running.
	if (!IsDedicated() && s_pHideServer && s_pHideServer->GetInt() != 1)
		s_pHideServer->SetValue("1");
}

//-----------------------------------------------------------------------------
// Internal API (masterserver_internal.h)
//-----------------------------------------------------------------------------
void MasterServer_Init()
{
	s_pHideServer = new ConVar("hide_server", IsDedicated() ? "0" : "1", FCVAR_NONE,
		"Whether the server should be hidden from the master server");

	Host_AddFrameCallback(&MasterServer_OnHostFrame);
	Host_AddShutdownCallback(&MasterServer_OnHostShutdown);
	HostState_AddGameShutdownCallback(&MasterServer_OnGameShutdown);
}

void MasterServer_UpdateHeartbeat(MasterServerHeartbeat_t& heartbeat)
{
	heartbeat.m_svDescription = server_description.GetString();

	if (heartbeat.m_svHostName.empty())
		heartbeat.m_svHostName = MasterServer_CVarString("hostname");
	if (heartbeat.m_svMapName.empty())
		heartbeat.m_svMapName = MasterServer_CVarString("host_map");
	if (heartbeat.m_svGameMode.empty())
		heartbeat.m_svGameMode = MasterServer_CVarString("mp_gamemode");
	if (heartbeat.m_svPlaylist.empty())
		heartbeat.m_svPlaylist = MasterServer_CVarString("playlist");
	if (heartbeat.m_nMaxPlayers <= 0)
		heartbeat.m_nMaxPlayers = MasterServer_CVarInt("maxplayers");

	MasterServer_EnsureWorker();
	MasterServer_RefreshConfig();

	std::lock_guard<std::mutex> lock(s_MasterServerMutex);
	s_LastHeartbeat = std::move(heartbeat);
	s_LastHeartbeatTime = std::chrono::steady_clock::now();

	if (!s_bHeartbeatActive)
	{
		s_bHeartbeatActive = true;
		s_nHeartbeatGeneration++;
		s_WakeWorker.notify_one();
	}
}

void MasterServer_RequestServerList()
{
	// Read here, on the script thread: the fetch thread must not read convar storage.
	MasterServer_ListDispatch(delta_ms_url.GetString());
}

//-----------------------------------------------------------------------------
// Public API (networksystem/masterserver.h)
//-----------------------------------------------------------------------------
std::string MasterServer_GetUrl(void)
{
	std::lock_guard<std::mutex> lock(s_MasterServerMutex);
	return s_Config.m_svUrl;
}

void MasterServer_AuthenticateDiscord(const std::string& svMasterUrl, const char* pszAccessToken)
{
	const std::string svPath = std::string("/discord-auth?token=") + pszAccessToken;

	HttpResponse_t response;
	HTTP_Request(svMasterUrl.c_str(), "GET", svPath.c_str(), nullptr, std::string(), MASTERSERVER_AUTH_TIMEOUTS, response);

	if (response.m_nStatus == 0)
	{
		Warning(eDLL_T::CLIENT, "MasterServerClient: Discord authentication request failed (%s)\n", response.m_svError.c_str());
		return;
	}

	const nlohmann::json body = nlohmann::json::parse(response.m_svBody, nullptr, false);

	if (body.is_discarded() || !body.is_object())
	{
		Warning(eDLL_T::CLIENT, "MasterServerClient: Discord authentication answered HTTP %d without a JSON object\n", response.m_nStatus);
		return;
	}

	std::string svToken;
	std::string svError;

	const auto itError = body.find("error");
	const auto itToken = body.find("token");

	if (itError != body.end() && itError->is_string())
		svError = itError->get<std::string>();
	else if (itToken != body.end() && itToken->is_string())
		svToken = itToken->get<std::string>();
	else
	{
		Warning(eDLL_T::CLIENT, "MasterServerClient: Discord authentication answer has neither 'token' nor 'error'\n");
		return;
	}

	std::lock_guard<std::mutex> lock(s_MasterServerMutex);
	s_svAuthToken = std::move(svToken);
	s_svAuthError = std::move(svError);
	s_bAuthResultPending = true;
}

bool MasterServer_IsHeartbeatValid(void)
{
	return s_bHeartbeatValid.load(std::memory_order_acquire);
}

bool MasterServer_IsHostedServerHidden(void)
{
	return s_bHidden.load(std::memory_order_acquire);
}

void MasterServer_SetHeartbeatExtension(const MasterServerHeartbeatFieldsFn pfnAddFields,
	const MasterServerHeartbeatResponseFn pfnOnResponse, const MasterServerHiddenFn pfnWhileHidden)
{
	std::lock_guard<std::mutex> lock(s_MasterServerMutex);
	s_pfnHeartbeatFields = pfnAddFields;
	s_pfnHeartbeatResponse = pfnOnResponse;
	s_pfnWhileHidden = pfnWhileHidden;
}
