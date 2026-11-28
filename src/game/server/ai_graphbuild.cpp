//=============================================================================//
//
// Purpose: AI node graph build support: map CRC of written graphs, the
//          build stage timer and the graph drawing (see ai_graphbuild.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/server/vengineserver_impl.h"
#include "game/server/util_server.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "vphysics/physicscollision_traceindex.h"
#include "game/server/ai_graphbuild.h"


// The stage name after which the build has released its tables.
static const char* const AIGRAPH_LAST_STAGE = "full-after-cleanup";

static LARGE_INTEGER s_StageStart{};
static LARGE_INTEGER s_BuildStart{};
static char s_szStage[64] = "map load";

//-----------------------------------------------------------------------------
// Purpose: the CRC ValidateAinHeader computes for the loaded map
//-----------------------------------------------------------------------------
bool AIGraphBuild_ComputeMapCrc(uint32& nCrc)
{
	IVEngineServer* const pEngine = UTIL_GetServerEngine();

	if (!pEngine || !g_ServerGlobalVariables || !g_ServerGlobalVariables->mapname || !*g_ServerGlobalVariables->mapname)
		return false;

	nCrc = 0;
	pEngine->AINMapCRC(g_ServerGlobalVariables->mapname, &nCrc);
	CAI_NetworkManager::CrcNodeEntities(&nCrc);
	return true;
}

static bool s_bMapCrcCaptured = false;
static uint32 s_nCapturedMapCrc = 0;
static char s_szCapturedMap[MAX_PATH] = "";

//-----------------------------------------------------------------------------
// Purpose: records the map CRC when a build starts from the map's entities
//          (the state ValidateAinHeader would hash), for the written header
//-----------------------------------------------------------------------------
void AIGraphBuild_CaptureMapCrc()
{
	uint32 nCrc;
	s_bMapCrcCaptured = AIGraphBuild_ComputeMapCrc(nCrc);
	s_nCapturedMapCrc = s_bMapCrcCaptured ? nCrc : 0;
	strncpy_s(s_szCapturedMap, s_bMapCrcCaptured ? g_ServerGlobalVariables->mapname : "", _TRUNCATE);

	if (s_bMapCrcCaptured)
		Msg(eDLL_T::SERVER, "aigraph: map CRC 0x%08X of '%s' captured for the graph header\n", nCrc, s_szCapturedMap);
}

//-----------------------------------------------------------------------------
// Purpose: the CRC captured when the loaded map's build started; false when
//          the loaded map's graph was not built from its entities
//-----------------------------------------------------------------------------
bool AIGraphBuild_GetCapturedMapCrc(uint32& nCrc)
{
	nCrc = s_nCapturedMapCrc;
	return s_bMapCrcCaptured && g_ServerGlobalVariables && g_ServerGlobalVariables->mapname
		&& strcmp(s_szCapturedMap, g_ServerGlobalVariables->mapname) == 0;
}

//-----------------------------------------------------------------------------
// Purpose: logs the stage that ended and the trace statistics
//-----------------------------------------------------------------------------
void AIGraphBuild_OnStage(const char* const pszStage)
{
	LARGE_INTEGER now, frequency;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&frequency);

	if (s_StageStart.QuadPart == 0)
	{
		s_BuildStart = now;
		s_StageStart = now;
	}

	const double flStage = static_cast<double>(now.QuadPart - s_StageStart.QuadPart) / static_cast<double>(frequency.QuadPart);
	const double flTotal = static_cast<double>(now.QuadPart - s_BuildStart.QuadPart) / static_cast<double>(frequency.QuadPart);
	const PhysTraceIndexStats_t stats = PhysTraceIndex_TakeStats();

	Msg(eDLL_T::SERVER, "aigraph stage: '%s' took %.1f s (total %.1f s): TraceBox %lld (indexed %lld), ledges selected %lld, "
		"swept %lld, verified %lld (mismatch %lld), models indexed %lld; next '%s'\n",
		s_szStage, flStage, flTotal, stats.m_nTraceBox, stats.m_nAccelerated,
		stats.m_nLedgeCandidates, stats.m_nLedgeSweeps, stats.m_nVerified, stats.m_nVerifyMismatch,
		stats.m_nCollidesIndexed, pszStage);

	strncpy_s(s_szStage, pszStage, _TRUNCATE);
	s_StageStart = now;

	if (strcmp(pszStage, AIGRAPH_LAST_STAGE) == 0)
		PhysTraceIndex_Shutdown();
}

//-----------------------------------------------------------------------------
// Purpose: 'ai_graph_show x y z [radius] [hull] [seconds]': draws the links
//          of the loaded graph around a point for the listen server's host.
//          Green: the hull may use the link both ways; yellow: one way;
//          grey: a link of other hulls. Node: a short white post.
//-----------------------------------------------------------------------------
static void AIGraph_Show_f(const CCommand& args)
{
	constexpr float AIGRAPH_SHOW_DEFAULT_RADIUS = 2000.0f;
	constexpr float AIGRAPH_SHOW_DEFAULT_SECONDS = 60.0f;
	constexpr float AIGRAPH_SHOW_LIFT = 8.0f;        // Lines a little above the node.
	constexpr float AIGRAPH_SHOW_POST = 32.0f;       // Height of the node post.

	if (args.ArgC() < 4)
	{
		Msg(eDLL_T::SERVER, "usage: ai_graph_show x y z [radius %.0f] [hull 0..%d] [seconds %.0f]\n",
			AIGRAPH_SHOW_DEFAULT_RADIUS, MAX_HULLS - 1, AIGRAPH_SHOW_DEFAULT_SECONDS);
		return;
	}

	const CAI_NetworkManager* const pManager = AI_GetNetworkManager();
	const CAI_Network* const pNetwork = pManager ? *reinterpret_cast<CAI_Network* const*>(
		reinterpret_cast<uintp>(pManager) + AINETWORKMANAGER_NETWORK_OFFSET) : nullptr;

	if (!pNetwork || !pNetwork->m_pAInode)
	{
		Warning(eDLL_T::SERVER, "ai_graph_show: no AI network is loaded.\n");
		return;
	}

	const AIVector_t center{ static_cast<float>(atof(args.Arg(1))), static_cast<float>(atof(args.Arg(2))), static_cast<float>(atof(args.Arg(3))) };
	const float flRadius = args.ArgC() > 4 ? static_cast<float>(atof(args.Arg(4))) : AIGRAPH_SHOW_DEFAULT_RADIUS;
	const int nHull = args.ArgC() > 5 ? std::clamp(atoi(args.Arg(5)), 0, MAX_HULLS - 1) : 0;
	const float flSeconds = args.ArgC() > 6 ? static_cast<float>(atof(args.Arg(6))) : AIGRAPH_SHOW_DEFAULT_SECONDS;
	const float flRadius2 = flRadius * flRadius;

	int nNodes = 0;
	int nLinks = 0;

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode || AIN_DistanceSqr(pNode->m_vOrigin, center) > flRadius2)
			continue;

		++nNodes;
		const AIVector_t base{ pNode->m_vOrigin.x, pNode->m_vOrigin.y, pNode->m_vOrigin.z };
		const AIVector_t top{ base.x, base.y, base.z + AIGRAPH_SHOW_POST };
		v_NDebugOverlay__Line(&base, &top, 255, 255, 255, true, flSeconds);

		for (int j = 0; j < pNode->m_nLinks; ++j)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

			// Each link once, from its source node.
			if (!pLink || pLink->m_iSrcID != pNode->m_iID)
				continue;

			const CAI_Node* const pDest = pNetwork->GetNode(pLink->m_iDestID);

			if (!pDest)
				continue;

			const bool bUsable = (pLink->m_iAcceptedMoveTypes[nHull] & AI_LINK_MOVE_GROUND) != 0;
			const bool bOneWay = (pLink->m_LinkInfo & (1u << nHull)) != 0;
			const int r = bUsable ? (bOneWay ? 255 : 0) : 110;
			const int g = bUsable ? 255 : 110;
			const int b = bUsable ? 0 : 110;

			const AIVector_t a{ base.x, base.y, base.z + AIGRAPH_SHOW_LIFT };
			const AIVector_t e{ pDest->m_vOrigin.x, pDest->m_vOrigin.y, pDest->m_vOrigin.z + AIGRAPH_SHOW_LIFT };
			v_NDebugOverlay__Line(&a, &e, r, g, b, true, flSeconds);
			++nLinks;
		}
	}

	Msg(eDLL_T::SERVER, "ai_graph_show: %d nodes, %d links within %.0f of (%.0f %.0f %.0f), hull %d\n",
		nNodes, nLinks, flRadius, center.x, center.y, center.z, nHull);
}

static ConCommand ai_graph_show("ai_graph_show", AIGraph_Show_f,
	"Draws the loaded AI graph's links around a point: ai_graph_show x y z [radius] [hull] [seconds]", FCVAR_CHEAT);

ON_DLL_LOAD("server_local.dll", VAI_GraphBuild, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x0E99C0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 48 8B 05").GetPtr(v_NDebugOverlay__Line);
	LogFunAdr("NDebugOverlay::Line", v_NDebugOverlay__Line);
});
