//=============================================================================//
//
// Purpose: Zone pass of the node graph build, in place of the server's
//          InitZones (0x367EE0). The stock pass sizes each hull's zone x zone
//          bit vector before limiting the zone count, and CVarBitVec keeps its
//          bit and dword counts in 16 bits: past 1448 zones the dword count
//          wraps, the vector is allocated short and the closure (0x367E20)
//          reads past it (Kings Canyon with 600 traverse entities crashed at
//          server_local+0x367E6F). This pass floods the zones with the
//          server's own flood (0x367C90), limits them to what the loader reads,
//          and only then sizes the vector. docs/re/ai_graph.md "Zones".
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include <algorithm>
#include <vector>
#include "game/server/ai/ai_networkbuilder.h"


// InitZones stores the network in the build context's hull tester before
// flooding (`mov rax, [ctx+0xEF0]; mov [rax+38h], network`).
constexpr ptrdiff_t AIBUILDCONTEXT_HULLTESTER_OFFSET = 0xEF0;
constexpr ptrdiff_t AIHULLTESTER_NETWORK_OFFSET = 0x38;

//-----------------------------------------------------------------------------
// Purpose: the zones of one hull, flooded, limited and with their
//          connectivity (diagonal set, one-way links, transitive closure)
//-----------------------------------------------------------------------------
static void AIN_InitHullZones(CAI_Network* const pNetwork, const int nHull)
{
	const int nNodes = pNetwork->m_iNumNodes;
	CAI_Node** const ppNodes = pNetwork->m_pAInode;

	for (int i = 0; i < nNodes; ++i)
		ppNodes[i]->m_Zone[nHull] = ppNodes[i]->m_nLinks == 0 ? AI_NODE_ZONE_SOLO : 0;

	int nZones = 0;

	for (int i = 0; i < nNodes; ++i)
	{
		if (ppNodes[i]->m_Zone[nHull] == 0 &&
			CAI_NetworkBuilder::FloodFillZone(g_pAINearbyTable, ppNodes, ppNodes[i], AI_NODE_FIRST_ZONE + nZones, nHull))
		{
			++nZones;
		}
	}

	std::vector<int> nodeCount(nZones, 0);

	for (int i = 0; i < nNodes; ++i)
	{
		const int nZone = ppNodes[i]->m_Zone[nHull] - AI_NODE_FIRST_ZONE;

		if (nZone >= 0 && nZone < nZones)
			++nodeCount[nZone];
	}

	// Zone edges as the stock pass sets them: a link that leaves the node,
	// one-way for this hull, joins the node's zone to the other end's.
	std::vector<std::vector<int>> edges(nZones);
	std::vector<bool> hasEdge(nZones, false);
	const uint8 nOneWayBit = static_cast<uint8>(1u << nHull);

	for (int i = 0; i < nNodes; ++i)
	{
		const CAI_Node* const pNode = ppNodes[i];
		const int nFrom = pNode->m_Zone[nHull] - AI_NODE_FIRST_ZONE;

		for (int l = 0; l < pNode->m_nLinks; ++l)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[l];

			if (pLink->m_iSrcID != pNode->m_iID || (pLink->m_LinkInfo & nOneWayBit) == 0)
				continue;

			const CAI_Node* const pDest = pNetwork->GetNode(pLink->m_iDestID);
			const int nTo = pDest ? pDest->m_Zone[nHull] - AI_NODE_FIRST_ZONE : -1;

			if (nFrom < 0 || nTo < 0 || nFrom == nTo)
				continue;

			edges[nFrom].push_back(nTo);
			hasEdge[nFrom] = hasEdge[nTo] = true;
		}
	}

	// Zones that can matter (more than one node, or a connection to another
	// zone), largest first, up to what the loader reads.
	std::vector<int> keep;
	int nSingle = 0;

	for (int z = 0; z < nZones; ++z)
	{
		if (nodeCount[z] > 1 || hasEdge[z])
			keep.push_back(z);
		else
			++nSingle;
	}

	std::stable_sort(keep.begin(), keep.end(), [&](const int a, const int b) { return nodeCount[a] > nodeCount[b]; });
	const int nSmall = std::max(0, static_cast<int>(keep.size()) - AI_MAX_ZONES_PER_HULL);
	keep.resize(std::min(static_cast<int>(keep.size()), AI_MAX_ZONES_PER_HULL));
	std::sort(keep.begin(), keep.end());

	const int nKept = static_cast<int>(keep.size());
	std::vector<int> newZone(nZones, -1);

	for (int k = 0; k < nKept; ++k)
		newZone[keep[k]] = k;

	int nExcludedNodes = 0;

	for (int i = 0; i < nNodes; ++i)
	{
		CAI_Node* const pNode = ppNodes[i];
		const int nZone = pNode->m_Zone[nHull] - AI_NODE_FIRST_ZONE;

		if (nZone < 0 || nZone >= nZones)
			continue;

		if (newZone[nZone] < 0)
		{
			pNode->m_Zone[nHull] = AI_NODE_ZONE_EXCLUDED;
			++nExcludedNodes;
		}
		else
		{
			pNode->m_Zone[nHull] = AI_NODE_FIRST_ZONE + newZone[nZone];
		}
	}

	CAI_VarBitVec& bitVec = pNetwork->m_HullZoneConnectivity[nHull];
	bitVec.Resize(static_cast<unsigned int>(nKept * nKept), 1);
	uint32* const pBits = bitVec.m_pData ? bitVec.m_pData : &bitVec.m_iInline;
	memset(pBits, 0, sizeof(uint32) * bitVec.m_nDWords);

	// Reachability over every zone, dropped ones included, so a connection
	// through a dropped zone is kept between the kept ones.
	std::vector<int> seen(nZones, -1);
	std::vector<int> stack;

	for (int k = 0; k < nKept; ++k)
	{
		stack.assign(1, keep[k]);
		seen[keep[k]] = k;

		while (!stack.empty())
		{
			const int z = stack.back();
			stack.pop_back();

			if (newZone[z] >= 0)
			{
				const int nBit = k * nKept + newZone[z];
				pBits[nBit >> 5] |= 1u << (nBit & 31);
			}

			for (const int o : edges[z])
			{
				if (seen[o] != k)
				{
					seen[o] = k;
					stack.push_back(o);
				}
			}
		}
	}

	pNetwork->m_iNumZones[nHull] = nKept;
	Msg(eDLL_T::SERVER, "aigraph zones: hull %d: %d zones -> %d (%d single-node zones and %d smallest zones excluded, %d nodes)\n",
		nHull, nZones, nKept, nSingle, nSmall, nExcludedNodes);
}

//-----------------------------------------------------------------------------
// Purpose: zone pass over every hull
//-----------------------------------------------------------------------------
void AIN_InitZones(CAI_Network* const pNetwork)
{
	if (pNetwork->m_iNumNodes <= 0)
		return;

	const intp pHullTester = *reinterpret_cast<intp*>(*g_pAIBuildContext + AIBUILDCONTEXT_HULLTESTER_OFFSET);
	*reinterpret_cast<CAI_Network**>(pHullTester + AIHULLTESTER_NETWORK_OFFSET) = pNetwork;

	for (int nHull = 0; nHull < MAX_HULLS; ++nHull)
		AIN_InitHullZones(pNetwork, nHull);
}
