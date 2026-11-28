//=============================================================================//
//
// Purpose: 'updateain legacy': runs the server's partial graph rebuild, then
//          writes the rebuilt nodes and the links over the map's existing
//          .ain file and clears the script data of every node.
//
//=============================================================================//
#include "core/stdafx.h"
#include <fstream>
#include "game/server/ai/ai_ainfile.h"
#include "game/server/ai_networkmanager.h"

// Largest difference of positions, yaws and offsets that is not reported.
constexpr float AIN_UPDATE_TOLERANCE = 0.01f;

//-----------------------------------------------------------------------------
// Purpose: logs what changes between the file's node and the new record
//-----------------------------------------------------------------------------
static void AIN_LogNodeChanges(const int i, const CAI_NodeDisk& oldDisk, const CAI_NodeDisk& newDisk)
{
	if (std::fabs(newDisk.m_vOrigin[0] - oldDisk.m_vOrigin[0]) > AIN_UPDATE_TOLERANCE
		|| std::fabs(newDisk.m_vOrigin[1] - oldDisk.m_vOrigin[1]) > AIN_UPDATE_TOLERANCE
		|| std::fabs(newDisk.m_vOrigin[2] - oldDisk.m_vOrigin[2]) > AIN_UPDATE_TOLERANCE)
	{
		Msg(eDLL_T::SERVER, "Node %d: Changing pos from (%.2f,%.2f,%.2f) to (%.2f,%.2f,%.2f)\n", i,
			oldDisk.m_vOrigin[0], oldDisk.m_vOrigin[1], oldDisk.m_vOrigin[2], newDisk.m_vOrigin[0], newDisk.m_vOrigin[1], newDisk.m_vOrigin[2]);
	}

	if (std::fabs(newDisk.m_flYaw - oldDisk.m_flYaw) > AIN_UPDATE_TOLERANCE)
		Msg(eDLL_T::SERVER, "Node %d: Changing yaw from %.2f to %.2f\n", i, oldDisk.m_flYaw, newDisk.m_flYaw);

	for (int h = 0; h < MAX_HULLS; h++)
	{
		if (std::fabs(newDisk.m_flVOffset[h] - oldDisk.m_flVOffset[h]) > AIN_UPDATE_TOLERANCE)
			Msg(eDLL_T::SERVER, "Node %d: Changing hull[%d] from %.2f to %.2f\n", i, h, oldDisk.m_flVOffset[h], newDisk.m_flVOffset[h]);
	}

	if (newDisk.m_nNodeType != oldDisk.m_nNodeType)
		Msg(eDLL_T::SERVER, "Node %d: Changing unk0 from %d to %d\n", i, static_cast<int>(oldDisk.m_nNodeType), static_cast<int>(newDisk.m_nNodeType));

	if (newDisk.m_nNodeInfo != oldDisk.m_nNodeInfo)
		Msg(eDLL_T::SERVER, "Node %d: Changing flags(unk1) from %d to %d\n", i, static_cast<int>(oldDisk.m_nNodeInfo), static_cast<int>(newDisk.m_nNodeInfo));

	for (int j = 0; j < MAX_HULLS; j++)
	{
		if (newDisk.m_Zone[j] != oldDisk.m_Zone[j])
			Msg(eDLL_T::SERVER, "Node %d: Changing unk2[%d] from %d to %d\n", i, j, static_cast<int>(oldDisk.m_Zone[j]), static_cast<int>(newDisk.m_Zone[j]));
	}

	for (int j = 0; j < MAX_HULLS; j++)
	{
		if (newDisk.m_nSafety[j] != oldDisk.m_nSafety[j])
			Msg(eDLL_T::SERVER, "Node %d: Changing unk3[%d] from %d to %d\n", i, j, static_cast<int>(oldDisk.m_nSafety[j]), static_cast<int>(newDisk.m_nSafety[j]));
	}

	if (newDisk.m_iCluster != oldDisk.m_iCluster)
		Msg(eDLL_T::SERVER, "Node %d: Changing unk4 from %d to %d\n", i, static_cast<int>(oldDisk.m_iCluster), static_cast<int>(newDisk.m_iCluster));

	if (newDisk.m_iTraverseIndex != oldDisk.m_iTraverseIndex)
		Msg(eDLL_T::SERVER, "Node %d: Changing unk5 disk: %d mem: %d\n", i, static_cast<int>(oldDisk.m_iTraverseIndex), static_cast<int>(newDisk.m_iTraverseIndex));

	if (memcmp(newDisk.m_ScriptData, oldDisk.m_ScriptData, sizeof(newDisk.m_ScriptData)) != 0)
		Msg(eDLL_T::SERVER, "Node %d: Changing scriptdata\n", i);
}

//-----------------------------------------------------------------------------
// Purpose: writes the nodes over the file's node block; the script data of
//          every node is cleared in memory and in the file
//-----------------------------------------------------------------------------
static void AIN_OverwriteNodes(std::fstream& stream, CAI_Network* const pNetwork)
{
	stream.seekp(AIN_NODES_OFFSET, std::ios::beg);

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		const std::streampos nodePos = stream.tellp();
		CAI_NodeDisk oldDisk;

		stream.seekg(nodePos);

		if (!stream.read(reinterpret_cast<char*>(&oldDisk), sizeof(oldDisk)))
		{
			Warning(eDLL_T::SERVER, "updateain: Failed reading existing node %d\n", i);
			continue;
		}

		stream.seekp(nodePos);

		CAI_Node* const pNode = pNetwork->m_pAInode[i];
		memset(pNode->m_ScriptData, 0, sizeof(pNode->m_ScriptData));

		const CAI_NodeDisk newDisk = AIN_MakeDiskNode(pNode);
		AIN_LogNodeChanges(i, oldDisk, newDisk);

		if (!stream.write(reinterpret_cast<const char*>(&newDisk), sizeof(newDisk)))
			Warning(eDLL_T::SERVER, "updateain: Failed writing node %d\n", i);
	}
}

//-----------------------------------------------------------------------------
// Purpose: replaces each file link with the memory link between the same
//          two nodes; returns the number of links written, -1 on failure
//-----------------------------------------------------------------------------
static int AIN_OverwriteLinks(std::fstream& stream, const CAI_Network* const pNetwork)
{
	const std::streamoff nNodeBlockSize = static_cast<std::streamoff>(pNetwork->m_iNumNodes) * static_cast<std::streamoff>(sizeof(CAI_NodeDisk));

	Msg(eDLL_T::SERVER, "updateain: Node block size: 0x%llX\n", static_cast<unsigned long long>(nNodeBlockSize));
	Msg(eDLL_T::SERVER, "updateain: Read position before explicit seekg call: 0x%llX\n", static_cast<unsigned long long>(stream.tellg()));
	stream.seekg(AIN_NODES_OFFSET + nNodeBlockSize, std::ios::beg);
	Msg(eDLL_T::SERVER, "updateain: Read position after explicit seekg call: 0x%llX\n", static_cast<unsigned long long>(stream.tellg()));

	int nFileLinks = 0;

	if (!stream.read(reinterpret_cast<char*>(&nFileLinks), sizeof(nFileLinks)) || nFileLinks < 0)
	{
		Warning(eDLL_T::SERVER, "updateain: Could not read linkcount.\n");
		return -1;
	}

	Msg(eDLL_T::SERVER, "updateain: Read position after linkcount: 0x%llX\n", static_cast<unsigned long long>(stream.tellg()));

	if (nFileLinks != pNetwork->m_iNumLinks)
	{
		Warning(eDLL_T::SERVER, "updateain: File linkcount %d != memory linkcount %d. Possibly mismatched.\n", nFileLinks, pNetwork->m_iNumLinks);
		return -1;
	}

	const std::streamsize nLinkBlockSize = static_cast<std::streamsize>(nFileLinks) * static_cast<std::streamsize>(sizeof(CAI_NodeLinkDisk));
	std::vector<CAI_NodeLinkDisk> fileLinks(static_cast<size_t>(nFileLinks));

	if (!stream.read(reinterpret_cast<char*>(fileLinks.data()), nLinkBlockSize))
	{
		Warning(eDLL_T::SERVER, "updateain: Could not read link array.\n");
		return -1;
	}

	stream.seekp(-nLinkBlockSize, std::ios::cur);

	int nWritten = 0;

	for (int iLink = 0; iLink < nFileLinks; ++iLink)
	{
		const CAI_NodeLinkDisk& oldLink = fileLinks[static_cast<size_t>(iLink)];
		CAI_NodeLinkDisk newLink = oldLink;
		bool bFound = false;

		for (int n = 0; n < pNetwork->m_iNumNodes && !bFound; ++n)
		{
			const CAI_Node* const pNode = pNetwork->m_pAInode[n];

			for (int l = 0; pNode && l < pNode->m_nLinks && !bFound; ++l)
			{
				const CAI_NodeLink* const pLink = pNode->m_pLinks[l];

				if (!pLink)
					continue;

				if (!((pLink->m_iSrcID == oldLink.m_iSrcID && pLink->m_iDestID == oldLink.m_iDestID)
					|| (pLink->m_iSrcID == oldLink.m_iDestID && pLink->m_iDestID == oldLink.m_iSrcID)))
					continue;

				newLink.m_iSrcID = pLink->m_iSrcID;
				newLink.m_iDestID = pLink->m_iDestID;
				newLink.m_LinkInfo = pLink->m_LinkInfo;
				memcpy(newLink.m_iAcceptedMoveTypes, pLink->m_iAcceptedMoveTypes, sizeof(newLink.m_iAcceptedMoveTypes));
				bFound = true;

				if (newLink.m_iSrcID != oldLink.m_iSrcID || newLink.m_iDestID != oldLink.m_iDestID)
				{
					Msg(eDLL_T::SERVER, "Link %d: Changing src/dest from %d/%d to %d/%d\n",
						iLink, oldLink.m_iSrcID, oldLink.m_iDestID, newLink.m_iSrcID, newLink.m_iDestID);
				}

				if (newLink.m_LinkInfo != oldLink.m_LinkInfo)
					Msg(eDLL_T::SERVER, "Link %d: Changing unk0 from %d to %d\n", iLink, static_cast<int>(oldLink.m_LinkInfo), static_cast<int>(newLink.m_LinkInfo));

				for (int h = 0; h < MAX_HULLS; h++)
				{
					if (newLink.m_iAcceptedMoveTypes[h] != oldLink.m_iAcceptedMoveTypes[h])
					{
						Msg(eDLL_T::SERVER, "Link %d: Changing hull[%d] from %d to %d\n",
							iLink, h, static_cast<int>(oldLink.m_iAcceptedMoveTypes[h]), static_cast<int>(newLink.m_iAcceptedMoveTypes[h]));
					}
				}
			}
		}

		if (!bFound)
		{
			Msg(eDLL_T::SERVER, "Link %d: Could not find matching memory link for disk link (src=%d dest=%d)\n",
				iLink, oldLink.m_iSrcID, oldLink.m_iDestID);
		}

		if (!stream.write(reinterpret_cast<const char*>(&newLink), sizeof(newLink)))
			Warning(eDLL_T::SERVER, "updateain: Failed writing link %d\n", iLink);
		else
			++nWritten;
	}

	return nWritten;
}

//-----------------------------------------------------------------------------
// Purpose: clears the script data of every node in the file
//-----------------------------------------------------------------------------
static bool AIN_ClearFileScriptData(const std::filesystem::path& ainPath, const int nNodes)
{
	std::fstream stream(ainPath, std::ios::in | std::ios::out | std::ios::binary);

	if (!stream.is_open())
	{
		Warning(eDLL_T::SERVER, "updateain: Failed to reopen file for scriptdata zeroing.\n");
		return false;
	}

	int nFileNodes = 0;
	stream.seekg(AIN_NODECOUNT_OFFSET);

	if (!stream.read(reinterpret_cast<char*>(&nFileNodes), sizeof(nFileNodes)))
	{
		Warning(eDLL_T::SERVER, "updateain: Failed to read node count for scriptdata zeroing.\n");
		return false;
	}

	if (nFileNodes != nNodes)
	{
		Warning(eDLL_T::SERVER, "updateain: Node count mismatch during scriptdata zeroing.\n");
		return false;
	}

	const char zeroes[sizeof(CAI_NodeDisk::m_ScriptData)] = {};

	for (int i = 0; i < nFileNodes; ++i)
	{
		stream.seekp(AIN_GetScriptDataOffset(i));

		if (!stream.write(zeroes, sizeof(zeroes)))
			Warning(eDLL_T::SERVER, "updateain: Failed to zero scriptdata for node %d.\n", i);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: 'updateain legacy'
//-----------------------------------------------------------------------------
void AIN_UpdateFileInPlace(CAI_NetworkManager* const pManager, CAI_Network* const pNetwork, const std::filesystem::path& ainPath)
{
	pManager->StartRebuild();

	int nLinksWritten = 0;

	{
		std::fstream stream(ainPath, std::ios::in | std::ios::out | std::ios::binary);

		if (!stream.is_open())
		{
			Warning(eDLL_T::SERVER, "updateain: Failed to open '%s' for read/write.\n", ainPath.string().c_str());
			return;
		}

		int nFileNodes = 0;
		stream.seekg(AIN_NODECOUNT_OFFSET, std::ios::beg);

		if (!stream.read(reinterpret_cast<char*>(&nFileNodes), sizeof(nFileNodes)))
		{
			Warning(eDLL_T::SERVER, "updateain: Failed to read nodecount.\n");
			return;
		}

		if (nFileNodes != pNetwork->m_iNumNodes)
		{
			Warning(eDLL_T::SERVER, "updateain: File nodecount %d != memory nodecount %d. Cancelling.\n", nFileNodes, pNetwork->m_iNumNodes);
			return;
		}

		AIN_OverwriteNodes(stream, pNetwork);
		nLinksWritten = AIN_OverwriteLinks(stream, pNetwork);

		if (nLinksWritten < 0)
			return;
	}

	if (!AIN_ClearFileScriptData(ainPath, pNetwork->m_iNumNodes))
		return;

	Msg(eDLL_T::SERVER, "updateain: Overwrote %d nodes & %d links in '%s'.\n", pNetwork->m_iNumNodes, nLinksWritten, ainPath.string().c_str());
}
