//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef AI_NETWORK_H
#define AI_NETWORK_H

#ifdef _WIN32
#pragma once
#endif

#include "ispatialpartition.h"
#include "tier1/utlpriorityqueue.h"
#include "game/server/ai_node.h"

// ------------------------------------

struct CAI_Node;
class CVarBitVec;
class INodeListFilter;

struct AI_Waypoint_t;
class CAI_BaseNPC;
class CAI_Link;
class CAI_DynamicLink;

//-----------------------------------------------------------------------------

class CAI_NetworkManager;

//-----------------------------------------------------------------------------

#define	AI_MAX_NODE_LINKS 30
#define MAX_NODES 1500

//-----------------------------------------------------------------------------
// 
// Utility classes used by CAI_Network
//
//-----------------------------------------------------------------------------

abstract_class INearestNodeFilter
{
public:
	virtual bool IsValid( CAI_Node *pNode ) = 0;
	virtual bool ShouldContinue() = 0;
};

//-------------------------------------

struct AI_NearNode_t
{
	AI_NearNode_t() {}
	AI_NearNode_t( int index, float nodedist ) { dist = nodedist; nodeIndex = index; }
	float	dist;
	int		nodeIndex;
};

//-------------------------------------

class CNodeList : public CUtlPriorityQueue<AI_NearNode_t>
{
public:
	static bool IsLowerPriority( const AI_NearNode_t &node1, const AI_NearNode_t &node2 )
	{
		// nodes with greater distance are lower priority
		return node1.dist > node2.dist;
	}
	static bool RevIsLowerPriority( const AI_NearNode_t &node1, const AI_NearNode_t &node2 )
	{
		// nodes with lower distance are lower priority
		return node2.dist > node1.dist;
	}

	CNodeList( int growSize = 0, int initSize = 0 ) : CUtlPriorityQueue<AI_NearNode_t>( growSize, initSize, IsLowerPriority ) {}
	CNodeList( AI_NearNode_t *pMemory, int count ) : CUtlPriorityQueue<AI_NearNode_t>( pMemory, count, IsLowerPriority ) {}
};

//-----------------------------------------------------------------------------
// CAI_Network
//
// Purpose: Stores a node graph through which an AI may pathfind
//-----------------------------------------------------------------------------

#pragma pack(push, 1)
class CAI_Network : public IPartitionEnumerator
{
public:
	CAI_Network() = delete;
	CAI_Network(const CAI_Network&) = delete;
	CAI_Network& operator=(const CAI_Network&) = delete;
	~CAI_Network() = delete;

	// Complete target table: +0x8B1D00 contains only EnumElement, ending at
	// CNodeFilter's COL (+0x8B1D08). +0x363B90 returns ITERATION_CONTINUE.
	IterationRetval_t EnumElement(IHandleEntity* pHandleEntity) override;
	CAI_Node* AddNode(const AIVector_t* pOrigin, float flYaw);
	CAI_NodeLink* CreateLink(int iSrcID, int iDestID);
	int m_iNumLinks;                                //0x0008
	char m_Unknown0C[4];
	CAI_VarBitVec m_HullZoneConnectivity[MAX_HULLS]; //0x0010 Zone x zone bits per hull.
	int m_iNumZones[MAX_HULLS];                     //0x0060
	int m_iScriptVersion;                           //0x0074
	int m_iNumNodes;                                //0x0078
	char m_Unknown7C[4];
	CAI_Node** m_pAInode;                           //0x0080

	// Returns the node at an array index, or null.
	CAI_Node* GetNode(const int nIndex) const
	{
		return (m_pAInode && nIndex >= 0 && nIndex < m_iNumNodes) ? m_pAInode[nIndex] : nullptr;
	}
	int				NumNodes() const 	{ return m_iNumNodes; }
	CAI_Node**		AccessNodes() const	{ return m_pAInode; }
};
#pragma pack(pop)
static_assert(offsetof(CAI_Network, m_HullZoneConnectivity) == 0x10);
static_assert(offsetof(CAI_Network, m_iNumZones) == 0x60);
static_assert(offsetof(CAI_Network, m_iScriptVersion) == 0x74);
static_assert(offsetof(CAI_Network, m_iNumNodes) == 0x78);
static_assert(offsetof(CAI_Network, m_pAInode) == 0x80);

// Value the script version is set to before CodeCallback_AINFileBuilt runs.
constexpr int AINET_SCRIPT_VERSION_UNSET = -1;

//-----------------------------------------------------------------------------
// CAI_NetworkEditTools
//
// Purpose: Provides the operations used when building levels, whether in-game
//			debugging tools or editor related items.
//
//-----------------------------------------------------------------------------


// ------------------------------------
// Debug overlay bits

enum DebugNetOverlayBits_e
{
	bits_debugOverlayNodes			=	0x00000001,		// show node
	bits_debugOverlayNodesLev2		=	0x00000002,		// show nodes and text

	bits_debugOverlayHulls			=	0x00000004,		// show hulls
	bits_debugOverlayConnections	=	0x00000008,		// show connections
	bits_debugOverlayVisibility		=	0x00000010,		// show visibility
	bits_debugOverlayGraphConnect	=   0x00000020,		// show graph connectivity
	bits_debugOverlayGrid			=   0x00000040,		// show grid
	bits_debugOverlayHints			=	0x00000080,		// show hints
	bits_debugOverlayJumpConnections=	0x00000100,		// show jump connections
	bits_debugOverlayFlyConnections	=	0x00000200,		// show fly connections

	bits_debugNeedRebuild			=	0x10000000,		// network needs rebuilding
};

// ------------------------------------

// ----------------


//-----------------------------------------------------------------------------
// Purpose: returns the node with an id: the node at that index when its id
//          matches, otherwise the first node carrying the id; null if none
//-----------------------------------------------------------------------------
inline CAI_Node* AI_FindNodeByID(const CAI_Network* const pNetwork, const int iID)
{
	if (!pNetwork || !pNetwork->m_pAInode || iID < 0)
		return nullptr;

	CAI_Node* const pDirect = pNetwork->GetNode(iID);

	if (pDirect && pDirect->m_iID == iID)
		return pDirect;

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (pNode && pNode->m_iID == iID)
			return pNode;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: returns the node at the other end of a link, -1 if the link does
//          not touch the node
//-----------------------------------------------------------------------------
inline int AI_LinkOtherNodeID(const CAI_NodeLink* const pLink, const int iNodeID)
{
	if (!pLink)
		return -1;
	if (pLink->m_iSrcID == iNodeID)
		return pLink->m_iDestID;
	if (pLink->m_iDestID == iNodeID)
		return pLink->m_iSrcID;
	return -1;
}
//=============================================================================

#endif // AI_NETWORK_H
