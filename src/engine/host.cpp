//=============================================================================//
//
// Purpose: Host init, shutdown and frame callbacks for SDK systems.
//
// The engine's Host_Init, Host_Shutdown and _Host_RunFrame are hooked once
// here; SDK systems register plain callbacks instead of hooking them again.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/host.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "filesystem/vpkmount.h"
#include "engine/baseclientstate.h"
#include "mcp/server.h"
#include "filesystem/basefilesystem.h"
#include "engine/zone.h"
#include "game/server/ai_maxnodes.h"
#include "materialsystem/shaderapidx11/gfx_textures.h"
#include <algorithm>
#include <chrono>
#include "common/netmessages.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/sound_script_check.h"
#include "security/guard.h"
#include "game/shared/persistentdata.h"
#include "geforce/gpu_latency.h"
#include "geforce/reflex.h"
#include "tier0/icommandline.h"
#include "tier0/threadtools.h"
#include "engine/audio/sound_main_client.h"
#include "codecs/sound_device.h"
#include "codecs/sound_stream.h"
#include "engine/host_transition_trace.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/titan_insignia.h"
#include "game/shared/movement/movement_runtime.h"
#include "engine/baseserver.h"
#include "game/server/dynamic_weapons_server.h"
#include "game/shared/dynamic_weapons.h"
static CMemory g_pHostFrameTimeFloor;
static CMemory g_pHostFrameTimeUnscaledFloor;
// The signon NET_SetConVar native caller is the only extensible userinfo list.
static CMemory g_SignonUserInfoCallReturn;

static bool s_bHostInitialized = false;

ON_DLL_LOAD_RELIESON("engine.dll", VHostMcpInit, (VSecConnectionlessClientBindings, VBaseServerSplitScreenBindings, VP2PPatches), [](CModule&)
{
	MCPServer::Init();
});

//-----------------------------------------------------------------------------
// Purpose: callback lists; function-local so static initializers in other
//          translation units can register before this one is initialized
//-----------------------------------------------------------------------------
static std::vector<HostCallback_t>& Host_InitCallbacks()
{
	static std::vector<HostCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<HostCallback_t>& Host_ShutdownCallbacks()
{
	static std::vector<HostCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<HostCallback_t>& Host_PostShutdownCallbacks()
{
	static std::vector<HostCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<HostFrameCallback_t>& Host_FrameCallbacks()
{
	static std::vector<HostFrameCallback_t> s_Callbacks;
	return s_Callbacks;
}

void Host_AddFrameCallback(const HostFrameCallback_t pCallback)
{
	Assert(pCallback);
	Host_FrameCallbacks().push_back(pCallback);
}

void Host_AddInitCallback(const HostCallback_t pCallback)
{
	Assert(pCallback);
	Host_InitCallbacks().push_back(pCallback);
}

void Host_AddShutdownCallback(const HostCallback_t pCallback)
{
	Assert(pCallback);
	Host_ShutdownCallbacks().push_back(pCallback);
}

void Host_AddPostShutdownCallback(const HostCallback_t pCallback)
{
	Assert(pCallback);
	Host_PostShutdownCallbacks().push_back(pCallback);
}

bool Host_IsInitialized()
{
	return s_bHostInitialized;
}


//-----------------------------------------------------------------------------
// Purpose: runs the engine's Host_Init, then the SDK init callbacks
//-----------------------------------------------------------------------------
DECLARE_HOOK(Host_Init, "engine.dll + 0x182F80 : 88 4C 24 08 53 55 56 57 41 56 48 81 EC 70 01 00 00",
	[](auto& hook, bool bDedicated) -> void
{
	hook.Original(bDedicated);

	s_bHostInitialized = true;

	// Index loop: a callback may register more callbacks.
	for (size_t i = 0; i < Host_InitCallbacks().size(); i++)
		Host_InitCallbacks()[i]();
});

//-----------------------------------------------------------------------------
// Purpose: runs the SDK shutdown callbacks, then the engine's Host_Shutdown
//-----------------------------------------------------------------------------
DECLARE_HOOK(Host_Shutdown, "engine.dll + 0x184A60 : 48 83 EC 28 80 3D ?? ?? ?? ?? 00 0F 85 88 06 00 00",
	[](auto& hook) -> void
{
	HostTransition_ProfileMark("host-shutdown-begin");
	const bool bWasInitialized = s_bHostInitialized;
	if (s_bHostInitialized)
	{
		for (size_t i = 0; i < Host_ShutdownCallbacks().size(); i++)
			Host_ShutdownCallbacks()[i]();

		s_bHostInitialized = false;
	}

	hook.Original();

	if (bWasInitialized)
	{
		for (size_t i = 0; i < Host_PostShutdownCallbacks().size(); i++)
			Host_PostShutdownCallbacks()[i]();
	}
	HostTransition_ProfileMark("host-shutdown-end");
});

//-----------------------------------------------------------------------------
// Purpose: runs the SDK frame callbacks, then the engine's frame
//-----------------------------------------------------------------------------
DECLARE_HOOK(_Host_RunFrame, "engine.dll + 0x1817C0 : 48 8B C4 F3 0F 11 40 08 57 41 54 41 55 41 56 41 57",
	[](auto& hook, float flTime) -> void
{
	if (s_bHostInitialized && !Host_FrameCallbacks().empty())
	{
		const double flRealTime = Plat_FloatTime();

		for (size_t i = 0; i < Host_FrameCallbacks().size(); i++)
			Host_FrameCallbacks()[i](flRealTime);
	}

	hook.Original(flTime);
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VHostFrameTimeBindings, [](CModule&)
{
	// maxsd xmm2, [0.001]; cvtpd2ps xmm1, xmm2
	g_pHostFrameTimeFloor = Module_CheckedRVA(g_EngineDll, 0x17F871, "F2 0F 5F 15 37 79 42 00 66 0F 5A CA");
	// maxsd xmm1, [0.001]; cvtpd2ps xmm3, xmm1
	g_pHostFrameTimeUnscaledFloor = Module_CheckedRVA(g_EngineDll, 0x17F8BB, "F2 0F 5F 0D ED 78 42 00 66 0F 5A D9");

	LogVarAdr("g_pHostFrameTimeFloor", g_pHostFrameTimeFloor);
	LogVarAdr("g_pHostFrameTimeUnscaledFloor", g_pHostFrameTimeUnscaledFloor);
});

ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VHostFrameTimePatches, VHostFrameTimeBindings, [](CModule&)
{
	// Each 'maxsd reg, [0.001]' raised a frame shorter than 1 ms to 1 ms, so
	// above 1000 fps the game clock ran ahead of real time. The preceding
	// 'minsd reg, [0.1]' and the 'cvtpd2ps' that consumes the register stay,
	// so only the lower bound goes. 8-byte nop (nop dword [rax+rax+0]).
	g_pHostFrameTimeFloor.Patch({ 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 });
	g_pHostFrameTimeUnscaledFloor.Patch({ 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 });

	OutputDebugStringA("[r1delta_timing] removed the 1 ms Host_AccumulateTime floor\n");
});
static ConVar fs_prefetch_threads("fs_prefetch_threads", "-1", FCVAR_RELEASE,
	"Worker threads that decode a map's packed content ahead of the load (0 = off, -1 = hardware threads - 2, at most 8)");
static ConVar fs_prefetch_cache_mb("fs_prefetch_cache_mb", "512", FCVAR_RELEASE,
	"Most decoded content in MB the map load prefetch holds before the game takes it");
static ConVar fs_prefetch_verify("fs_prefetch_verify", "0", FCVAR_RELEASE,
	"Check mode: decode every prefetched chunk again when the game takes it and count differences (slow)");

constexpr int PREFETCH_AUTO_THREADS = -1;
constexpr unsigned int PREFETCH_RESERVED_THREADS = 2;
constexpr unsigned int PREFETCH_MAX_THREADS = 8;
constexpr size_t PREFETCH_MIN_CACHE_MB = 16;
constexpr size_t BYTES_PER_MB = 1024 * 1024;

// A client load that does not reach the full signon state within this time
// (a failed connect, a stuck load) ends the bracket without storing its list.
constexpr double LEVELLOAD_TIMEOUT_SECONDS = 300.0;

static bool s_bLevelLoading = false;
static std::chrono::steady_clock::time_point s_LevelLoadStart;
static double s_flBeginRealTime = -1.0;
static char s_szLevel[MAX_PATH];

//-----------------------------------------------------------------------------
// Purpose: worker count from the convar
//-----------------------------------------------------------------------------
static size_t LevelLoad_ThreadCount()
{
	const int nThreads = fs_prefetch_threads.GetInt();

	if (nThreads != PREFETCH_AUTO_THREADS)
		return static_cast<size_t>(std::clamp(nThreads, 0, static_cast<int>(PREFETCH_MAX_THREADS)));

	const unsigned int nHardware = std::thread::hardware_concurrency();
	return nHardware > PREFETCH_RESERVED_THREADS ? Min(nHardware - PREFETCH_RESERVED_THREADS, PREFETCH_MAX_THREADS) : 1;
}

//-----------------------------------------------------------------------------
// Purpose: ends the bracket and reports what the prefetch did
//-----------------------------------------------------------------------------
static void LevelLoad_End(const bool bStore, const char* const pszReason)
{
	if (!s_bLevelLoading)
		return;

	s_bLevelLoading = false;

	VPKPrefetchStats_t stats;
	if (VPKMount_EndLevelLoad(bStore, stats))
	{
		const double flSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_LevelLoadStart).count();
		Msg(eDLL_T::FS, "Map load prefetch '%s' (%s, %.2f s): %zu chunks listed, %zu taken from workers (%zu waited %.1f ms), "
			"%zu decoded by the game, %zu unused, %.0f MB decoded ahead; %zu chunks recorded%s\n",
			s_szLevel, pszReason, flSeconds, stats.m_nListed, stats.m_nTaken, stats.m_nWaited,
			static_cast<double>(stats.m_nWaitMicroseconds) / 1000.0, stats.m_nMissed, stats.m_nDropped,
			static_cast<double>(stats.m_nWorkerDecodedBytes) / BYTES_PER_MB, stats.m_nRecorded,
			stats.m_bStored ? ", stored for the next load" : "");

		if (fs_prefetch_verify.GetBool())
		{
			Msg(eDLL_T::FS, "Map load prefetch check: %zu worker results compared with the game's own decode, %zu differ\n",
				stats.m_nVerified, stats.m_nVerifyMismatches);
		}
	}

	HostTransition_ProfileMapEnd(s_szLevel, pszReason);
}

//-----------------------------------------------------------------------------
// Purpose: client: the load is over once the local client is fully connected
//-----------------------------------------------------------------------------
static void LevelLoad_Frame(double flRealTime)
{
	if (!s_bLevelLoading)
		return;

	// The frame that started the load is still running its Host_NewGame.
	if (s_flBeginRealTime < 0.0)
		s_flBeginRealTime = flRealTime;

	if (g_pClientState->GetSignonState() == SIGNONSTATE::SIGNONSTATE_FULL)
	{
		HostTransition_ProfileMark("client-signon-full");
		LevelLoad_End(true, "client fully connected");
	}
	else if (flRealTime - s_flBeginRealTime > LEVELLOAD_TIMEOUT_SECONDS)
		LevelLoad_End(false, "timed out");
}

//-----------------------------------------------------------------------------
// Purpose: a quit during a load (or before the client was fully connected)
//          stops and joins the prefetch workers while the process still runs;
//          left to the static destructors at process exit, the joinable
//          worker threads of the session call std::terminate
//-----------------------------------------------------------------------------
static void LevelLoad_HostShutdown()
{
	LevelLoad_End(false, "host shutdown");
}

constexpr int64 MAPREQ_MAX_FILE_BYTES = 64 * 1024;
constexpr long long MAPREQ_BYTES_PER_MIB = 1024 * 1024;
constexpr long long MAPREQ_STATIC_PROP_LIMIT = 40960; // engine.dll 0x1BD2DE: "Too many static props"
constexpr long long MAPREQ_WIDE_STATIC_PROP_LIMIT = 500000; // wide_staticprops_core.h: WPROPS_MAX_PROPS
constexpr long long MAPREQ_WORLD_MAX_LIMIT = 65536;  // src/game/shared/world_bounds.cpp: [-32768, +65536]

//-----------------------------------------------------------------------------
// Purpose: the hunk reservation Memory_Init will use (the patched immediate)
//-----------------------------------------------------------------------------
static long long Host_MapRequirementsHunkMiB()
{
	if (!g_pHunkMemoryStackMaxSize)
		return HUNK_MEMORY_STACK_MAX_SIZE_STOCK / MAPREQ_BYTES_PER_MIB;

	uint32 nBytes = 0;
	memcpy(&nBytes, g_pHunkMemoryStackMaxSize.RCast<const void*>(), sizeof(nBytes));
	return nBytes / MAPREQ_BYTES_PER_MIB;
}

//-----------------------------------------------------------------------------
// Purpose: reads the requirement file of a map; empty when it has none
//-----------------------------------------------------------------------------
static bool Host_ReadMapRequirements(const char* pszMapName, std::string& svText)
{
	if (!g_pFullFileSystem)
		return false;

	char szPath[MAX_PATH];
	snprintf(szPath, sizeof(szPath), "maps/%s_r1delta.txt", pszMapName);

	IFileHandle* const pFile = g_pFullFileSystem->OpenEx(szPath, "rb", 0, "GAME", nullptr);
	if (!pFile)
		return false;

	const int64 nSize = pFile->Size();
	if (nSize > 0 && nSize <= MAPREQ_MAX_FILE_BYTES)
	{
		svText.resize(static_cast<size_t>(nSize));
		svText.resize(static_cast<size_t>(Max<int64>(pFile->Read(svText.data(), nSize, nSize), 0)));
	}

	g_pFullFileSystem->Close(pFile);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: checks a map's requirement file against this build
//-----------------------------------------------------------------------------
static bool Host_CheckMapRequirements(const char* pszMapName)
{
	if (!pszMapName || !pszMapName[0])
		return true;

	std::string svMap(pszMapName);
	if (svMap.size() > 4 && _stricmp(svMap.c_str() + svMap.size() - 4, ".bsp") == 0)
		svMap.resize(svMap.size() - 4);

	std::string svText;
	if (!Host_ReadMapRequirements(svMap.c_str(), svText))
		return true;

	// "key" "value" pairs inside the one block
	bool bOk = true;
	size_t nPos = 0;
	std::vector<std::string> vecTokens;

	while ((nPos = svText.find('"', nPos)) != std::string::npos)
	{
		const size_t nEnd = svText.find('"', nPos + 1);
		if (nEnd == std::string::npos)
			break;

		vecTokens.emplace_back(svText.substr(nPos + 1, nEnd - nPos - 1));
		nPos = nEnd + 1;
	}

	// token 0 is the block name
	for (size_t i = 1; i + 1 < vecTokens.size(); i += 2)
	{
		const std::string& svKey = vecTokens[i];
		const long long nValue = atoll(vecTokens[i + 1].c_str());

		if (svKey == "map" || svKey == "static_props")
		{
			if (svKey == "static_props" && nValue > MAPREQ_STATIC_PROP_LIMIT)
			{
				Warning(eDLL_T::ENGINE, "Map %s has %lld static props; the engine loads at most %lld.\n",
					svMap.c_str(), nValue, MAPREQ_STATIC_PROP_LIMIT);
				bOk = false;
			}
		}
		else if (svKey == "hunk_mib")
		{
			if (nValue > Host_MapRequirementsHunkMiB())
			{
				Warning(eDLL_T::ENGINE, "Map %s needs a %lld MiB engine hunk; this build reserves %lld MiB.\n",
					svMap.c_str(), nValue, Host_MapRequirementsHunkMiB());
				bOk = false;
			}
		}
		else if (svKey == "ai_nodes")
		{
			if (nValue > AI_MAX_NODES)
			{
				Warning(eDLL_T::ENGINE, "Map %s has %lld AI path nodes; this build accepts at most %d.\n",
					svMap.c_str(), nValue, AI_MAX_NODES);
				bOk = false;
			}
		}
		else if (svKey == "rtl_wide_lists")
		{
			if (nValue > RTL_MAX_LIGHT_VALUE)
			{
				Warning(eDLL_T::ENGINE, "Map %s lists real-time light slot %lld; the GPU light table ends at %u.\n",
					svMap.c_str(), nValue, RTL_MAX_LIGHT_VALUE);
				bOk = false;
			}
		}
		else if (svKey == "wide_static_props")
		{
			if (nValue > MAPREQ_WIDE_STATIC_PROP_LIMIT)
			{
				Warning(eDLL_T::ENGINE, "Map %s has %lld wide static props; this build supports at most %lld.\n",
					svMap.c_str(), nValue, MAPREQ_WIDE_STATIC_PROP_LIMIT);
				bOk = false;
			}
		}
		else if (svKey == "world_max")
		{
			if (nValue > MAPREQ_WORLD_MAX_LIMIT)
			{
				Warning(eDLL_T::ENGINE, "Map %s needs world coordinates up to %lld; this build supports at most %lld.\n",
					svMap.c_str(), nValue, MAPREQ_WORLD_MAX_LIMIT);
				bOk = false;
			}
		}
		else
		{
			Warning(eDLL_T::ENGINE, "Map %s needs the engine feature '%s', which this build does not provide.\n",
				svMap.c_str(), svKey.c_str());
			bOk = false;
		}
	}

	if (!bOk)
		Warning(eDLL_T::ENGINE, "Map %s was not loaded: update R1Delta (maps/%s_r1delta.txt lists what it needs).\n",
			svMap.c_str(), svMap.c_str());

	return bOk;
}

//-----------------------------------------------------------------------------
// Purpose: brackets the engine's new game
//-----------------------------------------------------------------------------
DECLARE_HOOK(Host_NewGame, "engine.dll + 0x1841A0 : 48 8B C4 41 56 48 81 EC F0 04 00 00 48 C7 44 24 40 FE FF FF FF",
	[](auto& hook, char* pszMapName, bool bLoadGame, bool bBackgroundLevel, bool bSplitScreenConnect,
		const char* pszOldMap, const char* pszLandmark) -> bool
{
	char szEvent[MAX_PATH + 32];
	snprintf(szEvent, sizeof(szEvent), "Host_NewGame(%s)", pszMapName ? pszMapName : "");
	HostTransition_LogCaller(eDLL_T::ENGINE, szEvent);

	// a packaged converted map that needs engine features this build lacks is refused before the load starts
	if (!Host_CheckMapRequirements(pszMapName))
		return false;

	if (pszMapName && pszMapName[0] && !Dlc_CheckLocalMapLoad(pszMapName))
		return false;

	// Validate the weapon manifest before tearing down the current map; actual
	// ServerClass unlinking/renumbering runs inside SpawnServer right after
	// CGameServer::Clear() via DynamicWeapons_PostServerClearSync.
	if (!DynamicWeapons_ValidateServerRoster())
		return false;

	if (!IsDedicated())
		DynamicWeapons_PublishRosterToken();

	LevelLoad_End(false, "superseded");

	if (pszMapName && pszMapName[0])
	{
		HostTransition_ProfileMapStart(pszMapName);

		// The level name without a '.bsp' suffix names its chunk list.
		snprintf(s_szLevel, sizeof(s_szLevel), "%s", pszMapName);
		const size_t nLength = strlen(s_szLevel);
		if (nLength > 4 && _stricmp(s_szLevel + nLength - 4, ".bsp") == 0)
			s_szLevel[nLength - 4] = '\0';

		const size_t nBudget = Max(static_cast<size_t>(Max(fs_prefetch_cache_mb.GetInt(), 0)), PREFETCH_MIN_CACHE_MB) * BYTES_PER_MB;
		VPKMount_BeginLevelLoad(s_szLevel, LevelLoad_ThreadCount(), nBudget, fs_prefetch_verify.GetBool());
		s_bLevelLoading = true;
		s_LevelLoadStart = std::chrono::steady_clock::now();
		s_flBeginRealTime = -1.0;
		HostTransition_ProfileMark("vpk-prefetch-begin");
	}

	const bool bResult = hook.Original(pszMapName, bLoadGame, bBackgroundLevel, bSplitScreenConnect, pszOldMap, pszLandmark);

	if (!bResult)
		LevelLoad_End(false, "load failed");
	else if (IsDedicated())
		LevelLoad_End(true, "map loaded");

	return bResult;
});


ON_DLL_LOAD("engine.dll", VHostLevelLoadPatches, [](CModule&)
{
	{
		Host_AddShutdownCallback(&LevelLoad_HostShutdown);
		Host_AddFrameCallback(&HostTransition_ProfileFrame);

		if (!IsDedicated())
			Host_AddFrameCallback(&LevelLoad_Frame);
	}
});

ON_DLL_LOAD("engine.dll", VDlcOwnershipCallbacks, [](CModule&)
{
	Host_AddInitCallback(&Dlc_OnHostInit);
	Host_AddFrameCallback([](double) { Dlc_ServerFrame(); });
});

// Host_Init queues this string after bringing up the native subsystems.
static constexpr char s_szDedicatedStartupCfgExec[] = "exec startup_dedi_retail.cfg\n";
static constexpr size_t HOST_INIT_STARTUP_CFG_CAPACITY = 32;
static_assert(sizeof(s_szDedicatedStartupCfgExec) <= HOST_INIT_STARTUP_CFG_CAPACITY);
static CMemory s_pszHostInitStartupCfg;

ON_DLL_LOAD("engine.dll", VHostDedicatedBindings, [](CModule&)
{
	g_pflHostTickInterval = g_EngineDll.Offset(0x6D8C08).RCast<float*>();
	s_pszHostInitStartupCfg = Module_CheckedRVA(g_EngineDll, 0x566290,
		"65 78 65 63 20 73 74 61 72 74 75 70 5F 72 65 74 61 69 6C 2E 63 66 67 0A 00 00 00 00 00 00 00 00");
	LogVarAdr("g_pflHostTickInterval", g_pflHostTickInterval);
	LogVarAdr("g_pszHostInitStartupCfg", s_pszHostInitStartupCfg);
});

ON_DLL_LOAD_DEDI_RELIESON("engine.dll", VHostDedicatedPatches, VHostDedicatedBindings, [](CModule&)
{
	s_pszHostInitStartupCfg.Patch(vector<uint8>(s_szDedicatedStartupCfgExec,
		s_szDedicatedStartupCfgExec + sizeof(s_szDedicatedStartupCfgExec)));
});

ON_DLL_LOAD("engine.dll", VHostErrorBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x17ECC0, "48 89 4C 24 08 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 57 48 81").GetPtr(v_Host_Error);
	LogFunAdr("Host_Error", v_Host_Error);
});

ON_DLL_LOAD("engine.dll", VHostUserInfoBindings, [](CModule&)
{
	g_SignonUserInfoCallReturn = Module_CheckedRVA(g_EngineDll, 0xA6EAD, "48 8B 4E 20 48 8B 01 45 33 C9");
});

// The connect packet uses a one-byte count without an SDK writer; append only
// to the later signon NET_SetConVar list, whose native caller is checked.
DECLARE_HOOK(Host_BuildUserInfoUpdateMessage, "engine.dll + 0x17FC60 : 48 8B C4 56 57 41 54 41 56 41 57 48 81 EC 40 02 00 00 48 C7 44 24 20 FE",
	[](auto& hook, int nSlot, CUtlVector<NET_SetConVar::cvar_t>* pConVars) -> void
{
	if (!IsDedicated())
	{
		SoundScriptCheck_ClientConnecting();
		TitanInsignia_ClientConnecting();
	}

	hook.Original(nSlot, pConVars);

	if (IsDedicated() || reinterpret_cast<uintp>(hook.ReturnAddress()) != g_SignonUserInfoCallReturn.GetPtr())
		return;

	Movement_ResetConnection();

	std::vector<NET_SetConVar::cvar_t> entries;
	PData_ClientCollectSignonEntries(entries);

	for (const NET_SetConVar::cvar_t& entry : entries)
		pConVars->AddToTail(entry);
});

// Block TFO's embedded Respawn telemetry (r1-pc-stats*.stryder.respawn.com:8125)
// from resolving DNS or sending UDP stats packets (SEC-26).
DECLARE_HOOK(StatsHostname_Resolve,
	"engine.dll + 0x182680 : 40 53 48 83 EC 20 44 8B 0D 4B EE 53 00 48 8D 1D 24 DA 3A 00 4C 8B 15 55",
	[](auto& hook) -> const char*
{
	if (Sec_GuardDisabled("stats_telemetry"))
		return hook.Original();
	return nullptr;
});

// Block CVE-2019-1552 / CVE-2019-5443: TFO engine.dll ships dead OpenSSL 1.0.2g
// whose CONF_modules_load_file loads OPENSSL_CONF or e:\TFO_WORK\...\openssl.cnf
// and executes arbitrary ENGINE dynamic_path DLLs via LoadLibrary.
DECLARE_HOOK(OpenSSL_CONF_modules_load_file,
	"engine.dll + 0x3AAF30 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 B8 20 00 00",
	[](auto& hook, const char* pszFilename, const char* pszAppName, unsigned long nFlags) -> int
{
	if (Sec_GuardDisabled("openssl_conf"))
		return hook.Original(pszFilename, pszAppName, nFlags);
	Sec_Refused("openssl_conf", "blocked legacy OpenSSL CONF_modules_load_file");
	return 1;
});

// Every caller passes a completed metric line. The native sender passes it on
// as a printf format; double '%' so remote disconnect text stays literal.
static constexpr const char* SEC_GUARD_STATS_LINE = "stats_line_format";
static constexpr size_t STATS_LINE_MAX = 0x4B0;
DECLARE_HOOK(Stats_SendLine, "engine.dll + 0x182760 : 40 53 48 83 EC 20 48 8B D9 E8 12 FF FF FF 66 83 3D",
	[](auto& hook, const char* pszLine) -> bool
{
	if (!pszLine || !strchr(pszLine, '%') || Sec_GuardDisabled(SEC_GUARD_STATS_LINE))
		return hook.Original(pszLine);

	char szEscaped[STATS_LINE_MAX];
	size_t nOut = 0;
	for (const char* p = pszLine; *p && nOut + 2 < sizeof(szEscaped); p++)
	{
		if (*p == '%')
			szEscaped[nOut++] = '%';
		szEscaped[nOut++] = *p;
	}
	szEscaped[nOut] = '\0';
	Sec_Refused(SEC_GUARD_STATS_LINE, "stats line with format directives sent as text: \"%.64s\"", pszLine);
	return hook.Original(szEscaped);
});

// Native frame boundaries remain host-owned; low-latency policy lives with its service.
DECLARE_HOOK(Host_RunFrame, "engine.dll + 0x1827D0 : 48 83 EC 48 80 3D ?? ?? ?? ?? 00 0F 29 74 24 30",
	[](auto& hook, float flTime) -> int64
{
	Reflex_BeginSimulation();
	const int64 nResult = hook.Original(flTime);
	GpuLatency_OnFrameComplete();
	return nResult;
}, [] { return !IsDedicated() && !CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM); });

DECLARE_HOOK(Host_RunFrame_Render, "engine.dll + 0x180B00 : 40 53 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 48 85 C0 75 23",
	[](auto& hook) -> int64
{
	Reflex_EndSimulationAndBeginRenderSubmit();
	return hook.Original();
}, [] { return !IsDedicated() && !CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM); });

// Config file type the engine writes profile.cfg with.
static constexpr unsigned int CONFIG_TYPE_PROFILE = 1;

// Dedicated servers do not load a local player's Documents/settings.cfg
// (which would pull in client archived convars such as cl_allowupload).
DECLARE_HOOK(Host_ExecPlayerConfig_Dedicated,
	"engine.dll + 0x17EFF0 : B8 38 44 00 00 E8 F6 E0 31 00 48 2B E0 44 8B C1 48 8D 4C 24 30 E8 16 BB",
	[](auto& /*hook*/) -> void
{
}, [] { return IsDedicated(); });

// The profile owner is established before the native writer serializes convars.
DECLARE_HOOK(Host_WriteConfiguration, "engine.dll + 0x17EDF0 : 48 8B C4 55 48 8D A8 48 FC FF FF 48 81 EC B0 04 00 00 48 C7",
	[](auto& hook, unsigned int nConfigType) -> void
{
	const bool bProfile = nConfigType == CONFIG_TYPE_PROFILE;
	if (bProfile)
		PData_ClientPrepareProfileWrite();
	hook.Original(nConfigType);
	if (bProfile)
		PData_Flush(false);
}, [] { return !IsDedicated(); });

static void(*v_Snd_Restart_f)(void);
//-----------------------------------------------------------------------------
// Purpose: the engine's 'sound_reboot' (stop all sounds, release and
//          recreate XAudio2 on the current default device, reload the sound
//          cache and the sound scripts), also after a failed start. It runs
//          S_Shutdown, S_Init and S_LoadSoundCache; the sound mutex is held
//          across them because the stream buffer S_Shutdown frees stays the
//          stream worker's target until S_LoadSoundCache allocates the next.
//-----------------------------------------------------------------------------
void Snd_Restart_f(void)
{
	S_WaitAsyncUpdate();
	SoundDevice_ResetUnavailable();

	CThreadMutex::Lock(g_pSoundMutex);
	{
		SoundStream_ScopedPause streamPause;
		v_Snd_Restart_f();
	}
	CThreadMutex::Unlock(g_pSoundMutex);

	if (*g_pbSoundUnavailable && !CommandLine()->FindParm("-nosound"))
		Warning(eDLL_T::AUDIO, "R1Delta audio: the output device could not be opened; sound stays off until the default playback device changes or sound_reboot runs again\n");
}
DECLARE_HOOK(VSoundCache_Snd_Restart_f, "engine.dll + 0x507B0 : 48 83 EC 28 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 83 C4 28 E9",
	&v_Snd_Restart_f, Snd_Restart_f, [] { return !IsDedicated(); });
ON_DLL_LOAD_CLIENT("engine.dll", VOverlayProfilerBindings, [](CModule&)
{
	g_pHostFrameSegmentSeconds = g_EngineDll.Offset(0x2CC3F78).RCast<const double*>();
	LogVarAdr("g_HostTimes.deltas", g_pHostFrameSegmentSeconds);
});
