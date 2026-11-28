//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose:		Base combat character with no AI
//
// $Workfile:     $
// $Date:         $
//
//-----------------------------------------------------------------------------
// $Log: $
//
// $NoKeywords: $
//=============================================================================//

#ifndef AI_NODE_H
#define AI_NODE_H
#pragma once

#include "tier0/platform.h"
#include "tier1/utlvector.h"
#include "bitvec.h"
#include "public/engine/maxteams.h"
constexpr int MAX_HULLS = 5;
class Vector;
struct AIVector_t
{
	float x;
	float y;
	float z;
};

enum AI_ZoneIds_t
{
	AI_NODE_ZONE_UNKNOWN	= 0,
	AI_NODE_ZONE_SOLO 	 	= 1,
	AI_NODE_ZONE_UNIVERSAL	= 3,
	AI_NODE_FIRST_ZONE		= 4,
};

class	CAI_Network;
class	CAI_Link;
class	CAI_Hint;
class	CAI_BaseNPC;

#define NOT_CACHED			-2			// Returned if data not in cache
#define	NO_NODE				-1			// Returned when no node meets the qualification

#define	MAX_NODE_LINK_DIST			60*12		// Maximum connection length between nodes as well as furthest
#define	MAX_NODE_LINK_DIST_SQ		(MAX_NODE_LINK_DIST*MAX_NODE_LINK_DIST)	//   distance allowed to travel to node via local moves

#define	MAX_AIR_NODE_LINK_DIST		120*12	// Maximum connection length between air nodes as well as furthest
#define	MAX_AIR_NODE_LINK_DIST_SQ   (MAX_AIR_NODE_LINK_DIST*MAX_AIR_NODE_LINK_DIST)	//   distance allowed to travel to node via local moves


	
#define	NODE_HEIGHT			8	// how high to lift nodes off the ground after we drop them all (make stair/ramp mapping easier)
#define NODE_CLIMB_OFFSET	8

#define	HULL_TEST_STEP_SIZE 16  // how far the test hull moves on each step

//=========================================================
//	The type of node
//=========================================================
enum NodeType_e : int
{
	NODE_ANY,			// Used to specify any type of node (for search)
	NODE_DELETED,		// Used in wc_edit mode to remove nodes during runtime     
	NODE_GROUND,     
	NODE_AIR,       
	NODE_CLIMB,  
	NODE_WATER     
};

constexpr uint32 bits_NODE_INFO_INDOOR          = 0x00080000; // Inside a trigger_indoor_area.
constexpr uint32 bits_NODE_INFO_REJECTED        = 0x00100000; // Traverse endpoint without usable ground.
constexpr uint32 bits_NODE_INFO_STARTSOLID      = 0x00200000; // No clearance for the ground hull.
constexpr uint32 bits_NODE_INFO_TRAVERSE_START  = 0x00800000; // First endpoint of a traverse.
constexpr uint32 bits_NODE_INFO_TRAVERSE_END    = 0x01000000; // Second endpoint of a traverse.
constexpr uint32 bits_NODE_INFO_FLOOD_SEED      = 0x02000000; // Start of the reachability flood fill.
constexpr uint32 bits_NODE_INFO_FLOOD_REACHED   = 0x04000000; // Reached by the flood fill.
constexpr uint32 bits_NODE_INFO_KEEP_POSITION   = 0x08000000; // Ground node keeps its placed position.
constexpr uint32 bits_NODE_INFO_NO_GROUND       = 0x80000000; // Ground trace found nothing; never clustered.
constexpr uint32 AINET_NODE_SAVE_MASK           = 0x0FFFFFFF; // Info bits the file stores.

// Zone a node of hull 0 is in when the zone pass left it out of every zone;
// such nodes do not count towards a cluster's safety.
constexpr int AI_NODE_ZONE_EXCLUDED = 2;

//-----------------------------------------------------------------------------
// Link move bits (m_iAcceptedMoveTypes) and link info bits (m_LinkInfo)
//-----------------------------------------------------------------------------
constexpr uint8 AI_LINK_MOVE_GROUND          = 0x01;
constexpr uint8 AI_LINK_MOVE_TRAVERSE_LOW    = 0x20; // Traverse types 0, 2 and 4.
constexpr uint8 AI_LINK_MOVE_TRAVERSE_HIGH   = 0x40; // Traverse types 8, 9, 12 and 13.
constexpr uint8 AI_LINK_MOVE_TRAVERSE_MASK   = AI_LINK_MOVE_TRAVERSE_LOW | AI_LINK_MOVE_TRAVERSE_HIGH;
constexpr uint8 AI_LINK_MOVE_CLUSTER_MASK    = AI_LINK_MOVE_GROUND | AI_LINK_MOVE_TRAVERSE_MASK;
constexpr uint8 AI_LINK_MOVE_FLOOD_MASK      = 0xBF; // Every move type but bit 6.
constexpr uint8 AI_LINK_INFO_ONE_WAY         = 0x01;

//-----------------------------------------------------------------------------
// Purpose: a connection between two nodes
//-----------------------------------------------------------------------------
#pragma pack(push, 1)
struct CAI_NodeLink
{
	short m_iSrcID;                             //0x0000
	short m_iDestID;                            //0x0002
	uint8 m_iAcceptedMoveTypes[MAX_HULLS];    //0x0004
	char m_Unknown09;                           //0x0009
	uint8 m_LinkInfo;                         //0x000A
	char m_Unknown0B[5];                        //0x000B
	void* m_pDynamicLink;                       //0x0010 Set for links a dynamic link controls.

	bool IsOneWay() const { return (m_LinkInfo & AI_LINK_INFO_ONE_WAY) != 0; }
};
#pragma pack(pop)
static_assert(sizeof(CAI_NodeLink) == 0x18);


//=============================================================================
//	>> CAI_Node
//=============================================================================

#pragma pack(push, 1)
struct CAI_Node
{
	// Uses the server's original 0xA8 allocation and constructor.
	static CAI_Node* Create(int nID, const AIVector_t* pOrigin, float flYaw);

	CAI_Hint*		GetHint()					{ return static_cast<CAI_Hint*>(m_pHint); }
	void			SetHint( CAI_Hint *pHint )	{ m_pHint = pHint; }

	int				NumLinks() const		{ return m_nLinks; }
	CAI_NodeLink *	GetLinkByIndex( int i )	{ return m_pLinks[i]; }

	int 			GetId() const			{ return m_iID; }

	const AIVector_t &	GetOrigin() const	{ return m_vOrigin; }
	AIVector_t &		AccessOrigin()		{ return m_vOrigin; }
	float			GetYaw() const			{ return m_flYaw;	}

	NodeType_e		SetType( NodeType_e type ) { m_eNodeType = type; return type; }
	NodeType_e		GetType() const			{ return static_cast<NodeType_e>(m_eNodeType); }

	int m_iID;                          //0x0000
	AIVector_t m_vOrigin;               //0x0004
	float m_flVOffset[MAX_HULLS];       //0x0010
	float m_flYaw;                      //0x0024
	int m_eNodeType;                    //0x0028
	uint32 m_eNodeInfo;               //0x002C
	int m_Zone[MAX_HULLS];              //0x0030
	uint8 m_nSafety[MAX_HULLS];       //0x0044 Safety value 0..10 per hull.
	char m_Unknown49[3];
	float m_flSafetyCost[MAX_HULLS];    //0x004C Path cost derived from m_nSafety.
	CAI_NodeLink** m_pLinks;            //0x0060 CUtlVector<CAI_NodeLink*> memory.
	char m_Unknown68[16];
	int m_nLinks;                       //0x0078
	char m_Unknown7C[4];
	short m_iCluster;                   //0x0080 Index into the path clusters, -1 for none.
	char m_Unknown82[6];
	void* m_pHint;                      //0x0088
	char m_Unknown90[4];
	int m_iTraverseIndex;               //0x0094 The file keeps it as a short, -1 for none.
	char m_Unknown98[4];
	char m_ScriptData[8];               //0x009C
};
#pragma pack(pop)
static_assert(offsetof(CAI_Node, m_eNodeInfo) == 0x2C);
static_assert(offsetof(CAI_Node, m_nSafety) == 0x44);
static_assert(offsetof(CAI_Node, m_pLinks) == 0x60);
static_assert(offsetof(CAI_Node, m_nLinks) == 0x78);
static_assert(offsetof(CAI_Node, m_iCluster) == 0x80);
static_assert(offsetof(CAI_Node, m_pHint) == 0x88);
static_assert(offsetof(CAI_Node, m_iTraverseIndex) == 0x94);
static_assert(offsetof(CAI_Node, m_ScriptData) == 0x9C);


//-----------------------------------------------------------------------------
// Purpose: a group of mutually reachable ground nodes
//
// Layout with the SDK's team patches (game/server/maxteams_server.cpp): the
// stock object (0xA0 bytes) holds float[TEAM_ARRAY_STOCK] at 0x58 and the
// safety fields at 0x98/0x9C; the SDK grows the per-team array to
// TEAM_COUNT_SDK and moves the safety fields behind it, in every process.
//-----------------------------------------------------------------------------
#pragma pack(push, 1)
struct CAI_Cluster
{
	int m_nIndex;                       //0x0000
	char m_Unknown04;
	char m_nFlags;                      //0x0005 Bit 0: members are not all connected.
	char m_Unknown06[2];
	AIVector_t m_vOrigin;               //0x0008 Centroid of the members.
	char m_Unknown14[4];
	CServerUtlVector<int> m_Nodes;      //0x0018 Member node ids.
	CServerUtlVector<int> m_Links;      //0x0038 Indices into the cluster links.
	float m_flTeamTime[TEAM_COUNT_SDK]; //0x0058 Per team: a game time the AI code stores and compares [INFERENCE: name].
	float m_flSafetyCost;               //stock 0x0098
	char m_nSafety;                     //stock 0x009C Median safety of the members.
	char m_Unknown9D[3];
};
#pragma pack(pop)
constexpr ptrdiff_t AI_CLUSTER_TEAM_TIME_OFFSET = 0x58;
constexpr ptrdiff_t AI_CLUSTER_SAFETY_COST_OFFSET = AI_CLUSTER_TEAM_TIME_OFFSET + TEAM_COUNT_SDK * ptrdiff_t(sizeof(float));
constexpr ptrdiff_t AI_CLUSTER_SAFETY_OFFSET = AI_CLUSTER_SAFETY_COST_OFFSET + ptrdiff_t(sizeof(float));
constexpr size_t AI_CLUSTER_SIZE = size_t(AI_CLUSTER_SAFETY_OFFSET) + 4;
static_assert(sizeof(CAI_Cluster) == AI_CLUSTER_SIZE);
static_assert(offsetof(CAI_Cluster, m_Nodes) == 0x18);
static_assert(offsetof(CAI_Cluster, m_Links) == 0x38);
static_assert(offsetof(CAI_Cluster, m_flTeamTime) == AI_CLUSTER_TEAM_TIME_OFFSET);
static_assert(offsetof(CAI_Cluster, m_flSafetyCost) == AI_CLUSTER_SAFETY_COST_OFFSET);
static_assert(offsetof(CAI_Cluster, m_nSafety) == AI_CLUSTER_SAFETY_OFFSET);

constexpr char AI_CLUSTER_DISCONNECTED = 0x01;

//-----------------------------------------------------------------------------
// Purpose: a connection between two clusters
//-----------------------------------------------------------------------------
struct CAI_ClusterLink
{
	short m_iSrcID;      //0x0000
	short m_iDestID;     //0x0002
	float m_flDistance;  //0x0004
	char m_nFlags;       //0x0008 Bit 0: redundant, a shorter route covers it.
	char m_nSrcMoves;    //0x0009 Move bits from the source cluster.
	char m_nDestMoves;   //0x000A Move bits from the destination cluster.
	char m_Unknown0B;
};
static_assert(sizeof(CAI_ClusterLink) == 0xC);

constexpr char AI_CLUSTER_LINK_REDUNDANT = 0x01;

//-----------------------------------------------------------------------------
// Purpose: a 'traverse' entity of the map
//-----------------------------------------------------------------------------
struct CAI_TraverseNode
{
	AIVector_t m_vOrigin;   //0x0000
	float m_flYaw;          //0x000C
	int m_TraverseType;     //0x0010
};
static_assert(sizeof(CAI_TraverseNode) == 0x14);

#endif // AI_NODE_H
