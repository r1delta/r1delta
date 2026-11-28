//=============================================================================//
//
// Purpose: Paths of the .ain node graph file and the writer.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include <fstream>
#include "engine/server/vengineserver_impl.h"
#include "game/server/ai/ai_ainfile.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/ai_graphbuild.h"

// Graph files, relative to the game root.
static const char* const AIN_GRAPHS_DIR = SDK_MOD_DIR "/maps/graphs";

//-----------------------------------------------------------------------------
// Purpose: sets 'outPath' to the graph file of the loaded map
//-----------------------------------------------------------------------------
bool AIN_BuildPathForCurrentMap(const char* const pszSuffix, std::filesystem::path& outPath)
{
	if (!g_ServerGlobalVariables || !g_ServerGlobalVariables->mapname || !*g_ServerGlobalVariables->mapname)
		return false;

	std::filesystem::path graphsDir(AIN_GRAPHS_DIR);
	char szExePath[MAX_PATH];

	if (GetModuleFileNameA(nullptr, szExePath, MAX_PATH))
	{
		std::error_code ec;
		const std::filesystem::path rootGraphsDir = std::filesystem::path(szExePath).parent_path() / AIN_GRAPHS_DIR;

		if (std::filesystem::exists(rootGraphsDir, ec))
			graphsDir = rootGraphsDir;
	}

	outPath = graphsDir / g_ServerGlobalVariables->mapname;
	outPath += pszSuffix;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: converts a node to its file record
//-----------------------------------------------------------------------------
CAI_NodeDisk AIN_MakeDiskNode(const CAI_Node* const pNode)
{
	CAI_NodeDisk disk{};

	disk.m_vOrigin[0] = pNode->m_vOrigin.x;
	disk.m_vOrigin[1] = pNode->m_vOrigin.y;
	disk.m_vOrigin[2] = pNode->m_vOrigin.z;
	disk.m_flYaw = pNode->m_flYaw;
	memcpy(disk.m_flVOffset, pNode->m_flVOffset, sizeof(disk.m_flVOffset));
	disk.m_nNodeType = static_cast<char>(pNode->m_eNodeType);
	disk.m_nNodeInfo = pNode->m_eNodeInfo & AINET_NODE_SAVE_MASK;

	for (int i = 0; i < MAX_HULLS; i++)
		disk.m_Zone[i] = static_cast<short>(pNode->m_Zone[i]);

	memcpy(disk.m_nSafety, pNode->m_nSafety, sizeof(disk.m_nSafety));
	disk.m_iCluster = pNode->m_iCluster;
	disk.m_iTraverseIndex = AIN_GetDiskTraverseIndex(pNode);
	memcpy(disk.m_ScriptData, pNode->m_ScriptData, sizeof(disk.m_ScriptData));

	return disk;
}

//-----------------------------------------------------------------------------
// Purpose: writers
//-----------------------------------------------------------------------------
template <typename T>
static void AIN_Put(std::ofstream& stream, const T& value)
{
	stream.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

static int AIN_CountDiskLinks(const CAI_Network* const pNetwork)
{
	int nLinks = 0;

	for (int i = 0; i < pNetwork->m_iNumNodes; i++)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
			continue;

		for (int j = 0; j < pNode->m_nLinks; j++)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

			if (pLink && pLink->m_iSrcID == pNode->m_iID)
				++nLinks;
		}
	}

	return nLinks;
}

static void AIN_WriteLinks(std::ofstream& stream, const CAI_Network* const pNetwork)
{
	for (int i = 0; i < pNetwork->m_iNumNodes; i++)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
			continue;

		for (int j = 0; j < pNode->m_nLinks; j++)
		{
			const CAI_NodeLink* const pLink = pNode->m_pLinks[j];

			// Each link is stored once, by the node it starts at.
			if (!pLink || pLink->m_iSrcID != pNode->m_iID)
				continue;

			CAI_NodeLinkDisk disk;
			disk.m_iSrcID = pLink->m_iSrcID;
			disk.m_iDestID = pLink->m_iDestID;
			disk.m_LinkInfo = pLink->m_LinkInfo;
			memcpy(disk.m_iAcceptedMoveTypes, pLink->m_iAcceptedMoveTypes, sizeof(disk.m_iAcceptedMoveTypes));

			AIN_Put(stream, disk);
		}
	}
}

static void AIN_WriteHammerIDs(std::ofstream& stream, const CAI_Network* const pNetwork)
{
	const int* const pNodeIndexTable = AI_GetNodeIndexTable();

	for (int i = 0; i < pNetwork->m_iNumNodes; i++)
		AIN_Put(stream, pNodeIndexTable ? pNodeIndexTable[i] : 0);
}

static void AIN_WriteTraverseNodes(std::ofstream& stream)
{
	const short nCount = static_cast<short>(std::max(0, g_pAITraverseNodes->m_Size));
	AIN_Put(stream, nCount);

	for (int i = 0; i < nCount; i++)
	{
		const CAI_TraverseNode node = g_pAITraverseNodes->m_pMemory ? g_pAITraverseNodes->m_pMemory[i] : CAI_TraverseNode{};
		AIN_Put(stream, node);
	}
}

static void AIN_WriteHullZoneConnectivity(std::ofstream& stream, const CAI_Network* const pNetwork)
{
	for (int nHull = 0; nHull < MAX_HULLS; nHull++)
	{
		const int nZones = std::max(0, pNetwork->m_iNumZones[nHull]);
		const uint16 nBits = static_cast<uint16>(std::min(nZones * nZones, 0xFFFF));
		const uint16 nDWords = static_cast<uint16>((nBits + 31) >> 5);

		AIN_Put(stream, nZones);
		AIN_Put(stream, nBits);
		AIN_Put(stream, nDWords);

		const CAI_VarBitVec& bitVec = pNetwork->m_HullZoneConnectivity[nHull];
		const uint32* const pData = bitVec.m_pData ? bitVec.m_pData : &bitVec.m_iInline;

		for (int i = 0; i < nDWords; i++)
			AIN_Put(stream, i < bitVec.m_nDWords ? pData[i] : 0u);
	}
}

static void AIN_WriteClusters(std::ofstream& stream)
{
	const int nCount = std::max(0, g_pAIPathClusters->m_Size);
	AIN_Put(stream, nCount);

	for (int i = 0; i < nCount; i++)
	{
		const CAI_Cluster* const pCluster = AIN_GetCluster(i);

		if (!pCluster)
		{
			// Index, flags, origin, member count, link count, safety.
			AIN_Put(stream, 0);
			AIN_Put(stream, '\0');
			AIN_Put(stream, AIVector_t{});
			AIN_Put(stream, 0);
			AIN_Put(stream, 0);
			AIN_Put(stream, '\0');
			continue;
		}

		AIN_Put(stream, pCluster->m_nIndex);
		AIN_Put(stream, pCluster->m_nFlags);
		AIN_Put(stream, pCluster->m_vOrigin);

		const int nMembers = std::max(0, pCluster->m_Nodes.m_Size);
		AIN_Put(stream, nMembers);

		for (int j = 0; j < nMembers; j++)
			AIN_Put(stream, static_cast<short>(pCluster->m_Nodes.m_pMemory ? pCluster->m_Nodes.m_pMemory[j] : 0));

		const int nLinks = std::max(0, pCluster->m_Links.m_Size);
		AIN_Put(stream, nLinks);

		for (int j = 0; j < nLinks; j++)
			AIN_Put(stream, static_cast<short>(pCluster->m_Links.m_pMemory ? pCluster->m_Links.m_pMemory[j] : 0));

		AIN_Put(stream, pCluster->m_nSafety);
	}
}

static void AIN_WriteClusterLinks(std::ofstream& stream)
{
	const int nCount = std::max(0, g_pAIClusterLinks->m_Size);
	AIN_Put(stream, nCount);

	for (int i = 0; i < nCount; i++)
	{
		const CAI_ClusterLink* const pLink = g_pAIClusterLinks->m_pMemory ? g_pAIClusterLinks->m_pMemory[i] : nullptr;
		CAI_ClusterLinkDisk disk{};

		if (pLink)
		{
			disk.m_iSrcID = pLink->m_iSrcID;
			disk.m_iDestID = pLink->m_iDestID;
			disk.m_flDistance = pLink->m_flDistance;
			disk.m_nFlags = pLink->m_nFlags;
			disk.m_nSrcMoves = pLink->m_nSrcMoves;
			disk.m_nDestMoves = pLink->m_nDestMoves;
		}

		AIN_Put(stream, disk);
	}
}

//-----------------------------------------------------------------------------
// Purpose: reads the map version and crc of an existing file of the current
//          version
//-----------------------------------------------------------------------------
static bool AIN_ReadHeader(const std::filesystem::path& ainPath, int& nMapVersion, int& nCrc)
{
	std::ifstream stream(ainPath, std::ios::binary);

	if (!stream.is_open())
		return false;

	int header[3] = {};
	stream.read(reinterpret_cast<char*>(header), sizeof(header));

	if (!stream.good() || header[0] != AINET_VERSION_NUMBER)
		return false;

	nMapVersion = header[1];
	nCrc = header[2];
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: writes the network and the builder's tables to a file
//-----------------------------------------------------------------------------
bool AIN_WriteFile(CAI_Network* const pNetwork, const std::filesystem::path& writePath, const std::filesystem::path& sourcePath, const bool bRefreshSafety)
{
	if (!pNetwork || !pNetwork->m_pAInode)
	{
		Warning(eDLL_T::SERVER, "dumpain: no valid AI network.\n");
		return false;
	}

	if (bRefreshSafety)
		AIN_ComputeNodeSafety(pNetwork);

	// A graph built from the map's entities gets the map version and the CRC
	// captured when the build started (the CRC the server's header check
	// computes for the loaded map, so the stock check finds it current); the
	// header of an .ain already on disk may belong to other node entities.
	// Otherwise the header of an existing graph of the current version is
	// kept, and a new graph gets the CRC computed now.
	int nMapVersion = g_ServerGlobalVariables ? g_ServerGlobalVariables->mapversion : 0;
	int nCrc = 0;
	uint32 nMapCrc;

	if (AIGraphBuild_GetCapturedMapCrc(nMapCrc))
	{
		nCrc = static_cast<int>(nMapCrc);
	}
	else if (!AIN_ReadHeader(sourcePath, nMapVersion, nCrc))
	{
		if (!AIGraphBuild_ComputeMapCrc(nMapCrc))
		{
			Warning(eDLL_T::SERVER, "dumpain: no map is loaded; cannot compute the graph's map CRC.\n");
			return false;
		}

		nCrc = static_cast<int>(nMapCrc);
	}

	std::error_code ec;
	std::filesystem::create_directories(writePath.parent_path(), ec);

	std::ofstream stream(writePath, std::ofstream::binary);

	if (!stream.is_open())
	{
		Warning(eDLL_T::SERVER, "dumpain: failed to open '%s' for writing.\n", writePath.string().c_str());
		return false;
	}

	AIN_Put(stream, AINET_VERSION_NUMBER);
	AIN_Put(stream, nMapVersion);
	AIN_Put(stream, nCrc);
	AIN_Put(stream, pNetwork->m_iNumNodes);

	for (int i = 0; i < pNetwork->m_iNumNodes; i++)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];
		AIN_Put(stream, pNode ? AIN_MakeDiskNode(pNode) : CAI_NodeDisk{});
	}

	const int nLinks = AIN_CountDiskLinks(pNetwork);
	AIN_Put(stream, nLinks);
	AIN_WriteLinks(stream, pNetwork);

	AIN_WriteHammerIDs(stream, pNetwork);
	AIN_WriteTraverseNodes(stream);
	AIN_WriteHullZoneConnectivity(stream, pNetwork);
	AIN_WriteClusters(stream);
	AIN_WriteClusterLinks(stream);
	AIN_Put(stream, pNetwork->m_iScriptVersion);

	const bool bGood = stream.good();
	stream.close();

	if (!bGood)
	{
		Warning(eDLL_T::SERVER, "dumpain: failed while writing '%s'.\n", writePath.string().c_str());
		return false;
	}

	Msg(eDLL_T::SERVER, "dumpain: wrote '%s' (%d nodes, %d links).\n", writePath.string().c_str(), pNetwork->m_iNumNodes, nLinks);
	return true;
}
