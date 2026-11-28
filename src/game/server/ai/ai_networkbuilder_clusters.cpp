//=============================================================================//
//
// Purpose: Path clusters of the node graph build: groups of nearby, ground
//          connected ground nodes, refined towards the closest cluster.
//          The connectivity repair is in ai_networkbuilder_clusterrepair.cpp.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include <algorithm>
#include "game/server/ai/ai_networkbuilder.h"

//-----------------------------------------------------------------------------
// Purpose: helpers
//-----------------------------------------------------------------------------
// Path cost of a safety value, as the server computes it for clusters.
static float AIN_SafetyCost(const unsigned char nSafety)
{
	const float flSafety = static_cast<float>(nSafety);
	const float flOpen = (1.0f - (flSafety * 0.1f)) + (1.0f - (flSafety * 0.1f));
	return ((flOpen * flOpen) + 1.0f) * flOpen * 0.2f;
}

static void AIN_SetClusterSafety(CAI_Cluster* const pCluster, const unsigned char nSafety)
{
	pCluster->m_nSafety = static_cast<char>(nSafety);
	pCluster->m_flSafetyCost = AIN_SafetyCost(nSafety);
}

//-----------------------------------------------------------------------------
// Purpose: sets a cluster's safety to the median hull 0 safety of its members
//          that are in a zone
//-----------------------------------------------------------------------------
static void AIN_UpdateClusterSafety(const CAI_Network* const pNetwork, CAI_Cluster* const pCluster)
{
	if (!pCluster->m_Nodes.m_pMemory || pCluster->m_Nodes.m_Size <= 0)
		return;

	std::vector<unsigned char> safeties;
	safeties.reserve(static_cast<size_t>(pCluster->m_Nodes.m_Size));

	for (int i = 0; i < pCluster->m_Nodes.m_Size; ++i)
	{
		const CAI_Node* const pMember = AI_FindNodeByID(pNetwork, pCluster->m_Nodes.m_pMemory[i]);

		if (!pMember || pMember->m_Zone[0] == AI_NODE_ZONE_EXCLUDED)
			continue;

		safeties.push_back(pMember->m_nSafety[0]);
	}

	if (safeties.empty())
		return;

	std::sort(safeties.begin(), safeties.end());

	const size_t nMid = safeties.size() / 2;
	unsigned char nMedian = safeties[nMid];

	if ((safeties.size() & 1) == 0)
		nMedian = static_cast<unsigned char>(floorf(((static_cast<float>(safeties[nMid - 1]) + static_cast<float>(safeties[nMid])) * 0.5f) + 0.5f));

	AIN_SetClusterSafety(pCluster, nMedian);
}

//-----------------------------------------------------------------------------
// Purpose: running mean update of a centroid component, rounded to float at
//          every step as the server does
//-----------------------------------------------------------------------------
static float AIN_RoundFloat(const float flValue)
{
	volatile float flRounded = flValue;
	return flRounded;
}

static float AIN_AddToCentroid(const float flCentroid, const float flValue, const int nOldCount)
{
	float flSum = AIN_RoundFloat(flCentroid * AIN_RoundFloat(static_cast<float>(nOldCount)));
	flSum = AIN_RoundFloat(flValue + flSum);
	const float flInvCount = AIN_RoundFloat(1.0f / AIN_RoundFloat(static_cast<float>(nOldCount + 1)));
	return AIN_RoundFloat(flSum * flInvCount);
}

static float AIN_RemoveFromCentroid(const float flCentroid, const float flValue, const int nOldCount)
{
	float flSum = AIN_RoundFloat(flCentroid * AIN_RoundFloat(static_cast<float>(nOldCount)));
	flSum = AIN_RoundFloat(flSum - flValue);
	const float flInvCount = AIN_RoundFloat(1.0f / AIN_RoundFloat(static_cast<float>(nOldCount - 1)));
	return AIN_RoundFloat(flSum * flInvCount);
}

//-----------------------------------------------------------------------------
// Purpose: cluster membership; the centroid and safety follow the members
//-----------------------------------------------------------------------------
bool AIN_AddNodeToCluster(const CAI_Network* const pNetwork, CAI_Node* const pNode, CAI_Cluster* const pCluster)
{
	pNode->m_iCluster = static_cast<short>(pCluster->m_nIndex);

	const int nOldCount = std::max(0, pCluster->m_Nodes.m_Size);
	pCluster->m_vOrigin.x = AIN_AddToCentroid(pCluster->m_vOrigin.x, pNode->m_vOrigin.x, nOldCount);
	pCluster->m_vOrigin.y = AIN_AddToCentroid(pCluster->m_vOrigin.y, pNode->m_vOrigin.y, nOldCount);
	pCluster->m_vOrigin.z = AIN_AddToCentroid(pCluster->m_vOrigin.z, pNode->m_vOrigin.z, nOldCount);

	if (!AIN_AppendInt(&pCluster->m_Nodes, pNode->m_iID))
		return false;

	AIN_UpdateClusterSafety(pNetwork, pCluster);
	return true;
}

void AIN_RemoveNodeFromCluster(const CAI_Network* const pNetwork, CAI_Node* const pNode, CAI_Cluster* const pCluster)
{
	pNode->m_iCluster = -1;

	const int nOldCount = pCluster->m_Nodes.m_Size;

	if (nOldCount > 1)
	{
		pCluster->m_vOrigin.x = AIN_RemoveFromCentroid(pCluster->m_vOrigin.x, pNode->m_vOrigin.x, nOldCount);
		pCluster->m_vOrigin.y = AIN_RemoveFromCentroid(pCluster->m_vOrigin.y, pNode->m_vOrigin.y, nOldCount);
		pCluster->m_vOrigin.z = AIN_RemoveFromCentroid(pCluster->m_vOrigin.z, pNode->m_vOrigin.z, nOldCount);
	}

	int* const pMembers = pCluster->m_Nodes.m_pMemory;

	if (pMembers && nOldCount > 0)
	{
		for (int i = 0; i < nOldCount; ++i)
		{
			if (pMembers[i] != pNode->m_iID)
				continue;

			if (i != nOldCount - 1)
				pMembers[i] = pMembers[nOldCount - 1];

			--pCluster->m_Nodes.m_Size;
			break;
		}
	}

	AIN_UpdateClusterSafety(pNetwork, pCluster);
}

//-----------------------------------------------------------------------------
// Purpose: creates a cluster holding one node
//-----------------------------------------------------------------------------
static CAI_Cluster* AIN_CreateCluster(CAI_Node* const pNode)
{
	CAI_Cluster* const pCluster = static_cast<CAI_Cluster*>(v_ServerOperatorNew(sizeof(CAI_Cluster)));

	if (!pCluster)
		return nullptr;

	memset(pCluster, 0, sizeof(CAI_Cluster));

	pCluster->m_nIndex = g_pAIPathClusters->m_Size;
	pCluster->m_vOrigin = pNode->m_vOrigin;
	AIN_SetClusterSafety(pCluster, pNode->m_nSafety[0]);

	if (!AIN_AppendInt(&pCluster->m_Nodes, pNode->m_iID))
		return nullptr;

	pNode->m_iCluster = static_cast<short>(pCluster->m_nIndex);

	const int nCount = g_pAIPathClusters->m_Size;
	const int64 nNeeded = static_cast<int64>(nCount) + 1 - g_pAIPathClusters->m_nAllocationCount;

	if (nNeeded > 0)
		AIPathClusters__Grow(nullptr, nNeeded);

	if (!g_pAIPathClusters->m_pMemory)
		return nullptr;

	g_pAIPathClusters->m_pMemory[nCount] = pCluster;
	g_pAIPathClusters->m_Size = nCount + 1;

	return pCluster;
}

//-----------------------------------------------------------------------------
// Purpose: true when a node may join a cluster: nearby, in the same hull 0
//          zone and ground connected to every member
//-----------------------------------------------------------------------------
static bool AIN_CanJoinCluster(const CAI_Network* const pNetwork, const CAI_Cluster* const pCluster, CAI_Node* const pNode)
{
	for (int i = 0; i < pCluster->m_Nodes.m_Size; ++i)
	{
		const int iMember = pCluster->m_Nodes.m_pMemory ? pCluster->m_Nodes.m_pMemory[i] : -1;
		CAI_Node* const pMember = AI_FindNodeByID(pNetwork, iMember);

		if (!pMember)
			return false;

		if (!AIN_TestTableBit(g_pAINearbyTable, pNode->m_iID, pMember->m_iID))
			return false;

		if (pNode->m_Zone[0] != pMember->m_Zone[0])
			return false;

		if (!AIN_IsGroundConnected(pNode, pMember))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: true for the ground nodes clusters are built from
//-----------------------------------------------------------------------------
static bool AIN_IsClusterNode(const CAI_Node* const pNode)
{
	return pNode->m_eNodeType == NODE_GROUND && !(pNode->m_eNodeInfo & bits_NODE_INFO_NO_GROUND);
}

//-----------------------------------------------------------------------------
// Purpose: puts every ground node into the closest nearby cluster it can
//          join, or into a new one
//-----------------------------------------------------------------------------
bool AIN_BuildClusters(CAI_Network* const pNetwork)
{
	AIPathClusters__Purge();

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		if (pNetwork->m_pAInode[i])
			pNetwork->m_pAInode[i]->m_iCluster = -1;
	}

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode || !AIN_IsClusterNode(pNode))
			continue;

		std::vector<int> candidates;

		for (int j = 0; j < pNetwork->m_iNumNodes; ++j)
		{
			const CAI_Node* const pOther = pNetwork->m_pAInode[j];

			if (i == j || !pOther || pOther->m_iCluster == -1)
				continue;

			if (!AIN_TestTableBit(g_pAINearbyTable, pNode->m_iID, pOther->m_iID))
				continue;

			if (std::find(candidates.begin(), candidates.end(), static_cast<int>(pOther->m_iCluster)) == candidates.end())
				candidates.push_back(pOther->m_iCluster);
		}

		if (candidates.size() > 1)
		{
			const AIVector_t vNode = pNode->m_vOrigin;

			std::stable_sort(candidates.begin(), candidates.end(), [vNode](const int a, const int b)
			{
				const CAI_Cluster* const pA = AIN_GetCluster(a);
				const CAI_Cluster* const pB = AIN_GetCluster(b);

				if (!pA)
					return false;
				if (!pB)
					return true;

				return AIN_DistanceSqr(pA->m_vOrigin, vNode) < AIN_DistanceSqr(pB->m_vOrigin, vNode);
			});
		}

		bool bJoined = false;

		for (const int nCandidate : candidates)
		{
			CAI_Cluster* const pCluster = AIN_GetCluster(nCandidate);

			if (pCluster && AIN_CanJoinCluster(pNetwork, pCluster, pNode) && AIN_AddNodeToCluster(pNetwork, pNode, pCluster))
			{
				bJoined = true;
				break;
			}
		}

		if (!bJoined && !AIN_CreateCluster(pNode))
		{
			Warning(eDLL_T::SERVER, "buildain: failed to create unknown-node-tail record for node %d.\n", pNode->m_iID);
			return false;
		}
	}

	Msg(eDLL_T::SERVER, "buildain: built %d unknown-node-tail records.\n", g_pAIPathClusters->m_Size);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: moves every clustered node into the closest nearby cluster that
//          is closer than its own and that it can join
//-----------------------------------------------------------------------------
bool AIN_RefineClusters(CAI_Network* const pNetwork)
{
	struct Candidate_t
	{
		int m_nCluster;
		float m_flDistSqr;
	};

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode || !AIN_IsClusterNode(pNode) || pNode->m_iCluster == -1)
			continue;

		const CAI_Cluster* const pOwnCluster = AIN_GetCluster(pNode->m_iCluster);

		if (!pOwnCluster)
			continue;

		const float flOwnDistSqr = AIN_DistanceSqr(pOwnCluster->m_vOrigin, pNode->m_vOrigin);
		std::vector<Candidate_t> candidates;

		for (int j = 0; j < pNetwork->m_iNumNodes; ++j)
		{
			const CAI_Node* const pOther = pNetwork->m_pAInode[j];

			if (i == j || !pOther || pOther->m_iCluster == -1 || pOther->m_iCluster == pNode->m_iCluster)
				continue;

			if (!AIN_TestTableBit(g_pAINearbyTable, pNode->m_iID, pOther->m_iID))
				continue;

			const CAI_Cluster* const pOtherCluster = AIN_GetCluster(pOther->m_iCluster);

			if (!pOtherCluster)
				continue;

			const float flDistSqr = AIN_DistanceSqr(pOtherCluster->m_vOrigin, pNode->m_vOrigin);

			if (flDistSqr >= flOwnDistSqr)
				continue;

			const bool bKnown = std::any_of(candidates.begin(), candidates.end(), [pOtherCluster](const Candidate_t& c)
			{
				return c.m_nCluster == pOtherCluster->m_nIndex;
			});

			if (bKnown)
				continue;

			const auto insertAt = std::find_if(candidates.begin(), candidates.end(), [flDistSqr](const Candidate_t& c)
			{
				return flDistSqr < c.m_flDistSqr;
			});

			candidates.insert(insertAt, Candidate_t{ pOtherCluster->m_nIndex, flDistSqr });
		}

		for (const Candidate_t& candidate : candidates)
		{
			CAI_Cluster* const pTarget = AIN_GetCluster(candidate.m_nCluster);
			CAI_Cluster* const pCurrent = AIN_GetCluster(pNode->m_iCluster);

			if (!pTarget || !pCurrent || !AIN_CanJoinCluster(pNetwork, pTarget, pNode))
				continue;

			AIN_RemoveNodeFromCluster(pNetwork, pNode, pCurrent);

			if (!AIN_AddNodeToCluster(pNetwork, pNode, pTarget))
			{
				Warning(eDLL_T::SERVER, "buildain: failed to move node %d into unknown-node-tail record %d.\n", pNode->m_iID, pTarget->m_nIndex);
				return false;
			}

			break;
		}
	}

	Msg(eDLL_T::SERVER, "buildain: refined %d unknown-node-tail records.\n", g_pAIPathClusters->m_Size);
	return true;
}
