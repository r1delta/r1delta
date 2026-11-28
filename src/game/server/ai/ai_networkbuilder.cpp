//=============================================================================//
//
// Purpose: Reconstructed full build of the node graph: the order of the
//          server's build stages, the builder's tables and the script
//          callback that fills the per node script data.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include "vscript/vscript.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/ai_graphbuild.h"
#include "tier1/utlmemory.h"
#include "cmodel.h"

template<class T, class I>
void CUtlMemory<T, I>::Grow(void* pMemory, int nNum) requires (std::is_same_v<T, int> && std::is_same_v<I, intp>)
{
	CUtlMemory_int__Grow(static_cast<CServerUtlVector<int>*>(pMemory), nNum);
}

template<class T>
void CServerUtlVector<T>::Purge() requires std::is_same_v<T, CAI_VarBitVec>
{
	CUtlVector_CVarBitVec__Purge(this);
}
template<class T>
int CServerUtlVector<T>::InsertMultipleBefore(int nElem, int nNum) requires std::is_same_v<T, CAI_VarBitVec>
{
	return CUtlVector_CVarBitVec__InsertMultipleBefore(this, nElem, nNum);
}

static const SQChar* const AIN_BUILT_CALLBACK = "CodeCallback_AINFileBuilt";

//-----------------------------------------------------------------------------
// Purpose: logs a build stage (developer output)
//-----------------------------------------------------------------------------
void AIN_LogBuildStage(const char* const pszStage, const CAI_Network* const pNetwork)
{
	DevMsg(eDLL_T::SERVER, "AINBUILD: %s network=%p nodes=%d scriptVersion=%d\n",
		pszStage,
		static_cast<const void*>(pNetwork),
		pNetwork ? pNetwork->m_iNumNodes : -1,
		pNetwork ? pNetwork->m_iScriptVersion : 0);

	AIGraphBuild_OnStage(pszStage);
}

//-----------------------------------------------------------------------------
// Purpose: bit access on a bit vector and on a table of them
//-----------------------------------------------------------------------------
static uint32* AIN_GetBitVecData(CAI_VarBitVec& bitVec)
{
	return bitVec.m_pData ? bitVec.m_pData : &bitVec.m_iInline;
}

static bool AIN_TestBit(CAI_VarBitVec& bitVec, const int nBit)
{
	if (nBit < 0 || nBit >= bitVec.m_nBits)
		return false;

	return (AIN_GetBitVecData(bitVec)[nBit >> 5] & (1u << (nBit & 31))) != 0;
}

static void AIN_SetBit(CAI_VarBitVec& bitVec, const int nBit, const bool bValue)
{
	if (nBit < 0 || nBit >= bitVec.m_nBits)
		return;

	uint32& nWord = AIN_GetBitVecData(bitVec)[nBit >> 5];
	const uint32 nMask = 1u << (nBit & 31);

	if (bValue)
		nWord |= nMask;
	else
		nWord &= ~nMask;
}

bool AIN_TestTableBit(const CServerUtlVector<CAI_VarBitVec>* const pTable, const int nRow, const int nBit)
{
	if (nRow < 0 || nRow >= pTable->m_Size || !pTable->m_pMemory)
		return false;

	return AIN_TestBit(pTable->m_pMemory[nRow], nBit);
}

void AIN_SetTableBit(CServerUtlVector<CAI_VarBitVec>* const pTable, const int nRow, const int nBit, const bool bValue)
{
	if (nRow < 0 || nRow >= pTable->m_Size || !pTable->m_pMemory)
		return;

	AIN_SetBit(pTable->m_pMemory[nRow], nBit, bValue);
}

//-----------------------------------------------------------------------------
// Purpose: hull 0 connectivity between two nodes, cached in the builder's
//          tables under the lower node id
//-----------------------------------------------------------------------------
bool AIN_IsGroundConnected(CAI_Node* const pNodeA, CAI_Node* const pNodeB)
{
	if (!pNodeA || !pNodeB)
		return false;

	CAI_Node* pLow = pNodeA;
	CAI_Node* pHigh = pNodeB;

	if (pLow->m_iID > pHigh->m_iID)
		std::swap(pLow, pHigh);

	if (AIN_TestTableBit(g_pAIHullTestedTable, pLow->m_iID, pHigh->m_iID))
		return AIN_TestTableBit(g_pAIHullConnectedTable, pLow->m_iID, pHigh->m_iID);

	const bool bConnected = (CAI_NetworkBuilder::ComputeConnection(nullptr, pLow, pHigh, 0) & 1) != 0;

	AIN_SetTableBit(g_pAIHullTestedTable, pLow->m_iID, pHigh->m_iID, true);
	AIN_SetTableBit(g_pAIHullConnectedTable, pLow->m_iID, pHigh->m_iID, bConnected);

	return bConnected;
}

//-----------------------------------------------------------------------------
// Purpose: links a dynamic link controls count as tested and not connected
//-----------------------------------------------------------------------------
static void AIN_MarkDynamicLinksUnconnected(CAI_Network* const pNetwork)
{
	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode || !pNode->m_pLinks)
			continue;

		for (int j = 0; j < pNode->m_nLinks; ++j)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

			if (!pLink || !pLink->m_pDynamicLink)
				continue;

			const int iSrc = pLink->m_iSrcID;
			const int iDest = pLink->m_iDestID;

			if (iSrc < 0 || iDest < 0 || iSrc >= pNetwork->m_iNumNodes || iDest >= pNetwork->m_iNumNodes)
				continue;

			AIN_SetTableBit(g_pAIHullTestedTable, iSrc, iDest, true);
			AIN_SetTableBit(g_pAIHullConnectedTable, iSrc, iDest, false);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: sizes a bit vector and clears it
//-----------------------------------------------------------------------------
static void AIN_ResizeAndClear(CAI_VarBitVec* const pBitVec, const int nBits)
{
	pBitVec->Resize(static_cast<unsigned int>(std::max(0, nBits)), 0);

	if (pBitVec->m_pData)
		memset(pBitVec->m_pData, 0, sizeof(uint32) * pBitVec->m_nDWords);
	else
		pBitVec->m_iInline = 0;
}

//-----------------------------------------------------------------------------
// Purpose: gives a table one cleared row of nNodes bits per node
//-----------------------------------------------------------------------------
static void AIN_ResizeAndClearTable(CServerUtlVector<CAI_VarBitVec>* const pTable, const int nNodes)
{
	pTable->Purge();
	pTable->InsertMultipleBefore(pTable->m_Size, nNodes);

	if (!pTable->m_pMemory)
		return;

	for (int i = 0; i < nNodes; ++i)
		AIN_ResizeAndClear(&pTable->m_pMemory[i], nNodes);
}

static void AIN_InitBuildTables(const CAI_Network* const pNetwork)
{
	const int nNodes = std::max(0, pNetwork->m_iNumNodes);

	AIN_ResizeAndClear(g_pAIDidSetNeighborsTable, nNodes);
	AIN_ResizeAndClearTable(g_pAINeighborsTable, nNodes);
	AIN_ResizeAndClearTable(g_pAINearbyTable, nNodes);
	AIN_ResizeAndClearTable(g_pAIHullTestedTable, nNodes);
	AIN_ResizeAndClearTable(g_pAIHullConnectedTable, nNodes);
}

static void AIN_ShutdownBuildTables()
{
	g_pAINeighborsTable->Purge();
	AIN_ResizeAndClear(g_pAIDidSetNeighborsTable, 0);
}

//-----------------------------------------------------------------------------
// Purpose: appends to one of the server's CUtlVector<int>
//-----------------------------------------------------------------------------
bool AIN_AppendInt(CServerUtlVector<int>* const pVector, const int nValue)
{
	if ((pVector->m_Size + 1) > pVector->m_nAllocationCount)
		CUtlMemory<int>::Grow(pVector, 1);

	if (!pVector->m_pMemory)
		return false;

	pVector->m_pMemory[pVector->m_Size++] = nValue;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: path cluster by index, or null
//-----------------------------------------------------------------------------
CAI_Cluster* AIN_GetCluster(const int nIndex)
{
	if (!g_pAIPathClusters->m_pMemory || nIndex < 0 || nIndex >= g_pAIPathClusters->m_Size)
		return nullptr;

	return g_pAIPathClusters->m_pMemory[nIndex];
}

//-----------------------------------------------------------------------------
// Purpose: drops every link of a node but the traverse links, which the map
//          entity passes created and the link stage does not recreate
//-----------------------------------------------------------------------------
static void AIN_KeepTraverseLinks(CAI_Node* const pNode)
{
	if (!pNode)
		return;

	if (!pNode->m_pLinks || pNode->m_nLinks <= 0)
	{
		pNode->m_nLinks = 0;
		return;
	}

	int nKept = 0;

	for (int i = 0; i < pNode->m_nLinks; ++i)
	{
		CAI_NodeLink* const pLink = pNode->m_pLinks[i];

		if (pLink && (pLink->m_iAcceptedMoveTypes[0] & AI_LINK_MOVE_TRAVERSE_MASK))
			pNode->m_pLinks[nKept++] = pLink;
	}

	pNode->m_nLinks = nKept;
}

//-----------------------------------------------------------------------------
// Purpose: marks every node reachable over two way links from a flood seed
//-----------------------------------------------------------------------------
static void AIN_FloodFillReachable(CAI_Network* const pNetwork)
{
	std::vector<CAI_Node*> stack;

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pSeed = pNetwork->m_pAInode[i];

		if (!(pSeed->m_eNodeInfo & bits_NODE_INFO_FLOOD_SEED) || (pSeed->m_eNodeInfo & bits_NODE_INFO_FLOOD_REACHED))
			continue;

		pSeed->m_eNodeInfo |= bits_NODE_INFO_FLOOD_REACHED;
		stack.push_back(pSeed);

		while (!stack.empty())
		{
			const CAI_Node* const pNode = stack.back();
			stack.pop_back();

			for (int j = 0; j < pNode->m_nLinks; ++j)
			{
				const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

				if (pLink->IsOneWay() || !(pLink->m_iAcceptedMoveTypes[0] & AI_LINK_MOVE_FLOOD_MASK))
					continue;

				const int iOther = (pLink->m_iSrcID == pNode->m_iID) ? pLink->m_iDestID : pLink->m_iSrcID;
				CAI_Node* const pOther = pNetwork->m_pAInode[iOther];

				if (pOther->m_eNodeInfo & bits_NODE_INFO_FLOOD_REACHED)
					continue;

				pOther->m_eNodeInfo |= bits_NODE_INFO_FLOOD_REACHED;
				stack.push_back(pOther);
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: runs CodeCallback_AINFileBuilt in the server VM; a missing
//          callback is not an error
//-----------------------------------------------------------------------------
static bool AIN_RunBuiltCallback(CAI_Network* const pNetwork)
{
	CSquirrelVM* const s = Script_GetScriptHandle(SQCONTEXT::SERVER);

	if (!s)
	{
		Warning(eDLL_T::SERVER, "buildain: no server SQVM; cannot call %s.\n", AIN_BUILT_CALLBACK);
		return false;
	}

	pNetwork->m_iScriptVersion = AINET_SCRIPT_VERSION_UNSET;

	const HSCRIPT hCallback = s->LookupFunction(AIN_BUILT_CALLBACK, nullptr);

	if (!hCallback)
	{
		Warning(eDLL_T::SERVER, "buildain: could not find script function %s.\n", AIN_BUILT_CALLBACK);
		return true;
	}

	s->ReleaseFunction(hCallback);

	if (!Script_CallRootFunction(SQCONTEXT::SERVER, AIN_BUILT_CALLBACK))
	{
		Warning(eDLL_T::SERVER, "buildain: %s failed.\n", AIN_BUILT_CALLBACK);
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the build stages after the builder started; false on failure
//-----------------------------------------------------------------------------
static bool AIN_RunBuildStages(CAI_Network* const pNetwork, const bool bRunScriptCallback)
{
	AIN_LogBuildStage("full-before-node-positions", pNetwork);
	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
			continue;

		if (pNode->m_eNodeType == NODE_CLIMB)
			CAI_NetworkBuilder::InitClimbNodePosition(nullptr, pNetwork, pNode);
		else if (pNode->m_eNodeType == NODE_GROUND && !(pNode->m_eNodeInfo & bits_NODE_INFO_KEEP_POSITION))
			CAI_NetworkBuilder::InitGroundNodePosition(nullptr, pNetwork, pNode);
	}

	AIN_LogBuildStage("full-before-path-points", pNetwork);
	AIN_AddPathPointNodes(pNetwork);

	AIN_LogBuildStage("full-before-traverse-nodes", pNetwork);
	AIN_AddTraverseNodes(pNetwork);

	AIN_LogBuildStage("full-before-indoor-areas", pNetwork);
	AIN_MarkIndoorNodes(pNetwork);

	AIN_LogBuildStage("full-before-safety", pNetwork);
	AIN_ComputeNodeSafety(pNetwork);

	AIN_LogBuildStage("full-before-neighbor-tables", pNetwork);
	AIN_InitBuildTables(pNetwork);

	AIN_LogBuildStage("full-before-neighbors", pNetwork);
	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (pNode)
			CAI_NetworkBuilder::InitNeighbors(nullptr, pNetwork, pNode);
	}

	AIN_LogBuildStage("full-before-dynamic-links", pNetwork);
	CAI_NetworkBuilder::ForceDynamicLinkNeighbors();

	AIN_LogBuildStage("full-before-links", pNetwork);
	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
		AIN_KeepTraverseLinks(pNetwork->m_pAInode[i]);

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (pNode)
			CAI_NetworkBuilder::InitLinks(nullptr, pNetwork, pNode);
	}

	AIN_LinkCacheSave();

	AIN_LogBuildStage("full-before-zones", pNetwork);
	AIN_InitZones(pNetwork);
	AIN_FloodFillReachable(pNetwork);

	AIN_LogBuildStage("full-before-dynamic-link-init", pNetwork);
	*g_pbAIDynamicLinksInitialized = false;
	CAI_DynamicLink::InitDynamicLinks();
	AIN_MarkDynamicLinksUnconnected(pNetwork);

	AIN_LogBuildStage("full-before-unknown-node-tail", pNetwork);
	if (!AIN_BuildClusters(pNetwork))
		return false;

	AIN_LogBuildStage("full-before-unknown-node-tail-refine", pNetwork);
	if (!AIN_RefineClusters(pNetwork))
		return false;

	AIN_LogBuildStage("full-before-unknown-node-tail-repair", pNetwork);
	if (!AIN_RepairClusterConnectivity(pNetwork))
		return false;

	AIN_LogBuildStage("full-before-unknown-link-tail", pNetwork);
	if (!AIN_BuildClusterLinks(pNetwork))
		return false;

	CAI_NetworkManager::FixupHints();

	if (bRunScriptCallback)
	{
		AIN_LogBuildStage("full-before-script-callback", pNetwork);

		if (!AIN_RunBuiltCallback(pNetwork))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: runs every stage of the build on the network
//-----------------------------------------------------------------------------
bool AIN_RunFullBuild(CAI_Network* const pNetwork, const bool bRunScriptCallback)
{
	if (!pNetwork || !pNetwork->m_pAInode || pNetwork->m_iNumNodes <= 0)
	{
		Warning(eDLL_T::SERVER, "buildain: no valid AI network to build.\n");
		return false;
	}

	AIN_LogBuildStage("full-before-build-helper", pNetwork);
	CAI_NetworkBuilder::Rebuild();

	*g_pAIBuildContext = CAI_NetworkBuilder::BeginBuild();
	*g_ppAIBuildNetwork = pNetwork;

	const bool bBuilt = AIN_RunBuildStages(pNetwork, bRunScriptCallback);

	AIN_LogBuildStage("full-before-cleanup", pNetwork);
	AIN_ShutdownBuildTables();
	CAI_NetworkBuilder::EndBuild();
	*g_ppAIBuildNetwork = nullptr;
	AIN_LogBuildStage("full-after-cleanup", pNetwork);

	return bBuilt;
}
///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VAI_NetworkBuilder, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x31CE90, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 8D 42 1F").GetPtr(CVarBitVec__Resize);
		Module_CheckedRVA(g_ServerDll, 0x36BC30, "48 89 5C 24 18 48 89 6C 24 20 41 56 48 83 EC 20 8B 41 18 4C 8B F1").GetPtr(CUtlVector_CVarBitVec__Purge);
		Module_CheckedRVA(g_ServerDll, 0x36C150, "48 89 5C 24 10 48 89 74 24 18 41 56 48 83 EC 20 49 63 D8 48 8B F1").GetPtr(CUtlVector_CVarBitVec__InsertMultipleBefore);
		Module_CheckedRVA(g_ServerDll, 0x0913C0, "40 53 48 83 EC 20 4C 8B 49 10 48 8B D9 4D 85 C9 0F 88 A3 00 00 00").GetPtr(CUtlMemory_int__Grow);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x36AF80, "48 83 EC 28 8B 05 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 89 5C 24 30 33 DB").GetPtr(AIPathClusters__Purge);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x36AEF0, "48 83 EC 28 48 89 5C 24 30 33 DB 39 1D ?? ?? ?? ?? 7E 35").GetPtr(AIClusterLinks__Purge);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x36BD90, "48 83 EC 28 4C 8B 0D ?? ?? ?? ?? 4D 85 C9 0F 88 B3 00 00 00").GetPtr(AIPathClusters__Grow);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x36B460, "40 53 48 83 EC 20 4C 8B 05 ?? ?? ?? ?? 48 8B DA 4C 3B C2 7D 58").GetPtr(AIClusterLinks__EnsureCapacity);
		// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
		Module_CheckedRVA(g_ServerDll, 0x36D610, "48 83 EC 28 4C 8B 0D ?? ?? ?? ?? 4D 85 C9 0F 88 B3 00 00 00").GetPtr(AITraverseNodes__Grow);
		Module_CheckedRVA(g_ServerDll, 0x091880, "F3 41 0F 10 00 33 C0 F3 0F 5C 02 4C 8B D1 F3 0F 11 41 10").GetPtr(Ray_t__Init);
		Module_CheckedRVA(g_ServerDll, 0x263AF0, "48 89 5C 24 08 57 48 81 EC 80 00 00 00 F3 0F 10 42 08 48 8B FA").GetPtr(v_UTIL_TraceLine);
		g_pAIHulls = g_ServerDll.Offset(0x7AB250).RCast<const uintp*>();
		g_ppEngineTraceServer = g_ServerDll.Offset(0xC31110).RCast<void**>();
		g_pAINearbyTable = g_ServerDll.Offset(0xD416D0).RCast<CServerUtlVector<CAI_VarBitVec>*>();
		g_pAIHullTestedTable = g_ServerDll.Offset(0xD416F0).RCast<CServerUtlVector<CAI_VarBitVec>*>();
		g_pAIHullConnectedTable = g_ServerDll.Offset(0xD41710).RCast<CServerUtlVector<CAI_VarBitVec>*>();
		g_pAINeighborsTable = g_ServerDll.Offset(0xD41730).RCast<CServerUtlVector<CAI_VarBitVec>*>();
		g_pAIDidSetNeighborsTable = g_ServerDll.Offset(0xD41750).RCast<CAI_VarBitVec*>();
		g_pAIBuildContext = g_ServerDll.Offset(0xD41760).RCast<int64*>();
		g_ppAIBuildNetwork = g_ServerDll.Offset(0xD41768).RCast<CAI_Network**>();
		g_pbAIDynamicLinksInitialized = g_ServerDll.Offset(0xC3181D).RCast<bool*>();
		g_pAITraverseNodes = g_ServerDll.Offset(0xD41AA0).RCast<CServerUtlVector<CAI_TraverseNode>*>();
		g_pAIPathClusters = g_ServerDll.Offset(0xD41AD0).RCast<CServerUtlVector<CAI_Cluster*>*>();
		g_pAIClusterLinks = g_ServerDll.Offset(0xD41AF0).RCast<CServerUtlVector<CAI_ClusterLink*>*>();
		LogFunAdr("CVarBitVec::Resize", CVarBitVec__Resize);
		LogFunAdr("CUtlVector<CVarBitVec>::Purge", CUtlVector_CVarBitVec__Purge);
		LogFunAdr("CUtlVector<CVarBitVec>::InsertMultipleBefore", CUtlVector_CVarBitVec__InsertMultipleBefore);
		LogFunAdr("CUtlMemory<int>::Grow", CUtlMemory_int__Grow);
		LogFunAdr("g_AIPathClusters::Purge", AIPathClusters__Purge);
		LogFunAdr("g_AIClusterLinks::Purge", AIClusterLinks__Purge);
		LogFunAdr("g_AIPathClusters::Grow", AIPathClusters__Grow);
		LogFunAdr("g_AIClusterLinks::EnsureCapacity", AIClusterLinks__EnsureCapacity);
		LogFunAdr("g_AITraverseNodes::Grow", AITraverseNodes__Grow);
		LogFunAdr("Ray_t::Init", Ray_t__Init);
		LogFunAdr("UTIL_TraceLine", v_UTIL_TraceLine);
		LogVarAdr("g_pAIHulls", g_pAIHulls);
		LogVarAdr("enginetrace", g_ppEngineTraceServer);
		LogVarAdr("g_AINearbyTable", g_pAINearbyTable);
		LogVarAdr("g_AIHullTestedTable", g_pAIHullTestedTable);
		LogVarAdr("g_AIHullConnectedTable", g_pAIHullConnectedTable);
		LogVarAdr("g_AINeighborsTable", g_pAINeighborsTable);
		LogVarAdr("g_AIDidSetNeighborsTable", g_pAIDidSetNeighborsTable);
		LogVarAdr("g_AIBuildContext", g_pAIBuildContext);
		LogVarAdr("g_pAIBuildNetwork", g_ppAIBuildNetwork);
		LogVarAdr("g_bAIDynamicLinksInitialized", g_pbAIDynamicLinksInitialized);
		LogVarAdr("g_AITraverseNodes", g_pAITraverseNodes);
		LogVarAdr("g_AIPathClusters", g_pAIPathClusters);
		LogVarAdr("g_AIClusterLinks", g_pAIClusterLinks);
});
