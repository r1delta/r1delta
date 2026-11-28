//=============================================================================//
//
// Purpose: Discord integration: the SDK worker thread, rich presence
//          updates, join invites, the Discord user id and the Discord login
//          to the master server.
//
// Threads: the SDK core and its callbacks live on the worker thread only.
// Script natives and console commands queue work for it; what the worker
// produces for the game (platform id, auth token, join command) is applied
// on the main thread from the host frame callback.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/host.h"
#include "engine/client/cl_main.h"
#include "networksystem/masterserver.h"
#include "networksystem/publicip.h"
#include "networksystem/p2p.h"
#include "discordsdk/discord.h"
#include "discordsdk/discord_invite.h"

#include <deque>
#include <random>
#include <tlhelp32.h>

// The SDK module, looked up next to r1delta.dll.
static const wchar_t DISCORD_SDK_DLL_NAME[] = L"discord_game_sdk.dll";

// Pause between two SDK callback runs.
constexpr int DISCORD_FRAME_INTERVAL_MS = 16;

typedef EDiscordResult(DISCORD_API* DiscordCreateFn)(DiscordVersion version, DiscordCreateParams* params, IDiscordCore** result);

enum class DiscordTaskType_t
{
	ACTIVITY,
	AUTH
};

struct DiscordTask_t
{
	DiscordTaskType_t m_Type;
	DiscordActivity m_Activity;   // ACTIVITY
	std::string m_svMasterUrl;    // AUTH: 'delta_ms_url' when the command ran
};

// Worker thread state. Heap-allocated so a process exit without Host_Shutdown
// (e.g. a fatal Error()) never calls ~std::thread on a joinable static object.
static std::thread* s_pWorkerThread = nullptr;
static std::atomic<bool> s_bStopWorker = false;
static std::atomic<bool> s_bRunning = false;
static std::atomic<long long> s_nCvarWaitMs = -1;
static IDiscordCore* s_pCore = nullptr; // Worker thread only.

static std::mutex s_TaskMutex;
static std::deque<DiscordTask_t> s_Tasks;

// Results for the main thread.
static std::mutex s_ResultMutex;
static bool s_bPlatformIdPending = false;
static uint64 s_nPlatformId = 0;
static std::string s_svJoinTarget;
static std::string s_svJoinCommand; // P2P join command ("disconnect;delta_connect ...").
static std::string s_svPublicIp; // Empty until looked up, or when the lookup failed.

//-----------------------------------------------------------------------------
// Purpose: true once the SDK core exists
//-----------------------------------------------------------------------------
bool Discord_IsRunning()
{
	return s_bRunning;
}

//-----------------------------------------------------------------------------
// Purpose: queues an activity update for the worker thread
//-----------------------------------------------------------------------------
void Discord_UpdateActivity(const DiscordActivity& activity)
{
	if (!s_bRunning)
		return;

	std::lock_guard<std::mutex> lock(s_TaskMutex);
	s_Tasks.push_back(DiscordTask_t{ DiscordTaskType_t::ACTIVITY, activity, std::string() });
}

//-----------------------------------------------------------------------------
// Purpose: public IPv4 address looked up by the worker thread
//-----------------------------------------------------------------------------
std::string Discord_GetPublicIP()
{
	std::lock_guard<std::mutex> lock(s_ResultMutex);
	return s_svPublicIp;
}

//-----------------------------------------------------------------------------
// Purpose: whether a Discord client process runs on this machine
//-----------------------------------------------------------------------------
static bool Discord_IsClientProcessRunning()
{
	const HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

	if (hSnapshot == INVALID_HANDLE_VALUE)
		return false;

	PROCESSENTRY32W entry;
	entry.dwSize = sizeof(entry);

	bool bFound = false;

	for (BOOL bMore = Process32FirstW(hSnapshot, &entry); bMore && !bFound; bMore = Process32NextW(hSnapshot, &entry))
	{
		bFound = _wcsicmp(entry.szExeFile, L"discord.exe") == 0 ||
			_wcsicmp(entry.szExeFile, L"discordcanary.exe") == 0 ||
			_wcsicmp(entry.szExeFile, L"discordptb.exe") == 0;
	}

	CloseHandle(hSnapshot);
	return bFound;
}

//-----------------------------------------------------------------------------
// SDK callbacks (worker thread)
//-----------------------------------------------------------------------------
static void DISCORD_CALLBACK Discord_OnActivityJoin(void* /*pEventData*/, const char* pszSecret)
{
	// Every secret form the P2P layer issues (server address, EOS address,
	// r1di1 overlay invite) joins through delta_connect.
	std::string svCommand;
	if (P2P_GetInviteCommand(pszSecret, svCommand))
	{
		std::lock_guard<std::mutex> lock(s_ResultMutex);
		s_svJoinCommand = svCommand;
		return;
	}

	std::string svTarget;

	if (!Discord_ParseServerTarget(pszSecret, svTarget))
	{
		Msg(eDLL_T::CLIENT, "Discord: Invalid join secret.\n");
		return;
	}

	std::lock_guard<std::mutex> lock(s_ResultMutex);
	s_svJoinTarget = svTarget;
}

static void DISCORD_CALLBACK Discord_OnActivitySpectate(void* /*pEventData*/, const char* /*pszSecret*/)
{
}

static void DISCORD_CALLBACK Discord_OnActivityJoinRequest(void* /*pEventData*/, DiscordUser* pUser)
{
	Msg(eDLL_T::CLIENT, "Discord: Join request from %s\n", pUser->username);
}

static void DISCORD_CALLBACK Discord_OnActivityInvite(void* /*pEventData*/, EDiscordActivityActionType /*type*/, DiscordUser* pUser, DiscordActivity* /*pActivity*/)
{
	Msg(eDLL_T::CLIENT, "Discord: Invite %s\n", pUser->username);
}

static void DISCORD_CALLBACK Discord_OnCurrentUserUpdate(void* /*pEventData*/)
{
	IDiscordUserManager* const pUsers = s_pCore->get_user_manager(s_pCore);

	DiscordUser user;
	const EDiscordResult result = pUsers->get_current_user(pUsers, &user);

	uint64 nId;

	if (result == DiscordResult_Ok)
	{
		nId = static_cast<uint64>(user.id);
	}
	else
	{
		Msg(eDLL_T::CLIENT, "Discord: Failed to get current user %d \n", static_cast<int>(result));
		nId = std::random_device()();
	}

	std::lock_guard<std::mutex> lock(s_ResultMutex);
	s_nPlatformId = nId;
	s_bPlatformIdPending = true;
}

static void DISCORD_CALLBACK Discord_OnActivityUpdated(void* /*pCallbackData*/, EDiscordResult result)
{
	if (result != DiscordResult_Ok)
		Msg(eDLL_T::CLIENT, "Discord: Failed to update activity: %d\n", static_cast<int>(result));
}

//-----------------------------------------------------------------------------
// Purpose: hands the Discord OAuth2 token to the master server client
//-----------------------------------------------------------------------------
static void DISCORD_CALLBACK Discord_OnOAuth2Token(void* pCallbackData, EDiscordResult result, DiscordOAuth2Token* pToken)
{
	std::unique_ptr<std::string> pMasterUrl(static_cast<std::string*>(pCallbackData));

	if (result != DiscordResult_Ok)
	{
		Msg(eDLL_T::CLIENT, "Discord: Failed to auth: %d\n", static_cast<int>(result));
		return;
	}

	MasterServer_AuthenticateDiscord(*pMasterUrl, pToken->access_token);
}

//-----------------------------------------------------------------------------
// Purpose: runs the queued tasks on the worker thread
//-----------------------------------------------------------------------------
static void Discord_RunTasks()
{
	for (;;)
	{
		DiscordTask_t task;
		{
			std::lock_guard<std::mutex> lock(s_TaskMutex);

			if (s_Tasks.empty())
				return;

			task = std::move(s_Tasks.front());
			s_Tasks.pop_front();
		}

		switch (task.m_Type)
		{
		case DiscordTaskType_t::ACTIVITY:
		{
			IDiscordActivityManager* const pActivities = s_pCore->get_activity_manager(s_pCore);
			pActivities->update_activity(pActivities, &task.m_Activity, nullptr, &Discord_OnActivityUpdated);
			break;
		}
		case DiscordTaskType_t::AUTH:
		{
			IDiscordApplicationManager* const pApplication = s_pCore->get_application_manager(s_pCore);
			pApplication->get_oauth2_token(pApplication, new std::string(task.m_svMasterUrl), &Discord_OnOAuth2Token);
			break;
		}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: worker thread: creates the SDK core and runs its callbacks
//-----------------------------------------------------------------------------
static void Discord_WorkerThread(DiscordCreateFn pfnDiscordCreate)
{
	SetThreadDescription(GetCurrentThread(), L"DiscordThread");

	// Started after the engine initialized: the cvar system is up.
	s_nCvarWaitMs = 0;

	// The address a hosted server advertises in its join secret. The lookup
	// blocks, so it runs here and never on the main thread.
	const std::string svPublicIp = NET_GetPublicIPv4();
	{
		std::lock_guard<std::mutex> lock(s_ResultMutex);
		s_svPublicIp = svPublicIp == "0.0.0.0" ? std::string() : svPublicIp;
	}

	if (s_bStopWorker)
		return;

	static IDiscordActivityEvents s_ActivityEvents = {
		&Discord_OnActivityJoin, &Discord_OnActivitySpectate, &Discord_OnActivityJoinRequest, &Discord_OnActivityInvite };
	static IDiscordUserEvents s_UserEvents = { &Discord_OnCurrentUserUpdate };

	DiscordCreateParams params;
	DiscordCreateParamsSetDefault(&params);
	params.client_id = DISCORD_APPLICATION_ID;
	params.flags = DiscordCreateFlags_NoRequireDiscord;
	params.activity_events = &s_ActivityEvents;
	params.user_events = &s_UserEvents;

	const EDiscordResult result = pfnDiscordCreate(DISCORD_VERSION, &params, &s_pCore);

	if (!Discord_IsClientProcessRunning())
		Msg(eDLL_T::CLIENT, "Discord: Discord not running.\n");

	if (result != DiscordResult_Ok || !s_pCore)
	{
		s_pCore = nullptr;
		return;
	}

	s_bRunning = true;
	Msg(eDLL_T::CLIENT, "Discord: Core created successfully\n");

	while (!s_bStopWorker)
	{
		s_pCore->run_callbacks(s_pCore);
		Discord_RunTasks();
		std::this_thread::sleep_for(std::chrono::milliseconds(DISCORD_FRAME_INTERVAL_MS));
	}

	s_bRunning = false;
	s_pCore->destroy(s_pCore);
	s_pCore = nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: loads the SDK and starts the worker thread
//-----------------------------------------------------------------------------
static void Discord_Init()
{
	wchar_t wszPath[MAX_PATH];
	const DWORD nLength = GetModuleFileNameW(reinterpret_cast<HMODULE>(g_SDKDll.GetModuleBase()), wszPath, MAX_PATH);

	if (nLength == 0 || nLength >= MAX_PATH)
		return;

	std::wstring svPath(wszPath, nLength);
	svPath.resize(svPath.find_last_of(L"\\/") + 1);
	svPath += DISCORD_SDK_DLL_NAME;

	const HMODULE hSdk = LoadLibraryExW(svPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (!hSdk)
	{
		Msg(eDLL_T::CLIENT, "Discord: %ls not found next to %ls; Discord integration disabled\n", DISCORD_SDK_DLL_NAME, MAIN_WORKER_DLL_W);
		return;
	}

	const DiscordCreateFn pfnDiscordCreate = reinterpret_cast<DiscordCreateFn>(GetProcAddress(hSdk, "DiscordCreate"));

	if (!pfnDiscordCreate)
	{
		Warning(eDLL_T::CLIENT, "Discord: %ls does not export DiscordCreate; Discord integration disabled\n", DISCORD_SDK_DLL_NAME);
		return;
	}

	s_bStopWorker = false;
	s_pWorkerThread = new std::thread(&Discord_WorkerThread, pfnDiscordCreate);
}

//-----------------------------------------------------------------------------
// Purpose: stops the worker thread before the engine shuts down
//-----------------------------------------------------------------------------
static void Discord_Shutdown()
{
	if (!s_pWorkerThread)
		return;

	s_bStopWorker = true;
	if (s_pWorkerThread->joinable())
		s_pWorkerThread->join();

	delete s_pWorkerThread;
	s_pWorkerThread = nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: applies what the worker thread produced (main thread)
//-----------------------------------------------------------------------------
static void Discord_Frame(double /*flRealTime*/)
{
	bool bPlatformIdPending;
	uint64 nPlatformId;
	std::string svJoinTarget;
	std::string svJoinCommand;
	{
		std::lock_guard<std::mutex> lock(s_ResultMutex);

		bPlatformIdPending = s_bPlatformIdPending;
		nPlatformId = s_nPlatformId;
		svJoinTarget.swap(s_svJoinTarget);
		svJoinCommand.swap(s_svJoinCommand);

		s_bPlatformIdPending = false;
	}

	if (bPlatformIdPending)
		CL_SetPlatformUserId(nPlatformId);

	if (!svJoinTarget.empty())
	{
		const std::string svCommand = "connect " + svJoinTarget + "\n";
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, svCommand.c_str());
	}

	if (!svJoinCommand.empty())
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, svJoinCommand.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: requests a Discord OAuth2 token and exchanges it for a master
//          server token
//-----------------------------------------------------------------------------
static void Discord_StartAuth_f(const CCommand& args)
{
	if (!s_bRunning)
	{
		Msg(eDLL_T::CLIENT, "Discord: Discord is not running\n");
		return;
	}

	if (args.ArgC() != 1)
	{
		Warning(eDLL_T::CLIENT, "Usage: delta_start_discord_auth\n");
		return;
	}

	const ConVar* const pMasterUrl = g_pCVar->FindVar("delta_ms_url");

	if (!pMasterUrl)
	{
		Warning(eDLL_T::CLIENT, "Discord: delta_ms_url is missing; cannot authenticate\n");
		return;
	}

	DiscordTask_t task{ DiscordTaskType_t::AUTH, DiscordActivity(), pMasterUrl->GetString() };

	std::lock_guard<std::mutex> lock(s_TaskMutex);
	s_Tasks.push_back(std::move(task));
}

//-----------------------------------------------------------------------------
// Purpose: prints the state of the Discord integration
//-----------------------------------------------------------------------------
static void Discord_Status_f(const CCommand& /*args*/)
{
	const bool bCvarReady = ConVar_IsRegistered();
	const char* pszPlatformId = "unavailable (cvar interface not ready)";

	if (bCvarReady)
	{
		const ConVar* const pPlatformId = g_pCVar->FindVar("platform_user_id");
		pszPlatformId = pPlatformId ? pPlatformId->GetString() : "(convar missing)";
	}

	bool bPending;
	{
		std::lock_guard<std::mutex> lock(s_ResultMutex);
		bPending = s_bPlatformIdPending;
	}

	Msg(eDLL_T::CLIENT, "R1Delta discord: running=%d cvarReady=%d waitedMs=%lld pending=%d platform_user_id=%s\n",
		s_bRunning ? 1 : 0, bCvarReady ? 1 : 0, s_nCvarWaitMs.load(), bPending ? 1 : 0, pszPlatformId);
}

static ConCommand delta_start_discord_auth("delta_start_discord_auth", Discord_StartAuth_f, "Starts the discord auth process", FCVAR_NONE);
static ConCommand r1delta_discord_status("r1delta_discord_status", Discord_Status_f, "Report the Discord integration state (cvar gate, platform_user_id)", FCVAR_NONE);


ON_DLL_LOAD_CLIENT("engine.dll", VDiscordPatches, [](CModule&)
{
	Host_AddInitCallback(&Discord_Init);
	Host_AddShutdownCallback(&Discord_Shutdown);
	Host_AddFrameCallback(&Discord_Frame);
});
