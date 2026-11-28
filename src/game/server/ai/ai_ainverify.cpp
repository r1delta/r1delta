//=============================================================================//
//
// Purpose: 'verifyain': compares the nodes and links of the map's .ain file
//          with the loaded graph and logs every difference.
//
//=============================================================================//
#include "core/stdafx.h"
#include <fstream>
#include "game/server/ai/ai_ainfile.h"

// Largest difference of positions, yaws and offsets that counts as equal.
constexpr float AIN_VERIFY_TOLERANCE = 0.01f;

//-----------------------------------------------------------------------------
// Purpose: compares one file node with the node in memory; returns the
//          number of differences
//-----------------------------------------------------------------------------
static int AIN_VerifyNode(const int i, const CAI_NodeDisk& disk, const CAI_Node* const pNode)
{
	int nMismatches = 0;

	if (std::fabs(disk.m_vOrigin[0] - pNode->m_vOrigin.x) > AIN_VERIFY_TOLERANCE
		|| std::fabs(disk.m_vOrigin[1] - pNode->m_vOrigin.y) > AIN_VERIFY_TOLERANCE
		|| std::fabs(disk.m_vOrigin[2] - pNode->m_vOrigin.z) > AIN_VERIFY_TOLERANCE)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d pos mismatch: disk=(%.2f,%.2f,%.2f) mem=(%.2f,%.2f,%.2f)\n",
			i, disk.m_vOrigin[0], disk.m_vOrigin[1], disk.m_vOrigin[2], pNode->m_vOrigin.x, pNode->m_vOrigin.y, pNode->m_vOrigin.z);
		nMismatches++;
	}

	if (std::fabs(disk.m_flYaw - pNode->m_flYaw) > AIN_VERIFY_TOLERANCE)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d yaw mismatch: disk=%.2f mem=%.2f\n", i, disk.m_flYaw, pNode->m_flYaw);
		nMismatches++;
	}

	for (int h = 0; h < MAX_HULLS; h++)
	{
		if (std::fabs(disk.m_flVOffset[h] - pNode->m_flVOffset[h]) > AIN_VERIFY_TOLERANCE)
		{
			Warning(eDLL_T::SERVER, "verifyain: node %d hull[%d] mismatch: disk=%.2f mem=%.2f\n", i, h, disk.m_flVOffset[h], pNode->m_flVOffset[h]);
			nMismatches++;
		}
	}

	const uint32 nMemInfo = pNode->m_eNodeInfo & AINET_NODE_SAVE_MASK;

	if (disk.m_nNodeInfo != nMemInfo)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d flags mismatch: disk=%d mem=%d\n", i, static_cast<int>(disk.m_nNodeInfo), static_cast<int>(nMemInfo));
		nMismatches++;
	}

	if (disk.m_nNodeType != static_cast<char>(pNode->m_eNodeType))
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d unk0 mismatch: disk=%d mem=%d\n", i, static_cast<int>(disk.m_nNodeType), pNode->m_eNodeType);
		nMismatches++;
	}

	for (int j = 0; j < MAX_HULLS; j++)
	{
		if (disk.m_Zone[j] != static_cast<short>(pNode->m_Zone[j]))
		{
			Warning(eDLL_T::SERVER, "verifyain: node %d unk2[%d] mismatch: disk=%d mem=%d\n", i, j, static_cast<int>(disk.m_Zone[j]), pNode->m_Zone[j]);
			nMismatches++;
		}
	}

	for (int j = 0; j < MAX_HULLS; j++)
	{
		if (disk.m_nSafety[j] != pNode->m_nSafety[j])
		{
			Warning(eDLL_T::SERVER, "verifyain: node %d unk3[%d] mismatch: disk=%d mem=%d\n", i, j, static_cast<int>(disk.m_nSafety[j]), static_cast<int>(pNode->m_nSafety[j]));
			nMismatches++;
		}
	}

	if (disk.m_iCluster != pNode->m_iCluster)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d unk4 mismatch: disk=%d mem=%d\n", i, static_cast<int>(disk.m_iCluster), static_cast<int>(pNode->m_iCluster));
		nMismatches++;
	}

	const short nMemTraverse = AIN_GetDiskTraverseIndex(pNode);

	if (disk.m_iTraverseIndex != nMemTraverse)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d unk5 mismatch: disk=%d mem=%d\n", i, static_cast<int>(disk.m_iTraverseIndex), static_cast<int>(nMemTraverse));
		nMismatches++;
	}

	if (memcmp(disk.m_ScriptData, pNode->m_ScriptData, sizeof(disk.m_ScriptData)) != 0)
	{
		Warning(eDLL_T::SERVER, "verifyain: node %d scriptdata mismatch.\n", i);
		nMismatches++;
	}

	return nMismatches;
}

//-----------------------------------------------------------------------------
// Purpose: compares one file link with the link in memory between the same
//          two nodes; returns the number of differences
//-----------------------------------------------------------------------------
static int AIN_VerifyLink(const CAI_Network* const pNetwork, const CAI_NodeLinkDisk& disk)
{
	for (int n = 0; n < pNetwork->m_iNumNodes; ++n)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[n];

		if (!pNode)
			continue;

		for (int l = 0; l < pNode->m_nLinks; l++)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[l];

			if (!pLink)
				continue;

			const bool bSamePair = (pLink->m_iSrcID == disk.m_iSrcID && pLink->m_iDestID == disk.m_iDestID)
				|| (pLink->m_iSrcID == disk.m_iDestID && pLink->m_iDestID == disk.m_iSrcID);

			if (!bSamePair)
				continue;

			int nMismatches = 0;

			for (int h = 0; h < MAX_HULLS; h++)
			{
				if (disk.m_iAcceptedMoveTypes[h] != pLink->m_iAcceptedMoveTypes[h])
				{
					Warning(eDLL_T::SERVER, "verifyain: link mismatch (src=%d dest=%d) hull[%d] disk=%d mem=%d\n",
						disk.m_iSrcID, disk.m_iDestID, h, static_cast<int>(disk.m_iAcceptedMoveTypes[h]), static_cast<int>(pLink->m_iAcceptedMoveTypes[h]));
					nMismatches++;
				}
			}

			if (disk.m_LinkInfo != pLink->m_LinkInfo)
			{
				Warning(eDLL_T::SERVER, "verifyain: link mismatch (src=%d dest=%d) linkinfo disk=%d mem=%d\n",
					disk.m_iSrcID, disk.m_iDestID, static_cast<int>(disk.m_LinkInfo), static_cast<int>(pLink->m_LinkInfo));
				nMismatches++;
			}

			return nMismatches;
		}
	}

	Warning(eDLL_T::SERVER, "verifyain: disk link (src=%d dest=%d) not found in memory.\n", disk.m_iSrcID, disk.m_iDestID);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: compares the file's nodes and links with the loaded graph
//-----------------------------------------------------------------------------
void AIN_VerifyFile(const CAI_Network* const pNetwork, const std::filesystem::path& ainPath)
{
	std::ifstream stream(ainPath, std::ios::binary);

	if (!stream.is_open())
	{
		Warning(eDLL_T::SERVER, "verifyain: Could not open '%s' for reading.\n", ainPath.string().c_str());
		return;
	}

	int nFileNodes = 0;
	stream.seekg(AIN_NODECOUNT_OFFSET, std::ios::beg);

	if (!stream.read(reinterpret_cast<char*>(&nFileNodes), sizeof(nFileNodes)))
	{
		Warning(eDLL_T::SERVER, "verifyain: Failed to read nodecount.\n");
		return;
	}

	if (nFileNodes != pNetwork->m_iNumNodes)
	{
		Warning(eDLL_T::SERVER, "verifyain: nodecount mismatch: file=%d, mem=%d.\n", nFileNodes, pNetwork->m_iNumNodes);
		return;
	}

	std::vector<CAI_NodeDisk> diskNodes(static_cast<size_t>(nFileNodes));
	stream.seekg(AIN_NODES_OFFSET, std::ios::beg);

	if (!stream.read(reinterpret_cast<char*>(diskNodes.data()), static_cast<std::streamsize>(diskNodes.size() * sizeof(CAI_NodeDisk))))
	{
		Warning(eDLL_T::SERVER, "verifyain: Failed to read node array.\n");
		return;
	}

	int nNodeMismatches = 0;

	for (int i = 0; i < nFileNodes; ++i)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
		{
			Warning(eDLL_T::SERVER, "verifyain: node %d in memory is NULL.\n", i);
			continue;
		}

		nNodeMismatches += AIN_VerifyNode(i, diskNodes[static_cast<size_t>(i)], pNode);
	}

	int nFileLinks = 0;

	if (!stream.read(reinterpret_cast<char*>(&nFileLinks), sizeof(nFileLinks)) || nFileLinks < 0)
	{
		Warning(eDLL_T::SERVER, "verifyain: Could not read linkcount.\n");
		return;
	}

	std::vector<CAI_NodeLinkDisk> diskLinks(static_cast<size_t>(nFileLinks));

	if (!stream.read(reinterpret_cast<char*>(diskLinks.data()), static_cast<std::streamsize>(diskLinks.size() * sizeof(CAI_NodeLinkDisk))))
	{
		Warning(eDLL_T::SERVER, "verifyain: Could not read link array.\n");
		return;
	}

	stream.close();

	if (nFileLinks != pNetwork->m_iNumLinks)
		Warning(eDLL_T::SERVER, "verifyain: linkcount mismatch: file=%d mem=%d.\n", nFileLinks, pNetwork->m_iNumLinks);

	int nLinkMismatches = 0;

	for (const CAI_NodeLinkDisk& diskLink : diskLinks)
		nLinkMismatches += AIN_VerifyLink(pNetwork, diskLink);

	Msg(eDLL_T::SERVER, "verifyain: Done.\n");
	Msg(eDLL_T::SERVER, "verifyain: Node mismatches: %d, link mismatches: %d.\n", nNodeMismatches, nLinkMismatches);

	if (nNodeMismatches == 0 && nLinkMismatches == 0)
		Msg(eDLL_T::SERVER, "verifyain: Everything matches perfectly.\n");
}
