//=============================================================================//
//
// Purpose: The .ain node graph file: on-disk layouts, paths and the writer.
//
// Layout (AINET_VERSION_NUMBER 54):
//   int version, int map version, int crc, int node count
//   CAI_NodeDisk[node count]              at AIN_NODES_OFFSET
//   int link count, CAI_NodeLinkDisk[link count]
//   int Hammer id per node
//   short traverse count, CAI_TraverseNode[count]
//   per hull: int zone count, ushort bit count, ushort dword count, dwords
//   int cluster count, clusters (see AIN_WriteClusters)
//   int cluster link count, CAI_ClusterLinkDisk[count]
//   int script version
//
//=============================================================================//
#ifndef AI_AINFILE_H
#define AI_AINFILE_H
#include "tier0/platform.h"
#include <climits>
#include <filesystem>
#include "game/server/ai_network.h"

class CAI_NetworkManager;

constexpr int AINET_VERSION_NUMBER = 54;

constexpr std::streamoff AIN_NODECOUNT_OFFSET = 0x0C;
constexpr std::streamoff AIN_NODES_OFFSET = 0x10;

#pragma pack(push, 1)
struct CAI_NodeDisk
{
	float m_vOrigin[3];
	float m_flYaw;
	float m_flVOffset[MAX_HULLS];
	char m_nNodeType;
	uint32 m_nNodeInfo;
	short m_Zone[MAX_HULLS];
	uint8 m_nSafety[MAX_HULLS];
	short m_iCluster;
	short m_iTraverseIndex;
	char m_ScriptData[8];
};
static_assert(sizeof(CAI_NodeDisk) == 68);

struct CAI_NodeLinkDisk
{
	short m_iSrcID;
	short m_iDestID;
	uint8 m_LinkInfo;
	uint8 m_iAcceptedMoveTypes[MAX_HULLS];
};
static_assert(sizeof(CAI_NodeLinkDisk) == 10);

struct CAI_ClusterLinkDisk
{
	short m_iSrcID;
	short m_iDestID;
	float m_flDistance;
	char m_nFlags;
	char m_nSrcMoves;
	char m_nDestMoves;
};
static_assert(sizeof(CAI_ClusterLinkDisk) == 11);
#pragma pack(pop)

// File offset of a node's script data.
inline std::streamoff AIN_GetScriptDataOffset(const int nNode)
{
	return AIN_NODES_OFFSET + static_cast<std::streamoff>(sizeof(CAI_NodeDisk)) * nNode
		+ static_cast<std::streamoff>(offsetof(CAI_NodeDisk, m_ScriptData));
}

// The traverse index as the file stores it: a short, -1 for none. The loader
// reads the full short and sign-extends it into the node's int ('cwde; mov
// [r14+94h], eax' at 0x365145); maps with more than 255 traverse entities
// (Kings Canyon) need more than the low byte.
inline short AIN_GetDiskTraverseIndex(const CAI_Node* const pNode)
{
	return (pNode->m_iTraverseIndex < 0 || pNode->m_iTraverseIndex > SHRT_MAX)
		? static_cast<short>(-1) : static_cast<short>(pNode->m_iTraverseIndex);
}

// Converts a node to its file record.
CAI_NodeDisk AIN_MakeDiskNode(const CAI_Node* const pNode);

// Sets 'outPath' to r1delta/maps/graphs/<map><pszSuffix> under the game
// root (the working directory if the game root has no such directory).
// False when no map is loaded.
bool AIN_BuildPathForCurrentMap(const char* const pszSuffix, std::filesystem::path& outPath);

// Writes the network and the builder's tables to 'writePath'. The map
// version and crc are taken from the .ain at 'sourcePath' when it has the
// current version, else they are the loaded map's (the values the server's
// header check compares). With bRefreshSafety the node safety values are
// recomputed first.
bool AIN_WriteFile(CAI_Network* const pNetwork, const std::filesystem::path& writePath, const std::filesystem::path& sourcePath, const bool bRefreshSafety);

// 'updateain legacy': rebuilds the graph with the server's partial rebuild
// and writes nodes and links over the existing file (ai_ainupdate_legacy.cpp).
void AIN_UpdateFileInPlace(CAI_NetworkManager* const pManager, CAI_Network* const pNetwork, const std::filesystem::path& ainPath);

// 'verifyain' (ai_ainverify.cpp).
void AIN_VerifyFile(const CAI_Network* const pNetwork, const std::filesystem::path& ainPath);

// Console commands (ai_aincommands.cpp). The ConCommand objects are in
// ai_networkmanager.cpp, which the hook registration always links in.
class CCommand;
void AIN_UpdateScriptData_f(const CCommand& args);
void AIN_Verify_f(const CCommand& args);
void AIN_Update_f(const CCommand& args);

#endif // AI_AINFILE_H
