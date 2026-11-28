//=============================================================================//
//
// Purpose: Cluster links of the node graph build: one link per pair of
//          clusters that node links connect, with the move bits each way,
//          and the redundant flag for links a shorter route covers.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include <algorithm>
#include "game/server/ai/ai_networkbuilder.h"

// Limits that stop the pass on a corrupt graph.
constexpr int AIN_CLUSTER_LINK_MIN_BUDGET = 10000;
constexpr int AIN_CLUSTER_LINK_BUDGET_PER_NODE_PAIR = 16;
constexpr int AIN_MAX_PLAUSIBLE_NODE_LINKS = 4096;

// A cluster link is redundant when another link of the cluster leaves in
// a direction within 22.5 degrees of it and that cluster links onward.
constexpr float AIN_REDUNDANT_LINK_COSINE = 0.9238795f;

//-----------------------------------------------------------------------------
// Purpose: helpers
//-----------------------------------------------------------------------------
static CAI_ClusterLink* AIN_GetClusterLink(const int nIndex)
{
	if (!g_pAIClusterLinks->m_pMemory || nIndex < 0 || nIndex >= g_pAIClusterLinks->m_Size)
		return nullptr;

	return g_pAIClusterLinks->m_pMemory[nIndex];
}

static int AIN_ClusterLinkOther(const CAI_ClusterLink* const pLink, const int nCluster)
{
	return (pLink->m_iSrcID == nCluster) ? pLink->m_iDestID : pLink->m_iSrcID;
}

static AIVector_t AIN_ClusterDelta(const CAI_Cluster* const pFrom, const CAI_Cluster* const pTo)
{
	return AIVector_t{ pTo->m_vOrigin.x - pFrom->m_vOrigin.x, pTo->m_vOrigin.y - pFrom->m_vOrigin.y, pTo->m_vOrigin.z - pFrom->m_vOrigin.z };
}

static float AIN_Length(const AIVector_t& v)
{
	return sqrtf(((v.x * v.x) + (v.y * v.y)) + (v.z * v.z));
}

//-----------------------------------------------------------------------------
// Purpose: adds a cluster link index to a cluster once
//-----------------------------------------------------------------------------
static bool AIN_AddClusterLinkRef(CAI_Cluster* const pCluster, const int nLink)
{
	const CServerUtlVector<int>& links = pCluster->m_Links;

	if (links.m_pMemory && std::find(links.m_pMemory, links.m_pMemory + std::max(0, links.m_Size), nLink) != links.m_pMemory + std::max(0, links.m_Size))
		return true;

	return AIN_AppendInt(&pCluster->m_Links, nLink);
}

//-----------------------------------------------------------------------------
// Purpose: returns the link between two clusters and its index, or null
//-----------------------------------------------------------------------------
static CAI_ClusterLink* AIN_FindClusterLink(const CAI_Cluster* const pA, const CAI_Cluster* const pB, int& nIndex)
{
	for (int i = 0; i < g_pAIClusterLinks->m_Size; ++i)
	{
		CAI_ClusterLink* const pLink = g_pAIClusterLinks->m_pMemory[i];

		if (!pLink)
			continue;

		if ((pLink->m_iSrcID == pA->m_nIndex && pLink->m_iDestID == pB->m_nIndex)
			|| (pLink->m_iSrcID == pB->m_nIndex && pLink->m_iDestID == pA->m_nIndex))
		{
			nIndex = i;
			return pLink;
		}
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: creates a link from one cluster to another
//-----------------------------------------------------------------------------
static bool AIN_CreateClusterLink(CAI_Cluster* const pFrom, CAI_Cluster* const pTo, const bool bOneWay, const char nMoves)
{
	CAI_ClusterLink* const pLink = static_cast<CAI_ClusterLink*>(v_ServerOperatorNew(sizeof(CAI_ClusterLink)));

	if (!pLink)
		return false;

	memset(pLink, 0, sizeof(CAI_ClusterLink));
	pLink->m_iSrcID = static_cast<short>(pFrom->m_nIndex);
	pLink->m_iDestID = static_cast<short>(pTo->m_nIndex);
	pLink->m_flDistance = AIN_Length(AIN_ClusterDelta(pFrom, pTo));
	pLink->m_nFlags = 0;
	pLink->m_nSrcMoves = nMoves;
	pLink->m_nDestMoves = bOneWay ? '\0' : nMoves;

	const int nIndex = g_pAIClusterLinks->m_Size;

	if (g_pAIClusterLinks->m_nAllocationCount < static_cast<int64>(nIndex) + 1)
		AIClusterLinks__EnsureCapacity(nullptr, static_cast<int64>(nIndex) + 1);

	if (!g_pAIClusterLinks->m_pMemory)
		return false;

	g_pAIClusterLinks->m_pMemory[nIndex] = pLink;
	g_pAIClusterLinks->m_Size = nIndex + 1;

	if (!AIN_AddClusterLinkRef(pFrom, nIndex))
		return false;

	return bOneWay || AIN_AddClusterLinkRef(pTo, nIndex);
}

//-----------------------------------------------------------------------------
// Purpose: true when a cluster has a link to another that can be walked
//          from the destination side
//-----------------------------------------------------------------------------
static bool AIN_ClusterLinksTo(const CAI_Cluster* const pFrom, const CAI_Cluster* const pTo)
{
	if (!pFrom->m_Links.m_pMemory)
		return false;

	for (int i = 0; i < pFrom->m_Links.m_Size; ++i)
	{
		const CAI_ClusterLink* const pLink = AIN_GetClusterLink(pFrom->m_Links.m_pMemory[i]);

		if (!pLink || pLink->m_nDestMoves == 0)
			continue;

		if (AIN_ClusterLinkOther(pLink, pFrom->m_nIndex) == pTo->m_nIndex)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: of two links of a cluster that leave in about the same direction
//          where the nearer target links on to the farther one, flags the
//          longer one redundant
//-----------------------------------------------------------------------------
static void AIN_MarkRedundantClusterLinks(const CAI_Cluster* const pCluster)
{
	const int* const pRefs = pCluster->m_Links.m_pMemory;

	if (!pRefs)
		return;

	for (int i = 0; i < pCluster->m_Links.m_Size; ++i)
	{
		CAI_ClusterLink* const pLink = AIN_GetClusterLink(pRefs[i]);

		if (!pLink || (pLink->m_nFlags & AI_CLUSTER_LINK_REDUNDANT))
			continue;

		const CAI_Cluster* const pLinked = AIN_GetCluster(AIN_ClusterLinkOther(pLink, pCluster->m_nIndex));

		if (!pLinked)
			continue;

		const AIVector_t vLink = AIN_ClusterDelta(pCluster, pLinked);
		const float flLinkLength = AIN_Length(vLink);

		if (flLinkLength <= 0.0f)
			continue;

		const AIVector_t vLinkDir = { vLink.x / flLinkLength, vLink.y / flLinkLength, vLink.z / flLinkLength };

		for (int j = 0; j < pCluster->m_Links.m_Size; ++j)
		{
			if (pRefs[j] == pRefs[i])
				continue;

			CAI_ClusterLink* const pOtherLink = AIN_GetClusterLink(pRefs[j]);

			if (!pOtherLink || (pOtherLink->m_nFlags & AI_CLUSTER_LINK_REDUNDANT))
				continue;

			const CAI_Cluster* const pOther = AIN_GetCluster(AIN_ClusterLinkOther(pOtherLink, pCluster->m_nIndex));

			if (!pOther || !AIN_ClusterLinksTo(pOther, pLinked))
				continue;

			const AIVector_t vOther = AIN_ClusterDelta(pCluster, pOther);
			const float flOtherLength = AIN_Length(vOther);

			if (flOtherLength <= 0.0f)
				continue;

			const float flDot = ((vOther.x / flOtherLength) * vLinkDir.x)
				+ ((vOther.y / flOtherLength) * vLinkDir.y)
				+ ((vOther.z / flOtherLength) * vLinkDir.z);

			if (flDot < AIN_REDUNDANT_LINK_COSINE)
				continue;

			if (flOtherLength >= flLinkLength)
			{
				pOtherLink->m_nFlags |= AI_CLUSTER_LINK_REDUNDANT;
			}
			else
			{
				pLink->m_nFlags |= AI_CLUSTER_LINK_REDUNDANT;
				break;
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: builds the links between clusters from the node links of their
//          members
//-----------------------------------------------------------------------------
bool AIN_BuildClusterLinks(CAI_Network* const pNetwork)
{
	AIClusterLinks__Purge();

	CAI_Cluster** const pClusters = g_pAIPathClusters->m_pMemory;

	if (!pClusters)
		return false;

	const int nClusters = g_pAIPathClusters->m_Size;

	for (int i = 0; i < nClusters; ++i)
	{
		if (pClusters[i])
			pClusters[i]->m_Links.m_Size = 0;
	}

	const int64 nNodes = pNetwork->m_iNumNodes;
	int64 nBudget = std::max<int64>(AIN_CLUSTER_LINK_MIN_BUDGET, nNodes * nNodes * AIN_CLUSTER_LINK_BUDGET_PER_NODE_PAIR);

	for (int i = 0; i < nClusters; ++i)
	{
		CAI_Cluster* const pCluster = pClusters[i];

		if (!pCluster || !pCluster->m_Nodes.m_pMemory || pCluster->m_Nodes.m_Size <= 0)
			continue;

		for (int nMember = 0; nMember < pCluster->m_Nodes.m_Size; ++nMember)
		{
			if (--nBudget <= 0)
			{
				Warning(eDLL_T::SERVER, "buildain: unknown-link-tail operation budget exhausted at side %d member %d.\n", pCluster->m_nIndex, nMember);
				return false;
			}

			const CAI_Node* const pNode = AI_FindNodeByID(pNetwork, pCluster->m_Nodes.m_pMemory[nMember]);

			if (!pNode || !pNode->m_pLinks || pNode->m_nLinks <= 0)
				continue;

			if (pNode->m_nLinks > AIN_MAX_PLAUSIBLE_NODE_LINKS)
			{
				Warning(eDLL_T::SERVER, "buildain: refusing unknown-link-tail node %d with implausible linkcount %d.\n", pNode->m_iID, pNode->m_nLinks);
				return false;
			}

			for (int nLink = 0; nLink < pNode->m_nLinks; ++nLink)
			{
				if (--nBudget <= 0)
				{
					Warning(eDLL_T::SERVER, "buildain: unknown-link-tail operation budget exhausted at side %d node %d link %d.\n", pCluster->m_nIndex, pNode->m_iID, nLink);
					return false;
				}

				const CAI_NodeLink* const pNodeLink = pNode->m_pLinks[nLink];

				if (!pNodeLink)
					continue;

				const uint8 nMoves = pNodeLink->m_iAcceptedMoveTypes[0];

				if (!(nMoves & AI_LINK_MOVE_CLUSTER_MASK))
					continue;

				const int iOther = (pNodeLink->m_iSrcID == pNode->m_iID) ? pNodeLink->m_iDestID : pNodeLink->m_iSrcID;
				const CAI_Node* const pOtherNode = AI_FindNodeByID(pNetwork, iOther);

				if (!pOtherNode || pOtherNode->m_iCluster == -1 || pOtherNode->m_iCluster == pCluster->m_nIndex)
					continue;

				CAI_Cluster* const pOther = AIN_GetCluster(pOtherNode->m_iCluster);

				if (!pOther)
					continue;

				const bool bOneWay = pNodeLink->IsOneWay();

				if (bOneWay && pNodeLink->m_iSrcID != pNode->m_iID)
					continue;

				int nExisting = -1;
				CAI_ClusterLink* const pExisting = AIN_FindClusterLink(pCluster, pOther, nExisting);

				if (pExisting)
				{
					if (!bOneWay && !AIN_AddClusterLinkRef(pCluster, nExisting))
						return false;

					if (pExisting->m_iSrcID == pCluster->m_nIndex)
						pExisting->m_nSrcMoves |= static_cast<char>(nMoves);
					else if (pExisting->m_iDestID == pCluster->m_nIndex)
						pExisting->m_nDestMoves |= static_cast<char>(nMoves);

					continue;
				}

				if (!AIN_CreateClusterLink(pCluster, pOther, bOneWay, static_cast<char>(nMoves)))
				{
					Warning(eDLL_T::SERVER, "buildain: failed to create unknown-link-tail record %d -> %d.\n", pCluster->m_nIndex, pOther->m_nIndex);
					return false;
				}
			}
		}

		AIN_MarkRedundantClusterLinks(pCluster);
	}

	Msg(eDLL_T::SERVER, "buildain: built %d unknown-link-tail records.\n", g_pAIClusterLinks->m_Size);
	return true;
}
