//=============================================================================//
//
// Purpose: Launch flags that rebuild, dump or skip the map's .ain file while
//          the node graph loads:
//            -r1delta_dump_loaded_ain       writes <map>.loaded.dump.ain
//            -r1delta_rebuild_ain_on_load   runs the full build at load
//            -r1delta_dump_rebuilt_ain      both of the above, then writes
//                                           <map>.rebuilt.dump.ain
//            -r1delta_build_ain_no_existing (or -r1delta_no_existing_ain)
//                                           ignores the shipped .ain file
//          and the node graph console commands of ai_aincommands.cpp.
//
//          Header check: the map version and CRC in an .ain header do not
//          say whether R1Delta's graphs fit the map. The shipped graphs keep
//          the header of the build they came from (most stock graphs: map
//          version 30 and the CRC of an older BSP), and the graph writers
//          (ai_ainfile.cpp and the original's) copy the header of the
//          existing file into a rebuilt one. The original passes every
//          graph through r1delta.wpatch (server.dll+0x364C7D, the check
//          returns 9, which the loader treats as current); here the map
//          version and CRC results are accepted and the file version results
//          stay (an old format still reports "Paths Out of Date", as does a
//          script data revision other than AIN_REV).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/icommandline.h"
#include "tier1/convar.h"
#include "engine/server/vengineserver_impl.h"
#include "game/server/ai/ai_ainfile.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/ai_graphbuild.h"

static void(*CAI_NetworkManager__FixupHints)(void);
static bool(*CAI_NetworkBuilder__FloodFillZone)(CServerUtlVector<CAI_VarBitVec>* pTable, CAI_Node** ppNodes, CAI_Node* pNode, int nZone, int nHull);

// Offset of the flags immediate in the 'mov [flags], imm32' instruction.
constexpr ptrdiff_t AIN_REBUILD_CVAR_FLAGS_IMM_OFFSET = 6;

// Results of CAI_NetworkManager::ValidateAinHeader.
constexpr int64 AIN_HEADER_VALID = 0;
constexpr int64 AIN_HEADER_MAPVERSION_MISMATCH = 3;
constexpr int64 AIN_HEADER_CRC_MISMATCH = 4;

struct AINLaunchFlags_t
{
	bool m_bDumpLoaded;
	bool m_bDumpRebuilt;
	bool m_bRebuildOnLoad;
	bool m_bNoExisting;
};

static AINLaunchFlags_t s_LaunchFlags;
bool s_bBuildHooksAttached = false;
static bool s_bNoExistingHooksAttached = false;

// State of the build requested from the current CAI_NetworkManager::DelayedInit.
static CAI_Network* s_pDelayedInitNetwork = nullptr;
static bool s_bBuildRequested = false;
static bool s_bBuilt = false;
static bool s_bBuildFailed = false;
static bool s_bInsideFullBuild = false;

static ConCommand updatescriptdata("updatescriptdata", AIN_UpdateScriptData_f,
	"Dumps the script data in the AI node graph to disk", FCVAR_CHEAT);
static ConCommand verifyain("verifyain", AIN_Verify_f,
	"Reads the .ain file from disk, compares its nodes & links to in-memory data, logs differences.", FCVAR_CHEAT);
static ConCommand updateain("updateain", AIN_Update_f,
	"Runs the reconstructed AIN full build, then writes a generated .ain dump without replacing the source file.", FCVAR_CHEAT);

//-----------------------------------------------------------------------------
// Purpose: true when the game's command line has the parameter
//-----------------------------------------------------------------------------
static bool AIN_HasLaunchFlag(const char* const pszParm)
{
	const ICommandLine* const pCommandLine = CommandLine();
	return pCommandLine && pCommandLine->CheckParm(pszParm) != nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: reads the launch flags
//-----------------------------------------------------------------------------
static AINLaunchFlags_t AIN_ReadLaunchFlags()
{
	AINLaunchFlags_t flags;
	flags.m_bDumpLoaded = AIN_HasLaunchFlag("-r1delta_dump_loaded_ain");
	flags.m_bDumpRebuilt = AIN_HasLaunchFlag("-r1delta_dump_rebuilt_ain");
	flags.m_bRebuildOnLoad = AIN_HasLaunchFlag("-r1delta_rebuild_ain_on_load");
	flags.m_bNoExisting = AIN_HasLaunchFlag("-r1delta_build_ain_no_existing")
		|| AIN_HasLaunchFlag("-r1delta_no_existing_ain");
	return flags;
}

//-----------------------------------------------------------------------------
// Purpose: returns the network to build at dynamic link init: the manager's,
//          else the one the last DelayedInit saw
//-----------------------------------------------------------------------------
static CAI_Network* AIN_GetActiveNetwork()
{
	const CAI_NetworkManager* const pManager = AI_GetNetworkManager();

	if (pManager)
	{
		CAI_Network* const pNetwork = *reinterpret_cast<CAI_Network* const*>(
			reinterpret_cast<uintp>(pManager) + AINETWORKMANAGER_NETWORK_OFFSET);

		if (pNetwork)
			return pNetwork;
	}

	return s_pDelayedInitNetwork;
}

//-----------------------------------------------------------------------------
// Purpose: replaces the dynamic link setup with the full build when the
//          load requested one; the build runs the dynamic link setup itself
//-----------------------------------------------------------------------------
bool AIN_RebuildAtDynamicLinkInit()
{
	if (s_bBuildRequested && !s_bBuilt && !s_bInsideFullBuild)
	{
		CAI_Network* const pNetwork = AIN_GetActiveNetwork();

		if (!pNetwork)
		{
			s_bBuildFailed = true;
			Warning(eDLL_T::SERVER, "buildain: dynamic-init rebuild requested, but no active AI network was available.\n");
		}
		else
		{
			AIN_LogBuildStage("before-full-build-at-dynamic-init", pNetwork);

			s_bInsideFullBuild = true;
			const bool bBuilt = AIN_RunFullBuild(pNetwork, true);
			s_bInsideFullBuild = false;

			if (bBuilt)
			{
				s_bBuilt = true;
				AIN_LogBuildStage("after-full-build-at-dynamic-init", pNetwork);
				return true;
			}

			s_bBuildFailed = true;
			Warning(eDLL_T::SERVER, "buildain: dynamic-init rebuild failed.\n");
		}
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: writes the network to <map><pszSuffix> next to the map's .ain
//-----------------------------------------------------------------------------
static void AIN_DumpForCurrentMap(CAI_Network* const pNetwork, const char* const pszSuffix)
{
	std::filesystem::path writePath;
	std::filesystem::path sourcePath;

	if (!AIN_BuildPathForCurrentMap(pszSuffix, writePath) || !AIN_BuildPathForCurrentMap(".ain", sourcePath))
	{
		Warning(eDLL_T::SERVER, "dumpain: no map is loaded.\n");
		return;
	}

	AIN_WriteFile(pNetwork, writePath, sourcePath, false);
}

//-----------------------------------------------------------------------------
// Purpose: runs the graph's delayed init with the build and dumps the launch
//          flags asked for
//-----------------------------------------------------------------------------
void CAI_NetworkManager::DelayedInit()
{
	auto* const thisptr = this;
	s_pDelayedInitNetwork = *reinterpret_cast<CAI_Network**>(
		reinterpret_cast<uintp>(thisptr) + AINETWORKMANAGER_NETWORK_OFFSET);

	const bool bRebuild = s_LaunchFlags.m_bRebuildOnLoad || s_LaunchFlags.m_bDumpRebuilt;

	AIN_LogBuildStage("before-original-delayed-init", s_pDelayedInitNetwork);

	s_bBuildRequested = bRebuild;
	s_bBuilt = false;
	s_bBuildFailed = false;

	CAI_NetworkManager__DelayedInit(thisptr);

	s_bBuildRequested = false;

	if (s_LaunchFlags.m_bDumpLoaded)
	{
		AIN_LogBuildStage("dump-loaded", s_pDelayedInitNetwork);
		AIN_DumpForCurrentMap(s_pDelayedInitNetwork, ".loaded.dump.ain");
	}

	if (bRebuild)
	{
		if (s_bBuildFailed)
			return;

		if (!s_bBuilt)
		{
			Warning(eDLL_T::SERVER, "buildain: delayed-init completed without hitting CAI_DynamicLink::InitDynamicLinks; rebuilt AIN was not generated.\n");
			return;
		}
	}

	if (s_LaunchFlags.m_bDumpRebuilt)
	{
		AIN_DumpForCurrentMap(s_pDelayedInitNetwork, ".rebuilt.dump.ain");
		AIN_LogBuildStage("after-dump-rebuilt", s_pDelayedInitNetwork);
	}
}

//-----------------------------------------------------------------------------
// Purpose: reports the map's .ain file as missing so that the graph starts
//          from the map's entities
//-----------------------------------------------------------------------------
bool CAI_NetworkManager::OpenAINFile(void* const pFileBuffer, const char* const pszPath)
{
	auto* const thisptr = this;
	if (s_LaunchFlags.m_bNoExisting)
	{
		Warning(eDLL_T::SERVER, "buildain: suppressing existing AIN open for '%s'; graph build will start from map state.\n",
			pszPath ? pszPath : "<null>");
		// The map's entity text is still there now; a graph written later gets this CRC.
		AIGraphBuild_CaptureMapCrc();
		return false;
	}

	return CAI_NetworkManager__OpenAINFile(thisptr, pFileBuffer, pszPath);
}

//-----------------------------------------------------------------------------
// Purpose: accepts a graph whose header map version or CRC differs from the
//          loaded map's (see the file comment); file version results stay
//-----------------------------------------------------------------------------
int64 CAI_NetworkManager::ValidateAinHeader(void* const pFileBuffer, void* const pScratch)
{
	auto* const thisptr = this;
	const int64 nResult = CAI_NetworkManager__ValidateAinHeader(thisptr, pFileBuffer, pScratch);

	if (nResult != AIN_HEADER_MAPVERSION_MISMATCH && nResult != AIN_HEADER_CRC_MISMATCH)
		return nResult;

	// The check stored both CRCs before it compared anything.
	const uintp pManager = reinterpret_cast<uintp>(thisptr);
	const uint32 nFileCrc = *reinterpret_cast<const uint32*>(pManager + AINETWORKMANAGER_FILECRC_OFFSET);
	const uint32 nMapCrc = *reinterpret_cast<const uint32*>(pManager + AINETWORKMANAGER_MAPCRC_OFFSET);
	const char* const pszMap = g_ServerGlobalVariables && g_ServerGlobalVariables->mapname ? g_ServerGlobalVariables->mapname : "<none>";
	const int nMapVersion = g_ServerGlobalVariables ? g_ServerGlobalVariables->mapversion : 0;

	DevMsg(eDLL_T::SERVER, "AI graph of %s accepted although its header %s (map version %d, file CRC 0x%08X, map CRC 0x%08X)\n",
		pszMap, nResult == AIN_HEADER_MAPVERSION_MISMATCH ? "map version differs" : "CRC differs", nMapVersion, nFileCrc, nMapCrc);
	return AIN_HEADER_VALID;
}

//-----------------------------------------------------------------------------
// Purpose: skips reading the map's .ain file
//-----------------------------------------------------------------------------
void CAI_NetworkManager::LoadNetworkGraph(void* const pFileBuffer, const char* const pszPath)
{
	auto* const thisptr = this;
	if (s_LaunchFlags.m_bNoExisting)
	{
		Warning(eDLL_T::SERVER, "buildain: suppressing existing AIN load for '%s'; builder must create the graph from map entities.\n",
			pszPath ? pszPath : "<null>");
		return;
	}

	CAI_NetworkManager__LoadNetworkGraph(thisptr, pFileBuffer, pszPath);
}

void CAI_NetworkManager::StartRebuild()
{
	CAI_NetworkManager__StartRebuild(this);
}

ON_DLL_LOAD("server_local.dll", VAI_NetworkManager, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x3645F0, "40 53 48 83 EC 20 48 8B 81 38 06 00 00 48 8B D9 48 C7 41 20 00 00 00 00").GetPtr(CAI_NetworkManager__StartRebuild);
	g_ppAINetworkManager = g_ServerDll.Offset(0xC31898).RCast<CAI_NetworkManager**>();
	g_ppBigAINet = g_ServerDll.Offset(0xC31888).RCast<CAI_Network**>();
	g_pAinRebuildOnMapStartFlags = Module_CheckedRVA(g_ServerDll, 0x2EA3E, "C7 05 20 4C B1 00 02 00 00 00");
	LogFunAdr("CAI_NetworkManager::StartRebuild", CAI_NetworkManager__StartRebuild);
	LogVarAdr("g_pAINetworkManager", g_ppAINetworkManager);
	LogVarAdr("g_pBigAINet", g_ppBigAINet);
	LogVarAdr("ai_ainRebuildOnMapStart flags", g_pAinRebuildOnMapStartFlags.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("server_local.dll", VAI_NetworkManagerPatches, VAI_NetworkManager, [](CModule&)
{
		// The game registers 'ai_ainRebuildOnMapStart' as development only
		// (flags immediate 2), which keeps it out of a dedicated server's
		// console. The immediate becomes 0 (FCVAR_NONE).
		g_pAinRebuildOnMapStartFlags.Offset(AIN_REBUILD_CVAR_FLAGS_IMM_OFFSET).Patch({ 0x00 });

		s_LaunchFlags = AIN_ReadLaunchFlags();
		s_bBuildHooksAttached = s_LaunchFlags.m_bDumpLoaded || s_LaunchFlags.m_bDumpRebuilt
			|| s_LaunchFlags.m_bRebuildOnLoad || s_LaunchFlags.m_bNoExisting;
		s_bNoExistingHooksAttached = s_LaunchFlags.m_bNoExisting;

		if (s_bBuildHooksAttached)
		{
			Warning(eDLL_T::SERVER, "buildain: flags dumpLoaded=%d dumpRebuilt=%d rebuild=%d noExisting=%d\n",
				s_LaunchFlags.m_bDumpLoaded ? 1 : 0,
				s_LaunchFlags.m_bDumpRebuilt ? 1 : 0,
				s_LaunchFlags.m_bRebuildOnLoad ? 1 : 0,
				s_LaunchFlags.m_bNoExisting ? 1 : 0);
		}
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VAI_ValidateAinHeader, "server_local.dll + 0x364B80 : 48 89 5C 24 20 4C 89 44 24 18 55 56 57 48 83 EC 20 33 F6 48 8B DA 48 8B", &CAI_NetworkManager__ValidateAinHeader, &CAI_NetworkManager::ValidateAinHeader);
DECLARE_HOOK(VAI_DelayedInit, "server_local.dll + 0x3667D0 : 40 53 48 81 EC B0 00 00 00 48 8B D9 48 8B 0D", &CAI_NetworkManager__DelayedInit, &CAI_NetworkManager::DelayedInit, [] { return s_bBuildHooksAttached; });
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VAI_OpenAINFile, "server_local.dll + 0x364A70 : 48 89 5C 24 08 57 48 81 EC 50 01 00 00 48 8B 0D", &CAI_NetworkManager__OpenAINFile, &CAI_NetworkManager::OpenAINFile, [] { return s_bNoExistingHooksAttached; });
DECLARE_HOOK(VAI_LoadNetworkGraph, "server_local.dll + 0x364D00 : 48 8B C4 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8D 68 A1", &CAI_NetworkManager__LoadNetworkGraph, &CAI_NetworkManager::LoadNetworkGraph, [] { return s_bNoExistingHooksAttached; });
int64 CAI_NetworkBuilder::BeginBuild() { return CAI_NetworkBuilder__BeginBuild(); }
void CAI_NetworkBuilder::EndBuild() { CAI_NetworkBuilder__EndBuild(); }
void CAI_NetworkBuilder::Rebuild() { CAI_NetworkBuilder__Rebuild(); }
void CAI_NetworkBuilder::InitClimbNodePosition(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode)
{
	CAI_NetworkBuilder__InitClimbNodePosition(pBuilder, pNetwork, pNode);
}
void CAI_NetworkBuilder::InitGroundNodePosition(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode)
{
	CAI_NetworkBuilder__InitGroundNodePosition(pBuilder, pNetwork, pNode);
}
void CAI_NetworkBuilder::InitNeighbors(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode)
{
	CAI_NetworkBuilder__InitNeighbors(pBuilder, pNetwork, pNode);
}
void CAI_NetworkBuilder::InitLinks(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode)
{
	CAI_NetworkBuilder__InitLinks(pBuilder, pNetwork, pNode);
}
void CAI_NetworkBuilder::ForceDynamicLinkNeighbors() { CAI_NetworkBuilder__ForceDynamicLinkNeighbors(); }
bool CAI_NetworkBuilder::FloodFillZone(CServerUtlVector<CAI_VarBitVec>* pTable, CAI_Node** ppNodes, CAI_Node* pNode, int nZone, int nHull)
{
	return CAI_NetworkBuilder__FloodFillZone(pTable, ppNodes, pNode, nZone, nHull);
}
void CAI_NetworkManager::FixupHints() { CAI_NetworkManager__FixupHints(); }

ON_DLL_LOAD("server_local.dll", VAI_NetworkMethodBindings, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x341380, "48 83 EC 28 48 8B 0D ?? ?? ?? ?? 48 85 C9 75 67").GetPtr(CAI_NetworkBuilder__BeginBuild);
		Module_CheckedRVA(g_ServerDll, 0x341420, "40 53 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 48 8D 88 D8 01 00 00").GetPtr(CAI_NetworkBuilder__EndBuild);
		Module_CheckedRVA(g_ServerDll, 0x366A90, "48 8B C4 48 89 48 08 55 48 8D A8 68 FF FF FF 48 81 EC 90 01 00 00").GetPtr(CAI_NetworkBuilder__Rebuild);
		Module_CheckedRVA(g_ServerDll, 0x368A00, "48 8B C4 55 53 41 57 48 8D A8 08 FF FF FF 48 81 EC E0 01 00 00").GetPtr(CAI_NetworkBuilder__InitClimbNodePosition);
		Module_CheckedRVA(g_ServerDll, 0x368EE0, "48 8B C4 55 53 48 8D A8 F8 FE FF FF 48 81 EC F8 01 00 00").GetPtr(CAI_NetworkBuilder__InitGroundNodePosition);
		Module_CheckedRVA(g_ServerDll, 0x369E00, "48 89 4C 24 08 53 56 41 57 48 81 EC C0 00 00 00 49 8B D8 4C 8B FA").GetPtr(CAI_NetworkBuilder__InitNeighbors);
		Module_CheckedRVA(g_ServerDll, 0x36A730, "4C 89 44 24 18 48 89 54 24 10 48 89 4C 24 08 41 56 41 57 48 81 EC A8 00").GetPtr(CAI_NetworkBuilder__InitLinks);
		Module_CheckedRVA(g_ServerDll, 0x3685E0, "40 56 48 8B 35 ?? ?? ?? ?? 48 8B 86 38 06 00 00 48 83 78 18 00").GetPtr(CAI_NetworkBuilder__ForceDynamicLinkNeighbors);
		Module_CheckedRVA(g_ServerDll, 0x367C90, "44 89 4C 24 20 48 89 54 24 10 48 89 4C 24 08 53 56 57 48 83 EC 50 48 8B").GetPtr(CAI_NetworkBuilder__FloodFillZone);
		Module_CheckedRVA(g_ServerDll, 0x3669C0, "48 83 EC 08 83 3D ?? ?? ?? ?? 00 0F 84 AB 00 00 00").GetPtr(CAI_NetworkManager__FixupHints);
		LogFunAdr("CAI_NetworkBuilder::BeginBuild", CAI_NetworkBuilder__BeginBuild);
		LogFunAdr("CAI_NetworkBuilder::EndBuild", CAI_NetworkBuilder__EndBuild);
		LogFunAdr("CAI_NetworkBuilder::Rebuild", CAI_NetworkBuilder__Rebuild);
		LogFunAdr("CAI_NetworkBuilder::InitClimbNodePosition", CAI_NetworkBuilder__InitClimbNodePosition);
		LogFunAdr("CAI_NetworkBuilder::InitGroundNodePosition", CAI_NetworkBuilder__InitGroundNodePosition);
		LogFunAdr("CAI_NetworkBuilder::InitNeighbors", CAI_NetworkBuilder__InitNeighbors);
		LogFunAdr("CAI_NetworkBuilder::InitLinks", CAI_NetworkBuilder__InitLinks);
		LogFunAdr("CAI_NetworkBuilder::ForceDynamicLinkNeighbors", CAI_NetworkBuilder__ForceDynamicLinkNeighbors);
		LogFunAdr("CAI_NetworkBuilder::FloodFillZone", CAI_NetworkBuilder__FloodFillZone);
		LogFunAdr("CAI_NetworkManager::FixupHints", CAI_NetworkManager__FixupHints);
});
void CAI_NetworkManager::CrcNodeEntities(uint32* pCrc)
{
	v_CAI_NetworkManager__CrcNodeEntities(pCrc);
}

ON_DLL_LOAD("server_local.dll", VAI_NetworkCrcBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ServerDll, 0x364720, "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 74 24 20 55 48 8D AC").GetPtr(v_CAI_NetworkManager__CrcNodeEntities);
	LogFunAdr("CAI_NetworkManager::CrcNodeEntities", v_CAI_NetworkManager__CrcNodeEntities);
});
