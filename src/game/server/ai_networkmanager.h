//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose:
//
//=============================================================================//

#ifndef AI_NETWORKMANAGER_H
#define AI_NETWORKMANAGER_H

#include "tier0/platform.h"
#include "game/server/ai_network.h"
#include "game/server/ai_dynamiclink.h"
enum Hull_t : int;

#if defined( _WIN32 )
#pragma once
#endif

class CAI_NetworkEditTools;
class CAI_Network;
struct CAI_Node;
class CAI_Link;
class CAI_TestHull;

//-----------------------------------------------------------------------------
// CAI_NetworkManager
//
// Purpose: The entity in the level responsible for building the network if it
//			isn't there, saving & loading of the network, and holding the 
//			CAI_Network instance.
//
//-----------------------------------------------------------------------------

class CAI_NetworkManager
{
public:
	void DelayedInit();
	bool OpenAINFile(void* const pFileBuffer, const char* const pszPath);
	int64 ValidateAinHeader(void* const pFileBuffer, void* const pScratch);
	void LoadNetworkGraph(void* const pFileBuffer, const char* const pszPath);
	void StartRebuild();
	static void FixupHints();
	static void CrcNodeEntities(uint32* pCrc);
};
class CAI_NetworkBuilder
{
public:
	CAI_NetworkBuilder() = delete;
	static int64 BeginBuild();
	static void EndBuild();
	static void Rebuild();
	// Native stages accept a null, unused builder receiver.
	static void InitClimbNodePosition(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode);
	static void InitGroundNodePosition(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode);
	static void InitNeighbors(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode);
	static void InitLinks(void* pBuilder, CAI_Network* pNetwork, CAI_Node* pNode);
	static void ForceDynamicLinkNeighbors();
	static bool FloodFillZone(CServerUtlVector<CAI_VarBitVec>* pTable, CAI_Node** ppNodes, CAI_Node* pNode, int nZone, int nHull);
	static int ComputeConnection(void* pBuilder, CAI_Node* pSrc, CAI_Node* pDest, int nHull);
};

/* ==== CAI_NETWORKBUILDER ============================================================================================================================================== */
typedef void(*AINNodeStage_t)(void* thisptr, CAI_Network* pNetwork, CAI_Node* pNode);

inline int64(*CAI_NetworkBuilder__BeginBuild)(void);
inline void(*CAI_NetworkBuilder__EndBuild)(void);
inline void(*CAI_NetworkBuilder__Rebuild)(void);
inline AINNodeStage_t CAI_NetworkBuilder__InitClimbNodePosition;
inline AINNodeStage_t CAI_NetworkBuilder__InitGroundNodePosition;
inline AINNodeStage_t CAI_NetworkBuilder__InitNeighbors;
inline AINNodeStage_t CAI_NetworkBuilder__InitLinks;
inline void(*CAI_NetworkBuilder__ForceDynamicLinkNeighbors)(void);

//-----------------------------------------------------------------------------


//-----------------------------------------------------------------------------
// CAI_NetworkEditTools
//
// Purpose: Bridge class to Hammer node editing functionality
//
//-----------------------------------------------------------------------------

class CAI_NetworkEditTools
{
public:
	CAI_NetworkEditTools(CAI_NetworkManager *) = delete;
	CAI_NetworkEditTools(const CAI_NetworkEditTools&) = delete;
	CAI_NetworkEditTools& operator=(const CAI_NetworkEditTools&) = delete;
	~CAI_NetworkEditTools() = delete;
	// ----------------------
	//  Debug & Edit fields
	// ----------------------
	static CAI_Node *	m_pLastDeletedNode;						// For undo in wc edit mode
	static int			m_iHullDrawNum;							// Which hulls to draw
	static int			m_iVisibilityNode;						// Node I'm showing visibility for
	static int			m_iGConnectivityNode;					// Node I'm showing graph connectivity for
	static bool			m_bAirEditMode;							// Editing Air Nodes
	static bool			m_bLinkEditMode;						// Editing Links
	static float		m_flAirEditDistance;					// Distance editing Air Nodes

	static void			DrawHull(Hull_t eHull);
	static void			DrawNextHull(const char *ainet_name);			// Draws next hull set for the named ai network
	static void			SetDebugBits(const char *ainet_name,int debug_bit);

	static CAI_Node *	FindAINodeNearestFacing( const Vector &origin, const Vector &facing, float threshold, int nNodeType);
	static CAI_Link *	FindAILinkNearestFacing( const Vector &origin, const Vector &facing, float threshold);						

	//---------------
	// WC Editing 
	//---------------
	int					m_nNextWCIndex;				// Next unused index used by WC
	Vector *			m_pWCPosition;				// Array of vectors only used in wc edit mode

	//-----------------
	// Debugging Tools
	//-----------------
	int					m_debugNetOverlays;					// Which network debug overlays to draw
	void				DrawAINetworkOverlay(void);			// Draw network on the client

	void				RecalcUsableNodesForHull(void);		// Used only for debug drawing

	//-----------------
	void 				OnInit();

	int					GetNodeIdFromWCId( int nWCId );
	int					GetWCIdFromNodeId( int nNodeId );
	int *				m_pNodeIndexTable;						// Table of WC Id's to Engine Id's

	void				ClearRebuildFlags();					
	void				SetRebuildFlags();					
	void				DrawEditInfoOverlay();

#ifdef AI_PERF_MON	
	//----------------------
	// Performance stats
	//----------------------
	static	int			m_nPerfStatNN;
	static	int			m_nPerfStatPB;
	static	float		m_fNextPerfStatTime;
#endif

	CAI_NetworkManager *m_pManager;
	CAI_Network *		m_pNetwork;


};
static_assert(offsetof(CAI_NetworkEditTools, m_nNextWCIndex) == 0x00);
static_assert(offsetof(CAI_NetworkEditTools, m_pNodeIndexTable) == 0x18);

//-----------------------------------------------------------------------------
// CAI_NetworkManager members the SDK reads.
constexpr ptrdiff_t AINETWORKMANAGER_EDITOPS_OFFSET = 0x638; // CAI_NetworkEditTools*
constexpr ptrdiff_t AINETWORKMANAGER_NETWORK_OFFSET = 0x640; // CAI_Network*
constexpr ptrdiff_t AINETWORKMANAGER_FILECRC_OFFSET = 0x650; // uint32, CRC of the .ain header
constexpr ptrdiff_t AINETWORKMANAGER_MAPCRC_OFFSET  = 0x654; // uint32, CRC of the BSP lumps and node entity text

// CAI_NetworkEditTools members the SDK reads.
constexpr ptrdiff_t AINETWORKEDITTOOLS_NEXTWCINDEX_OFFSET     = 0x00; // int
constexpr ptrdiff_t AINETWORKEDITTOOLS_NODEINDEXTABLE_OFFSET  = 0x18; // int*, Hammer id per node

/* ==== CAI_NETWORKMANAGER ============================================================================================================================================== */
inline void(*CAI_NetworkManager__DelayedInit)(CAI_NetworkManager* thisptr);
inline bool(*CAI_NetworkManager__OpenAINFile)(CAI_NetworkManager* thisptr, void* pFileBuffer, const char* pszPath);
// Reads the 12 byte .ain header (file version, map version, CRC) and returns
// 0 valid, 1 file version < 46, 2 file version < 52, 3 map version differs
// from gpGlobals->mapversion, 4 CRC differs (compared only while developer >
// 0). Called once per map load, from server_local.dll+0x3666B3.
inline int64(*CAI_NetworkManager__ValidateAinHeader)(CAI_NetworkManager* thisptr, void* pFileBuffer, void* pScratch);
inline void(*CAI_NetworkManager__LoadNetworkGraph)(CAI_NetworkManager* thisptr, void* pFileBuffer, const char* pszPath);
inline void(*CAI_NetworkManager__StartRebuild)(CAI_NetworkManager* thisptr);
// Continues a CRC32 over the text of every info_node*, info_hint, traverse and
// trigger_indoor_area entity of the map's entity string.
inline void(*v_CAI_NetworkManager__CrcNodeEntities)(uint32* pCrc);

// The map's network manager and its network; null while no map is loaded.
inline CAI_NetworkManager** g_ppAINetworkManager;
inline CAI_Network** g_ppBigAINet;

// Static initializer of 'ai_ainRebuildOnMapStart': 'mov [flags], imm32'.
inline CMemory g_pAinRebuildOnMapStartFlags;

//-----------------------------------------------------------------------------
// Purpose: returns the network of the loaded map, or null
//-----------------------------------------------------------------------------
inline CAI_Network* AI_GetBigNet()
{
	return g_ppBigAINet ? *g_ppBigAINet : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: returns the network manager of the loaded map, or null
//-----------------------------------------------------------------------------
inline CAI_NetworkManager* AI_GetNetworkManager()
{
	return g_ppAINetworkManager ? *g_ppAINetworkManager : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: returns the Hammer id table of the manager's edit tools, or null
//-----------------------------------------------------------------------------
inline int* AI_GetNodeIndexTable(int** const ppNextWCIndex = nullptr)
{
	const CAI_NetworkManager* const pManager = AI_GetNetworkManager();

	if (!pManager)
		return nullptr;

	CAI_NetworkEditTools* const pEditOps = *reinterpret_cast<CAI_NetworkEditTools* const*>(reinterpret_cast<uintp>(pManager) + AINETWORKMANAGER_EDITOPS_OFFSET);

	if (!pEditOps)
		return nullptr;

	if (ppNextWCIndex)
		*ppNextWCIndex = &pEditOps->m_nNextWCIndex;

	return pEditOps->m_pNodeIndexTable;
}

#endif // AI_NETWORKMANAGER_H
