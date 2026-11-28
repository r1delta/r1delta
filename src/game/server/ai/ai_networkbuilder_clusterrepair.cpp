//=============================================================================//
//
// Purpose: Connectivity repair of the path clusters: members of a cluster
//          must reach each other over two way links.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include <cfloat>
#include "game/server/ai/ai_networkbuilder.h"

typedef std::vector<std::vector<unsigned char>> AINConnectivity_t;

//-----------------------------------------------------------------------------
// Purpose: connectivity matrix of a cluster's members over two way links,
//          closed transitively
//-----------------------------------------------------------------------------
static std::vector<int> AIN_GetClusterMembers(const CAI_Cluster* const pCluster)
{
	std::vector<int> members;

	if (!pCluster->m_Nodes.m_pMemory || pCluster->m_Nodes.m_Size <= 0)
		return members;

	members.assign(pCluster->m_Nodes.m_pMemory, pCluster->m_Nodes.m_pMemory + pCluster->m_Nodes.m_Size);
	return members;
}

static int AIN_FindMember(const std::vector<int>& members, const int iNodeID)
{
	const auto it = std::find(members.begin(), members.end(), iNodeID);
	return (it == members.end()) ? -1 : static_cast<int>(it - members.begin());
}

static AINConnectivity_t AIN_BuildConnectivity(const CAI_Network* const pNetwork, const std::vector<int>& members)
{
	const size_t nCount = members.size();
	AINConnectivity_t matrix(nCount, std::vector<unsigned char>(nCount, 0));

	for (size_t i = 0; i < nCount; ++i)
		matrix[i][i] = 1;

	for (size_t i = 0; i < nCount; ++i)
	{
		const CAI_Node* const pNode = AI_FindNodeByID(pNetwork, members[i]);

		if (!pNode || !pNode->m_pLinks || pNode->m_nLinks <= 0)
			continue;

		for (int j = 0; j < pNode->m_nLinks; ++j)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

			if (!pLink || pLink->IsOneWay())
				continue;

			const int nOther = AIN_FindMember(members, AI_LinkOtherNodeID(pLink, pNode->m_iID));

			if (nOther < 0)
				continue;

			matrix[i][nOther] = 1;
			matrix[nOther][i] = 1;
		}
	}

	for (size_t k = 0; k < nCount; ++k)
	{
		for (size_t i = 0; i < nCount; ++i)
		{
			if (!matrix[i][k])
				continue;

			for (size_t j = 0; j < nCount; ++j)
			{
				if (matrix[k][j])
					matrix[i][j] = 1;
			}
		}
	}

	return matrix;
}

static bool AIN_IsFullyConnected(const AINConnectivity_t& matrix)
{
	for (const std::vector<unsigned char>& row : matrix)
	{
		for (const unsigned char nCell : row)
		{
			if (!nCell)
				return false;
		}
	}

	return true;
}

// Merges row nOther into nRow when both reach each other; true when nRow
// then reaches every member.
static bool AIN_MergeConnectivityRow(AINConnectivity_t& matrix, const size_t nRow, const size_t nOther)
{
	if (matrix[nRow][nOther] && matrix[nOther][nRow])
	{
		for (size_t i = 0; i < matrix.size(); ++i)
		{
			if (matrix[nOther][i])
				matrix[nRow][i] = 1;
		}
	}

	for (size_t i = 0; i < matrix.size(); ++i)
	{
		if (!matrix[nRow][i])
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: moves a node into the closest cluster one of its ground links
//          leads to; puts it back when that fails
//-----------------------------------------------------------------------------
static bool AIN_MoveToClosestLinkedCluster(const CAI_Network* const pNetwork, const int iNodeID)
{
	CAI_Node* const pNode = AI_FindNodeByID(pNetwork, iNodeID);

	if (!pNode || !pNode->m_pLinks || pNode->m_nLinks <= 0)
		return false;

	const int nOwnCluster = pNode->m_iCluster;
	CAI_Cluster* const pOwnCluster = AIN_GetCluster(nOwnCluster);

	if (!pOwnCluster)
		return false;

	int nBestCluster = -1;
	float flBestDistSqr = FLT_MAX;

	for (int i = 0; i < pNode->m_nLinks; ++i)
	{
		const CAI_NodeLink* const pLink = pNode->m_pLinks[i];

		if (!pLink || !(pLink->m_iAcceptedMoveTypes[0] & AI_LINK_MOVE_GROUND))
			continue;

		const CAI_Node* const pOther = AI_FindNodeByID(pNetwork, AI_LinkOtherNodeID(pLink, pNode->m_iID));

		if (!pOther || pOther->m_iCluster == -1 || pOther->m_iCluster == nOwnCluster || pOther->m_iCluster == nBestCluster)
			continue;

		const CAI_Cluster* const pOtherCluster = AIN_GetCluster(pOther->m_iCluster);

		if (!pOtherCluster)
			continue;

		const float flDistSqr = AIN_DistanceSqr(pOtherCluster->m_vOrigin, pNode->m_vOrigin);

		if (flDistSqr < flBestDistSqr)
		{
			flBestDistSqr = flDistSqr;
			nBestCluster = pOther->m_iCluster;
		}
	}

	CAI_Cluster* const pBestCluster = AIN_GetCluster(nBestCluster);

	if (!pBestCluster)
		return false;

	AIN_RemoveNodeFromCluster(pNetwork, pNode, pOwnCluster);

	if (AIN_AddNodeToCluster(pNetwork, pNode, pBestCluster))
		return true;

	AIN_AddNodeToCluster(pNetwork, pNode, pOwnCluster);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: creates a ground link between two members of a cluster
//-----------------------------------------------------------------------------
static bool AIN_CreateGroundLink(CAI_Network* const pNetwork, const int iSrcID, const int iDestID)
{
	CAI_NodeLink* const pLink = pNetwork->CreateLink(iSrcID, iDestID);

	if (!pLink)
		return false;

	pLink->m_iAcceptedMoveTypes[0] = AI_LINK_MOVE_GROUND;

	for (int nHull = 1; nHull < MAX_HULLS; ++nHull)
		pLink->m_iAcceptedMoveTypes[nHull] = 0;

	pLink->m_Unknown09 = 0;
	pLink->m_LinkInfo = 0;
	memset(pLink->m_Unknown0B, 0, sizeof(pLink->m_Unknown0B));
	pLink->m_pDynamicLink = nullptr;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: connects the members of a cluster: adds ground links between
//          members that are ground connected, moves the members the best
//          connected member still cannot reach into a neighboring cluster,
//          and flags the cluster when that does not connect it either
//-----------------------------------------------------------------------------
static void AIN_RepairCluster(CAI_Network* const pNetwork, CAI_Cluster* const pCluster, int& nLinksAdded, int& nNodesMoved, int& nFlagged)
{
	if (pCluster->m_Nodes.m_Size <= 1)
		return;

	const std::vector<int> members = AIN_GetClusterMembers(pCluster);

	if (members.size() <= 1)
		return;

	AINConnectivity_t matrix = AIN_BuildConnectivity(pNetwork, members);

	if (AIN_IsFullyConnected(matrix))
		return;

	std::vector<int> connectedCounts(members.size(), 0);

	for (size_t i = 0; i < members.size(); ++i)
	{
		CAI_Node* const pNode = AI_FindNodeByID(pNetwork, members[i]);

		if (!pNode || (pNode->m_eNodeInfo & bits_NODE_INFO_NO_GROUND))
			continue;

		for (size_t j = 0; j < members.size(); ++j)
		{
			if (i == j)
				continue;

			if (matrix[i][j])
			{
				++connectedCounts[i];
				continue;
			}

			CAI_Node* const pOther = AI_FindNodeByID(pNetwork, members[j]);

			if (!pOther || (pOther->m_eNodeInfo & bits_NODE_INFO_NO_GROUND))
				continue;

			const CAI_NodeLink* pExisting = nullptr;

			for (int nLink = 0; pNode->m_pLinks && nLink < pNode->m_nLinks; ++nLink)
			{
				if (AI_LinkOtherNodeID(pNode->m_pLinks[nLink], pNode->m_iID) == pOther->m_iID)
				{
					pExisting = pNode->m_pLinks[nLink];
					break;
				}
			}

			const bool bConnected = (pExisting && pExisting->IsOneWay()) ? false : AIN_IsGroundConnected(pNode, pOther);

			if (!bConnected)
				continue;

			++connectedCounts[i];

			if (AIN_CreateGroundLink(pNetwork, pNode->m_iID, pOther->m_iID))
				++nLinksAdded;

			matrix[i][j] = 1;
			matrix[j][i] = 1;

			if (AIN_MergeConnectivityRow(matrix, i, j))
				return;
		}
	}

	size_t nBest = 0;
	int nBestCount = 0;

	for (size_t i = 0; i < connectedCounts.size(); ++i)
	{
		if (connectedCounts[i] > nBestCount)
		{
			nBestCount = connectedCounts[i];
			nBest = i;
		}
	}

	for (size_t i = members.size(); i-- > 0;)
	{
		if (!matrix[nBest][i] && AIN_MoveToClosestLinkedCluster(pNetwork, members[i]))
			++nNodesMoved;
	}

	if (!AIN_IsFullyConnected(AIN_BuildConnectivity(pNetwork, AIN_GetClusterMembers(pCluster))))
	{
		pCluster->m_nFlags |= AI_CLUSTER_DISCONNECTED;
		++nFlagged;
	}
}

//-----------------------------------------------------------------------------
// Purpose: repairs the connectivity of every cluster
//-----------------------------------------------------------------------------
bool AIN_RepairClusterConnectivity(CAI_Network* const pNetwork)
{
	if (!g_pAIPathClusters->m_pMemory)
		return false;

	int nLinksAdded = 0;
	int nNodesMoved = 0;
	int nFlagged = 0;

	for (int i = 0; i < g_pAIPathClusters->m_Size; ++i)
	{
		CAI_Cluster* const pCluster = g_pAIPathClusters->m_pMemory[i];

		if (pCluster)
			AIN_RepairCluster(pNetwork, pCluster, nLinksAdded, nNodesMoved, nFlagged);
	}

	Msg(eDLL_T::SERVER, "buildain: repaired unknown-node-tail connectivity (links=%d moved=%d flagged=%d).\n", nLinksAdded, nNodesMoved, nFlagged);
	return true;
}
