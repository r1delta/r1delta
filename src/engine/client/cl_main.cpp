//=============================================================================//
// Purpose: Native client command transmission and level signon policies.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/client/cl_main.h"
#include "engine/host.h"
#include "engine/baseclientstate.h"
#include "engine/modelloader.h"
#include "engine/staticpropmgr.h"
#include "engine/cdll_engine_int.h"
#include "materialsystem/cmaterialsystem.h"
#include "launcher/launcher.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/baseserver.h"
#include "engine/fastdl.h"
#include "engine/common.h"
#include "engine/client/cl_accounthold_logic.h"
#include "filesystem/basefilesystem.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/persistentdata.h"
#include "networksystem/p2p/p2p_connect.h"
#include <filesystem>

#include "tier0/icommandline.h"
static int* g_pnClientSendTableCRC;
static CMemory g_pCL_SendMoveCommandClamp;
ON_DLL_LOAD("engine.dll", CL_SendMoveClampBindings, [](CModule&)
{
	g_pCL_SendMoveCommandClamp = Module_CheckedRVA(g_EngineDll, 0x08B960,
		"C7 44 24 70 02 00 00 00 41 8D 45 01 85 C0 79 04 8B C1 EB 0B 83 F8 0F B9 0F 00 00 00 0F 4F C1 "
		"89 44 24 74 83 C0 02 41 83 C9 FF B1 01 41 8B DC 2B D8 FF C3 41 3B DC 7F 50");
	LogVarAdr("CL_SendMove command clamp", g_pCL_SendMoveCommandClamp.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("engine.dll", VSendMovePatches, CL_SendMoveClampBindings, [](CModule&)
{
	// CL_SendMove sent at most 15 new commands (lea eax,[r13+1], clamped to
	// 0..15) plus 2 backups. The new count is now clamped to 0..62 and the
	// backups are dropped once it reaches 61, so new plus backup never passes
	// the 62 commands server_local.dll's ProcessUsercmds (0x14A0F0) accepts.
	// ecx is 0 here (xor ecx, ecx at 0x8B919); the trailing 'jg' at 0x8B996
	// still uses the flags of the last compare.
	g_pCL_SendMoveCommandClamp.Patch({
		0x66, 0x90,                         // nop
		0x41, 0x8D, 0x45, 0x01,             // lea   eax, [r13+1]        ; new = choked + 1
		0x85, 0xC0,                         // test  eax, eax
		0x0F, 0x48, 0xC1,                   // cmovs eax, ecx            ; below 0 -> 0
		0xB1, 0x3E,                         // mov   cl, 62
		0x3B, 0xC1,                         // cmp   eax, ecx
		0x0F, 0x4F, 0xC1,                   // cmovg eax, ecx            ; above 62 -> 62
		0x33, 0xD2,                         // xor   edx, edx
		0x83, 0xF8, 0x3D,                   // cmp   eax, 61
		0x0F, 0x9C, 0xC2,                   // setl  dl
		0x03, 0xD2,                         // add   edx, edx            ; backup = new < 61 ? 2 : 0
		0x89, 0x54, 0x24, 0x70,             // mov   [rsp+70h], edx      ; m_nBackupCommands
		0x89, 0x44, 0x24, 0x74,             // mov   [rsp+74h], eax      ; m_nNewCommands
		0x41, 0x83, 0xC9, 0xFF,             // or    r9d, -1             ; previous command: none
		0xB1, 0x01,                         // mov   cl, 1               ; delta writes still ok
		0x41, 0x8B, 0xDC,                   // mov   ebx, r12d
		0x2B, 0xD8,                         // sub   ebx, eax
		0x2B, 0xDA,                         // sub   ebx, edx
		0xFF, 0xC3,                         // inc   ebx                 ; first command to write
		0x41, 0x3B, 0xDC,                   // cmp   ebx, r12d
	});
});

static CMemory g_pCL_ReadPacketsEarlierTempEnts;
ON_DLL_LOAD("engine.dll", CL_ReadPacketsEarlierTempEnts, [](CModule&)
{
	g_pCL_ReadPacketsEarlierTempEnts = Module_CheckedRVA(g_EngineDll, 0x85EA2,
		"74 18 66 0F 6E 05");
	LogVarAdr("CL_ReadPackets earlier temp ents", g_pCL_ReadPacketsEarlierTempEnts.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("engine.dll", VReadPacketsPatches, CL_ReadPacketsEarlierTempEnts, [](CModule&)
{
	// Patch the jmp (jz short loc_180085EBC) to skip over not firing temp entities
	// when net_earliertempents isn't set
	g_pCL_ReadPacketsEarlierTempEnts.Patch({
		0x66, 0x90, // nop
	});
});

static constexpr const char* FORCE_SENDTABLE_PARM = "-forceSendTable";

//-----------------------------------------------------------------------------
// Purpose: loads this mod's prebaked 64-player tables when present; otherwise
//          CRC 0 requests the server's tables during signon
//-----------------------------------------------------------------------------
DECLARE_HOOK(CL_LoadPrebakedSendTables, "engine.dll + 0x86250 : 48 83 EC 28 C7 05 4E 30 E5 01 00 00 00 00 FF 15",
	[](auto& hook) -> void
{
	*g_pnClientSendTableCRC = 0;

	if (CommandLine()->FindParm("-noSendTable"))
		return;

	const std::string svFile = FileSystem_GetModRoot() + "cfg\\client\\st_data.bin";
	const DWORD nAttributes = GetFileAttributesA(svFile.c_str());
	if (nAttributes == INVALID_FILE_ATTRIBUTES || (nAttributes & FILE_ATTRIBUTE_DIRECTORY))
		return;

	if (!CommandLine()->FindParm(FORCE_SENDTABLE_PARM))
		CommandLine()->AppendParm(FORCE_SENDTABLE_PARM, nullptr);

	hook.Original();
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VMaxPlayersSendTableBindings, [](CModule&)
{

	g_pnClientSendTableCRC = g_EngineDll.Offset(0x1ED92AC).RCast<int*>();

	LogVarAdr("g_nClientSendTableCRC", g_pnClientSendTableCRC);
});

//-----------------------------------------------------------------------------
// Purpose: pvs_extraCull 0 on converted maps, the user's value elsewhere
//-----------------------------------------------------------------------------
static void CL_ApplyConvertedMapCullPolicy(const char* pszMap, const bool bConverted)
{
	static const bool s_bKeep = []
	{
		char szValue[8]{};
		return GetEnvironmentVariableA("R1DELTA_R2PORT_KEEP_PVS_EXTRACULL", szValue, sizeof(szValue)) && szValue[0] != '0';
	}();
	if (s_bKeep)
		return;

	ConVar* const pExtraCull = g_pCVar->FindVar("pvs_extraCull");
	if (!pExtraCull)
		return;

	static bool s_bOverridden = false;
	static int s_nSaved = 0;
	const int nCurrent = pExtraCull->GetInt();

	if (bConverted)
	{
		if (nCurrent == 0)
			return;
		if (!s_bOverridden)
		{
			s_nSaved = nCurrent;
			s_bOverridden = true;
		}
		pExtraCull->SetValue(0);
		Msg(eDLL_T::ENGINE, "Converted map %s: pvs_extraCull %d -> 0 (it culls whole world meshes of converted maps)\n", pszMap, nCurrent);
	}
	else if (s_bOverridden)
	{
		s_bOverridden = false;
		pExtraCull->SetValue(s_nSaved);
		Msg(eDLL_T::ENGINE, "Stock map %s: pvs_extraCull restored to %d\n", pszMap, s_nSaved);
	}
}

//-----------------------------------------------------------------------------
// Purpose: 'exec r2port_maps.cfg' / 'exec r1_maps.cfg' when the file exists
//-----------------------------------------------------------------------------
static void CL_ExecMapTypeConfig(const char* pszMap, const bool bConverted)
{
	const char* const pszConfig = bConverted ? "r2port_maps.cfg" : "r1_maps.cfg";
	std::error_code ec;
	if (!std::filesystem::is_regular_file(std::filesystem::path(Launcher_GetModDir()) / L"cfg" / pszConfig, ec))
		return;

	char szCommand[64];
	snprintf(szCommand, sizeof(szCommand), "exec %s\n", pszConfig);
	Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, szCommand);
	Msg(eDLL_T::ENGINE, "Map config: exec cfg/%s for %s map %s\n", pszConfig, bConverted ? "converted" : "stock", pszMap);
}

//-----------------------------------------------------------------------------
// Purpose: runs the policies when the local client's signon state changes:
//          the cull policy as soon as the map name is known (before the world
//          is drawn), the map config once the signon completed
//-----------------------------------------------------------------------------
static void CL_ConvertedMapFrame(double /*flRealTime*/)
{
	static int s_nLastSignonState = -1;
	const int nSignonState = static_cast<int>(g_pClientState->GetSignonState());

	if (nSignonState == s_nLastSignonState)
		return;
	s_nLastSignonState = nSignonState;

	const char* const pszMap = g_pEngineClient->GetLevelNameShort();
	if (!pszMap || !*pszMap)
		return;

	const bool bConverted = CModelLoader::IsConvertedMap(pszMap);
	CL_ApplyConvertedMapCullPolicy(pszMap, bConverted);
	StaticProp_ApplyBatchPolicy(pszMap, bConverted);

	if (nSignonState == static_cast<int>(SIGNONSTATE::SIGNONSTATE_FULL))
		CL_ExecMapTypeConfig(pszMap, bConverted);
}

//-----------------------------------------------------------------------------
// Purpose: passes the level name on once per signon state change after the
//          client knows it
//-----------------------------------------------------------------------------
static void CL_ConvertedContentFrame(double /*flRealTime*/)
{
	static int s_nLastSignonState = -1;
	const int nSignonState = static_cast<int>(g_pClientState->GetSignonState());
	if (nSignonState == s_nLastSignonState)
		return;
	s_nLastSignonState = nSignonState;

	const char* const pszMap = g_pEngineClient->GetLevelNameShort();
	if (pszMap && *pszMap)
		CModelLoader::OnClientLevelChange(pszMap);
	if (nSignonState == static_cast<int>(SIGNONSTATE::SIGNONSTATE_FULL))
		CMaterialSystem::LogR2LowResSummary();
}

ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VR2MapsContentLifecycle, (VR2MapsPatches, VSecConnectionlessClientBindings), [](CModule&)
{
	Host_AddFrameCallback(&CL_ConvertedContentFrame);
});

ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VR2MapsClientPolicyPatches, (VR2MapsPatches, VSecConnectionlessClientBindings), [](CModule&)
{
	Host_AddFrameCallback(&CL_ConvertedMapFrame);
});

// TFO exposes Source's native connect callback as "tfoconnect". Keep that
// command intact and register the R1Delta-facing spelling on the same entry.
static void(*v_CL_Connect_f)(const CCommand& args);
// The address the engine's connect callback treats as the local server: it
// compares the first nine characters of the address (case sensitive).
constexpr std::string_view CONNECT_LOCALHOST = "localhost";

// What a local target becomes when no local server runs: the IPv6 loopback
// address, which is what the engine resolves "localhost" to, written the way
// the callback does not take for the local server.
constexpr std::string_view CONNECT_LOOPBACK_ADDRESS = "[::1]";

// The callback takes one address, or a public and a private one.
constexpr size_t CONNECT_MAX_ADDRESSES = 2;

// The engine's tfoconnect command, as typed after the SDK rewrote it.
constexpr char CONNECT_ENGINE_COMMAND[] = "tfoconnect";

//-----------------------------------------------------------------------------
// Purpose: splits the argument string of connect into its addresses: runs of
//          non-blanks, or text between quotes. Output: the text of each
//          address without its quotes, and whether it was quoted.
//-----------------------------------------------------------------------------
static bool CL_SplitAddresses(const std::string_view svArgs, std::vector<std::pair<std::string, bool>>& vecAddresses)
{
	size_t nPos = 0;

	while (nPos < svArgs.size())
	{
		if (isspace(static_cast<unsigned char>(svArgs[nPos])))
		{
			++nPos;
			continue;
		}

		if (vecAddresses.size() == CONNECT_MAX_ADDRESSES)
			return false;

		if (svArgs[nPos] == '"')
		{
			const size_t nEnd = svArgs.find('"', nPos + 1);
			if (nEnd == std::string_view::npos)
				return false;

			vecAddresses.emplace_back(std::string(svArgs.substr(nPos + 1, nEnd - nPos - 1)), true);
			nPos = nEnd + 1;
			continue;
		}

		size_t nEnd = nPos;
		while (nEnd < svArgs.size() && !isspace(static_cast<unsigned char>(svArgs[nEnd])))
			++nEnd;

		vecAddresses.emplace_back(std::string(svArgs.substr(nPos, nEnd - nPos)), false);
		nPos = nEnd;
	}

	return !vecAddresses.empty();
}

//-----------------------------------------------------------------------------
// Purpose: "localhost" or "localhost:<port>" as the loopback address with the
//          same port; false for any other address
//-----------------------------------------------------------------------------
static bool CL_ToLoopbackAddress(const std::string_view svAddress, std::string& svLoopback)
{
	if (svAddress.compare(0, CONNECT_LOCALHOST.size(), CONNECT_LOCALHOST) != 0)
		return false;

	const std::string_view svPort = svAddress.substr(CONNECT_LOCALHOST.size());

	if (!svPort.empty())
	{
		if (svPort.size() < 2 || svPort[0] != ':'
			|| !std::all_of(svPort.begin() + 1, svPort.end(), [](const char c) { return c >= '0' && c <= '9'; }))
		{
			return false;
		}
	}

	svLoopback = CONNECT_LOOPBACK_ADDRESS;
	svLoopback.append(svPort);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the connect command line for a local target of a process without
//          a local server
// Input  : &args - the command as typed
// Output : false when no address in it is a local target
//-----------------------------------------------------------------------------
static bool CL_BuildLoopbackCommand(const CCommand& args, std::string& svCommand)
{
	std::vector<std::pair<std::string, bool>> vecAddresses;
	if (!CL_SplitAddresses(args.ArgS(), vecAddresses))
		return false;

	bool bLocal = false;

	svCommand = CONNECT_ENGINE_COMMAND;

	for (auto& [svAddress, bQuoted] : vecAddresses)
	{
		std::string svLoopback;

		if (CL_ToLoopbackAddress(svAddress, svLoopback))
		{
			svAddress = std::move(svLoopback);
			bLocal = true;
		}

		svCommand += ' ';
		svCommand += bQuoted ? '"' + svAddress + '"' : svAddress;
	}

	return bLocal;
}

//-----------------------------------------------------------------------------
// Purpose: the connect command line for a quoted local target of a process
//          that runs a server: the same addresses without their quotes.
//          The callback tests the raw argument string for "localhost", and
//          the engine's own retry (engine.dll+0x86DD0) writes
//          tfoconnect "<address>": with the quote in front, the host of a
//          listen server takes the remote path, which shuts its server down
//          and then waits for it until the connection times out.
// Input  : &args - the command as typed
// Output : false when the first address is not a quoted local target
//-----------------------------------------------------------------------------
static bool CL_BuildLocalServerCommand(const CCommand& args, std::string& svCommand)
{
	std::vector<std::pair<std::string, bool>> vecAddresses;
	if (!CL_SplitAddresses(args.ArgS(), vecAddresses))
		return false;

	const auto& [svFirst, bFirstQuoted] = vecAddresses.front();
	if (!bFirstQuoted || svFirst.compare(0, CONNECT_LOCALHOST.size(), CONNECT_LOCALHOST) != 0)
		return false;

	svCommand = CONNECT_ENGINE_COMMAND;

	for (const auto& [svAddress, bQuoted] : vecAddresses)
	{
		svCommand += ' ';
		svCommand += svAddress;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: replacement of the engine's tfoconnect callback and the callback
//          of connect: a client that is connecting or connected disconnects
//          first, a local target in a process that runs no server is
//          connected to as the loopback address, and a quoted local target
//          in a process that runs one is passed without its quotes
//-----------------------------------------------------------------------------
static void CL_Connect_f(const CCommand& args)
{
	std::string svCommand;
	CCommand rewrittenArgs;

	// What this machine owns goes out in the connect packet's userinfo: recomputed from disk, never a saved value (docs/re/dlc.md).
	Dlc_RefreshLocalPresence("connect");

	// Signed FastDL addons installed and enabled on this client (docs/FASTDL.md).
	FastDL_ClientPrepareConnect();

	if (g_pServer->GetState() == ss_dead)
	{
		// The callback disconnects first only when this process runs a server
		// (Titanfall's 2015 engine always did for a remote target). A client
		// that connects again to the server it is on (retry, a second connect)
		// keeps its data block receiver (CBaseClientState +0x10F80), which only
		// CBaseClientState::Disconnect (engine.dll+0x5FD60) resets: it still
		// expects the next block of the old connection, acknowledges the
		// server info block the server's new client slot sends as block 0 and
		// drops it, and stays at SIGNONSTATE_CONNECTED for good.
		if (g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE)
		{
			Msg(eDLL_T::ENGINE, "connect: disconnecting from the current server first\n");
			PData_Flush(false);
			Host_Disconnect(false, nullptr);
		}
	}

	// The weapon roster of this machine goes out in the connect packet's userinfo (game/shared/dynamic_weapons.h).
	// Run after Host_Disconnect so the client is cleanly disconnected before publishing/reloading roster state.
	DynamicWeapons_PublishRosterToken();

	std::vector<std::pair<std::string, bool>> vecConnectAddresses;
	if (CL_SplitAddresses(args.ArgS(), vecConnectAddresses))
		p2p::OnEngineConnect(vecConnectAddresses.front().first.c_str());

	if (g_pServer->GetState() == ss_dead)
	{
		// A running local server is what "localhost" means to the engine (the
		// listen server's own client, a reconnect after a map change).
		if (CL_BuildLoopbackCommand(args, svCommand) && rewrittenArgs.Tokenize(svCommand.c_str()))
		{
			Msg(eDLL_T::ENGINE, "connect: '%s' without a local server is the loopback address: %s\n", args.ArgS(), svCommand.c_str());
			v_CL_Connect_f(rewrittenArgs);
			return;
		}
	}
	else if (CL_BuildLocalServerCommand(args, svCommand) && rewrittenArgs.Tokenize(svCommand.c_str()))
	{
		v_CL_Connect_f(rewrittenArgs);
		return;
	}

	v_CL_Connect_f(args);
}
static ConCommand s_ConnectCommand("connect", &CL_Connect_f, "Connect to specified server.", FCVAR_DONTRECORD);

DECLARE_HOOK(CL_Connect, "engine.dll + 0x87100 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 81 EC A0 00 00 00 48 C7 40 98 FE",
	&v_CL_Connect_f, &CL_Connect_f);

//-----------------------------------------------------------------------------
// Purpose: hooks CL_Retry (engine.dll+0x86DD0) so retrying a P2P route
//          re-probes via delta_connect instead of re-dialing a stale overlay
//          or NAT address, and clears cached EOS identity state before retry.
//-----------------------------------------------------------------------------
static void(*v_CL_Retry_f)(void);
static void CL_Retry_Hook(void)
{
	if (g_pClientState && g_pClientState->m_Remote.Count() > 0)
	{
		const char* const pszRetryAddress = g_pClientState->m_szRetryAddress;
		p2p::PrepareRetry(pszRetryAddress);

		std::string svCommand;
		if (p2p::ClientRetryCommand(pszRetryAddress, svCommand))
		{
			Msg(eDLL_T::ENGINE, "retry: re-probing P2P route via %s\n", svCommand.c_str());
			svCommand += '\n';
			Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, svCommand.c_str());
			return;
		}
	}

	v_CL_Retry_f();
}

DECLARE_HOOK(CL_Retry, "engine.dll + 0x86DD0 : 48 83 EC 28 83 3D 65 0C 41 02 00 7E 70 48 8B 05 BC A3 65 00 48 8D 0D B5 69 4A 00",
	&v_CL_Retry_f, &CL_Retry_Hook);

// TFO's MatchIsOver usermessage handler executes "disconnect" on the client so
// players return to Nexon's external lobby between matches. In R1Delta servers
// stay connected across changelevel; ignore the Nexon match-end disconnect.
DECLARE_HOOK(CL_MsgFunc_MatchIsOver,
	"client.dll + 0x1ED8E0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B DA FF 15 0D FE 5F 00 4C 8D 05 36 D9",
	[](auto&, void*, void*) -> void
{
}, [] { return !IsDedicated(); });

static constexpr size_t PLATFORM_USER_ID_MIN_DIGITS = 10;
static constexpr uint64 PLATFORM_USER_ID_SYNTHETIC_BASE = 9000000000000000000ull;
static constexpr uint64 PLATFORM_USER_ID_SYNTHETIC_SPAN = 10000000000000000ull;

static ConVar* s_pPlatformUserId = nullptr;

//-----------------------------------------------------------------------------
// Purpose: a 19 digit id starting with 9, distinct per process and start time
//-----------------------------------------------------------------------------
static uint64 CL_GenerateSyntheticPlatformUserId()
{
	const uint64 nEntropy = (static_cast<uint64>(GetCurrentProcessId()) << 32) ^ GetTickCount64();
	return PLATFORM_USER_ID_SYNTHETIC_BASE + nEntropy % PLATFORM_USER_ID_SYNTHETIC_SPAN;
}

static bool CL_IsUsablePlatformUserId(const char* const pszValue)
{
	if (!pszValue)
		return false;

	size_t nDigits = 0;

	for (const char* p = pszValue; *p; p++, nDigits++)
	{
		if (*p < '0' || *p > '9')
			return false;
	}

	return nDigits >= PLATFORM_USER_ID_MIN_DIGITS;
}

static bool CL_IsPlatformUserIdProcessUnique(void)
{
	return CommandLine()->FindParm("-multiple") || CommandLine()->FindParm("-allowmultiple");
}

//-----------------------------------------------------------------------------
// Purpose: keeps a usable id or writes a generated one
//-----------------------------------------------------------------------------
static void CL_EnsurePlatformUserId()
{
	const char* const pszCurrent = s_pPlatformUserId->GetString();
	const bool bProcessUnique = CL_IsPlatformUserIdProcessUnique();

	if (CL_IsDerivedAccountId(pszCurrent) || (!bProcessUnique && CL_IsUsablePlatformUserId(pszCurrent)))
		return;

	static const uint64 s_nProcessUserId = CL_GenerateSyntheticPlatformUserId();
	const uint64 nId = bProcessUnique ? s_nProcessUserId : CL_GenerateSyntheticPlatformUserId();

	char szValue[32];
	snprintf(szValue, sizeof(szValue), "%llu", nId);

	if (strcmp(pszCurrent, szValue) != 0)
	{
		s_pPlatformUserId->SetValue(szValue);
		DevMsg(eDLL_T::CLIENT, "R1Delta: selected %s platform_user_id %s\n", bProcessUnique ? "per-process" : "fallback", szValue);
	}
}

static void CL_PlatformUserId_Changed(IConVar* /*pVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	CL_EnsurePlatformUserId();
}

void CL_SetPlatformUserId(const uint64 nId)
{
	if (!s_pPlatformUserId || CL_IsPlatformUserIdProcessUnique() || CL_IsDerivedAccountId(s_pPlatformUserId->GetString()))
		return;

	char szValue[32];
	snprintf(szValue, sizeof(szValue), "%llu", nId);
	s_pPlatformUserId->SetValue(szValue);
}

//-----------------------------------------------------------------------------
// Purpose: takes over the engine's platform_user_id once the cvar system and
//          the config files are loaded
//-----------------------------------------------------------------------------
static void CL_PlatformUserId_OnHostInit()
{
	s_pPlatformUserId = g_pCVar->FindVar("platform_user_id");

	if (!s_pPlatformUserId)
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "Engine convar platform_user_id not found\n");

	CL_EnsurePlatformUserId();
	s_pPlatformUserId->InstallChangeCallback(&CL_PlatformUserId_Changed, nullptr, false);
}

void CL_PlatformUserId_Init(void)
{
	if (!IsDedicated())
		Host_AddInitCallback(&CL_PlatformUserId_OnHostInit);
}
constexpr char CL_IS_ADULT_CONVAR[] = "cl_is_adult";
constexpr char CL_IS_ADULT_VALUE[] = "1";

//-----------------------------------------------------------------------------
// Purpose: puts the variable back to 1 when the engine resets it. The engine
//          reverts every FCVAR_CHEAT variable to its default when sv_cheats
//          turns off, which includes connecting to a server without cheats.
//-----------------------------------------------------------------------------
static void CL_IsAdult_Changed(IConVar* pVar, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	ConVar* const pIsAdult = static_cast<ConVar*>(pVar);

	if (pIsAdult->GetInt() != 1)
		pIsAdult->SetValue(CL_IS_ADULT_VALUE);
}

//-----------------------------------------------------------------------------
// Purpose: sets cl_is_adult once the cvar system is up, before any level
//          loads its impact tables
//-----------------------------------------------------------------------------
static void CL_IsAdult_OnHostInit()
{
	ConVar* const pIsAdult = g_pCVar->FindVar(CL_IS_ADULT_CONVAR);

	if (!pIsAdult)
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "Engine convar %s not found\n", CL_IS_ADULT_CONVAR);

	pIsAdult->SetValue(CL_IS_ADULT_VALUE);
	pIsAdult->InstallChangeCallback(&CL_IsAdult_Changed, nullptr, false);
}

void CL_IsAdult_Init(void)
{
	if (!IsDedicated())
		Host_AddInitCallback(&CL_IsAdult_OnHostInit);
}
