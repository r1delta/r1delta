//=============================================================================//
//
// Purpose: Server browser list of the master server client.
//
// DispatchServerListReq starts a numbered request. PollServerList reports
// "pending" until the newest request has an answer, so the browser can tell
// "pending" from "no servers". An answer is the list, or an empty list plus
// the reason (GetServerListError) when the master server could not be
// reached. A request that finishes after a newer one was dispatched, or after
// its own deadline, is dropped and cannot overwrite a newer answer.
//
// The fetches run on their own threads (at most four), with their own
// timeouts: the heartbeat worker owns the heartbeat and delist requests, and a
// refresh must not wait behind one, or behind an older refresh that is stuck.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/httpclient.h"
#include "networksystem/masterserver_internal.h"
#include "security/command_policy.h"

#include <condition_variable>
#include <nlohmann/json.hpp>

// 3 s to connect, 10 s per read (the original's values: a slow master answer
// must not leave the browser empty).
static constexpr HttpTimeouts_t MASTERSERVER_LIST_TIMEOUTS = { 3000, 10000 };

// The read timeout applies per receive, a resolver can block for longer and a
// reply can trickle in, so every request also has a total deadline: past it
// the request is answered as failed, whatever the fetch thread is doing.
static constexpr std::chrono::seconds MASTERSERVER_LIST_DEADLINE(15);

// Fetch threads at most. Each request goes to an idle thread, else to a new one,
// so a refresh does not wait behind a stuck older one until the cap is reached.
static constexpr int MASTERSERVER_LIST_MAX_THREADS = 4;

//-----------------------------------------------------------------------------
// Shared state; everything below is guarded by s_ListMutex
//-----------------------------------------------------------------------------
static std::mutex s_ListMutex;
static std::condition_variable s_ListWake;
static uint32 s_nListEpoch = 0; // Bumped by ListShutdown: threads of an older epoch exit.
static int s_nListThreads = 0;
static int s_nListIdle = 0;       // Threads waiting for a request, and threads just created.

static uint32 s_nListRequested = 0; // Newest request.
static uint32 s_nListClaimed = 0;   // Newest request a thread took.
static uint32 s_nListAnswered = 0;  // Request s_ServerList and s_svListError answer.
static std::string s_svListUrl;
static std::chrono::steady_clock::time_point s_ListRequestTime;
static std::string s_svListError; // Empty when the master server answered with a valid list.
static std::vector<MasterServerEntry_t> s_ServerList;

//-----------------------------------------------------------------------------
// Purpose: parses one server list entry; throws nlohmann::json exceptions
//          on missing fields or wrong types, like the original
//-----------------------------------------------------------------------------
static MasterServerEntry_t MasterServer_ParseServerEntry(const nlohmann::json& sj)
{
	MasterServerEntry_t entry;
	entry.m_svHostName = sj.at("host_name").get<std::string>();
	entry.m_svMapName = sj.at("map_name").get<std::string>();
	entry.m_svGameMode = sj.at("game_mode").get<std::string>();
	entry.m_nMaxPlayers = sj.at("max_players").get<int>();
	entry.m_nPort = sj.at("port").get<int>();
	entry.m_svIp = sj.at("ip").get<std::string>();
	entry.m_bHasPassword = sj.at("has_password").get<bool>();
	entry.m_bHasAuth = sj.at("has_auth").get<bool>();
	entry.m_svDescription = sj.at("description").get<std::string>();
	entry.m_svPlaylist = sj.at("playlist").get<std::string>();
	entry.m_svPlaylistDisplayName = sj.at("playlist_display_name").get<std::string>();
	entry.m_svVersion = sj.at("version").get<std::string>();

	const auto transportsIt = sj.find("transports");
	if (transportsIt != sj.end() && transportsIt->is_object())
	{
		for (auto it = transportsIt->begin(); it != transportsIt->end(); ++it)
		{
			if (!entry.m_svTransports.empty())
				entry.m_svTransports += ',';
			entry.m_svTransports += it.key();
		}

		entry.m_svTransportsJson = transportsIt->dump();
	}

	const auto playersIt = sj.find("players");
	if (playersIt != sj.end() && !playersIt->is_null())
	{
		for (const nlohmann::json& pj : playersIt->get_ref<const nlohmann::json::array_t&>())
		{
			MasterServerPlayer_t player;
			player.m_svName = pj.at("name").get<std::string>();
			player.m_nGen = pj.at("gen").get<int>();
			player.m_nLevel = pj.at("lvl").get<int>();
			player.m_nTeam = pj.at("team").get<int>();
			entry.m_Players.push_back(std::move(player));
		}
	}

	return entry;
}

//-----------------------------------------------------------------------------
// Purpose: fetches the server list (list thread)
// Output : false with 'svError' set when the list could not be fetched
//-----------------------------------------------------------------------------
static bool MasterServer_FetchServerList(const std::string& svUrl, std::vector<MasterServerEntry_t>& serverList, std::string& svError)
{
	if (svUrl.empty())
	{
		svError = "delta_ms_url is not set";
		return false;
	}

	HttpResponse_t response;
	HTTP_Request(svUrl.c_str(), "GET", "/servers", nullptr, std::string(), MASTERSERVER_LIST_TIMEOUTS, response);

	if (response.m_nStatus != HTTP_STATUS_OK)
	{
		svError = response.m_nStatus ? "HTTP status " + std::to_string(response.m_nStatus) : response.m_svError;
		return false;
	}

	constexpr int MASTERSERVER_JSON_MAX_DEPTH = 16;
	if (!SecJson_CheckNestingDepth(response.m_svBody.data(), response.m_svBody.size(), MASTERSERVER_JSON_MAX_DEPTH))
	{
		svError = "invalid server list response: JSON nesting too deep";
		serverList.clear();
		return false;
	}

	try
	{
		const nlohmann::json j = nlohmann::json::parse(response.m_svBody);

		for (const nlohmann::json& sj : j.get_ref<const nlohmann::json::array_t&>())
			serverList.push_back(MasterServer_ParseServerEntry(sj));
	}
	catch (const nlohmann::json::exception& e)
	{
		svError = std::string("invalid server list response: ") + e.what();
		serverList.clear();
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: milliseconds since the newest request was dispatched
//-----------------------------------------------------------------------------
static long long MasterServer_ListElapsedMs(const std::chrono::steady_clock::time_point now)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(now - s_ListRequestTime).count();
}

//-----------------------------------------------------------------------------
// Purpose: answers the newest request and logs the outcome; s_ListMutex held
//-----------------------------------------------------------------------------
static void MasterServer_ListPublish(std::vector<MasterServerEntry_t>&& serverList, std::string&& svError,
	const std::chrono::steady_clock::time_point now)
{
	s_ServerList = std::move(serverList);
	s_svListError = std::move(svError);
	s_nListAnswered = s_nListRequested;

	const long long nElapsedMs = MasterServer_ListElapsedMs(now);

	if (s_svListError.empty())
	{
		Msg(eDLL_T::ENGINE, "MasterServerClient: server list request %u answered with %zu servers in %lld ms\n",
			s_nListRequested, s_ServerList.size(), nElapsedMs);
	}
	else
	{
		Warning(eDLL_T::ENGINE, "MasterServerClient: server list request %u from '%s' failed after %lld ms: %s\n",
			s_nListRequested, s_svListUrl.c_str(), nElapsedMs, s_svListError.c_str());
	}
}

//-----------------------------------------------------------------------------
// Purpose: answers the newest request as failed once its deadline passed;
//          s_ListMutex held
//-----------------------------------------------------------------------------
static void MasterServer_ListExpire(const std::chrono::steady_clock::time_point now)
{
	if (s_nListAnswered == s_nListRequested || now - s_ListRequestTime < MASTERSERVER_LIST_DEADLINE)
		return;

	MasterServer_ListPublish({}, "no answer within " + std::to_string(MASTERSERVER_LIST_DEADLINE.count()) + " s", now);
}

//-----------------------------------------------------------------------------
// Purpose: a fetch thread; claims and fetches the newest unclaimed request
//-----------------------------------------------------------------------------
static void MasterServer_ListThread(const uint32 nEpoch)
{
	std::unique_lock<std::mutex> lock(s_ListMutex);

	// The creator counted this thread as idle.
	for (;;)
	{
		s_ListWake.wait(lock, [nEpoch]
		{
			return nEpoch != s_nListEpoch || s_nListClaimed != s_nListRequested;
		});

		// Shut down; the state belongs to a later epoch now.
		if (nEpoch != s_nListEpoch)
			return;

		s_nListIdle--;
		const uint32 nGeneration = s_nListClaimed = s_nListRequested;
		const std::string svUrl = s_svListUrl;

		// A request that waited for a free thread can be past its deadline.
		MasterServer_ListExpire(std::chrono::steady_clock::now());

		if (s_nListAnswered != nGeneration)
		{
			lock.unlock();

			std::vector<MasterServerEntry_t> serverList;
			std::string svError;
			if (!MasterServer_FetchServerList(svUrl, serverList, svError))
				serverList.clear();

			lock.lock();

			if (nEpoch != s_nListEpoch)
				return;

			const auto now = std::chrono::steady_clock::now();

			if (nGeneration != s_nListRequested)
			{
				DevMsg(eDLL_T::ENGINE, "MasterServerClient: server list request %u was superseded by %u, answer dropped\n",
					nGeneration, s_nListRequested);
			}
			else if (s_nListAnswered == nGeneration)
			{
				DevMsg(eDLL_T::ENGINE, "MasterServerClient: server list request %u answered after its deadline, answer dropped\n",
					nGeneration);
			}
			else
			{
				MasterServer_ListPublish(std::move(serverList), std::move(svError), now);
			}
		}

		s_nListIdle++;
	}
}

//-----------------------------------------------------------------------------
// Purpose: starts the request (script thread)
// Input  : *pszUrl - delta_ms_url, read by the caller
//-----------------------------------------------------------------------------
void MasterServer_ListDispatch(const char* const pszUrl)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);

	s_ServerList.clear();
	s_svListError.clear();
	s_svListUrl = pszUrl ? pszUrl : "";
	s_ListRequestTime = std::chrono::steady_clock::now();
	s_nListRequested++;

	// A fetch can take until its timeouts, so a request must not queue behind
	// an older one: an idle thread takes it, else a new thread does, up to the
	// cap. Detached: a fetch in flight cannot be interrupted, and a thread
	// that outlives ListShutdown never touches the state again.
	if (s_nListIdle == 0 && s_nListThreads < MASTERSERVER_LIST_MAX_THREADS)
	{
		s_nListThreads++;
		s_nListIdle++;

		std::thread thread(&MasterServer_ListThread, s_nListEpoch);
		SetThreadDescription(thread.native_handle(), L"MasterServerList");
		thread.detach();
	}

	s_ListWake.notify_all();
}

//-----------------------------------------------------------------------------
// Purpose: retires the fetch threads (main thread, host shutdown)
//-----------------------------------------------------------------------------
void MasterServer_ListShutdown(void)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);

	// Idle threads wake and exit; a fetch in flight is not interrupted, its
	// thread exits when it finishes, without publishing, instead of stalling
	// the exit by up to the timeouts.
	s_nListEpoch++;
	s_nListThreads = 0;
	s_nListIdle = 0;
	s_ListWake.notify_all();
}

//-----------------------------------------------------------------------------
// Purpose: the answer of the newest request
// Output : false while it is pending
//-----------------------------------------------------------------------------
bool MasterServer_PollServerList(std::vector<MasterServerEntry_t>& serverList)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);

	MasterServer_ListExpire(std::chrono::steady_clock::now());

	if (s_nListAnswered != s_nListRequested)
		return false;

	serverList = s_ServerList;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: why the newest answered request has an empty list
// Output : empty when it succeeded, is pending, or no request was made
//-----------------------------------------------------------------------------
std::string MasterServer_GetServerListError(void)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);

	MasterServer_ListExpire(std::chrono::steady_clock::now());
	return s_nListAnswered == s_nListRequested ? s_svListError : std::string();
}

//-----------------------------------------------------------------------------
// Public API (networksystem/masterserver.h)
//-----------------------------------------------------------------------------
std::vector<MasterServerEntry_t> MasterServer_GetServerList(void)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);
	return s_ServerList;
}

bool MasterServer_FindServer(const std::string& svIp, const int nPort, MasterServerEntry_t& entry)
{
	std::lock_guard<std::mutex> lock(s_ListMutex);

	for (const MasterServerEntry_t& server : s_ServerList)
	{
		if (server.m_nPort == nPort && server.m_svIp == svIp)
		{
			entry = server;
			return true;
		}
	}

	return false;
}
