//=============================================================================//
// Purpose: Native AI network node allocation and links.
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include <algorithm>
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/ai_maxnodes.h"

static CAI_Node*(*v_CAI_Network__AddNode)(CAI_Network* thisptr, const AIVector_t* pOrigin, float flYaw);
static CAI_NodeLink*(*CAI_Network__CreateLink)(CAI_Network* thisptr, int iSrcID, int iDestID);

// Stock capacity of the node pointer array (and of the edit tools' tables).
constexpr int AI_NODE_ARRAY_STOCK_CAPACITY = 4000;
// CAI_NetworkEditTools members (constructor +0x367B70) beside those in
// ai_networkmanager.h.
constexpr ptrdiff_t AINETWORKEDITTOOLS_WCPOSITIONS_OFFSET = 0x08; // Vector*, edit mode only
constexpr ptrdiff_t AINETWORKEDITTOOLS_NETWORK_OFFSET     = 0x28; // CAI_Network*
constexpr size_t AINETWORKEDITTOOLS_WCPOSITION_SIZE = sizeof(AIVector_t);
constexpr uint8 AINETWORKEDITTOOLS_HAMMERID_FILL = 0xFF; // The constructor fills -1.

//-----------------------------------------------------------------------------
// Purpose: number of elements of 'nElemSize' bytes a server heap block holds
//-----------------------------------------------------------------------------
static size_t AI_GetBlockCapacity(void* const pBlock, const size_t nElemSize)
{
	return pBlock ? v_Server_msize(pBlock) / nElemSize : 0;
}

//-----------------------------------------------------------------------------
// Purpose: moves a server heap block into a new one of 'nNewBytes' bytes; the
//          part past the old block is filled with 'nFill'
//-----------------------------------------------------------------------------
static void* AI_GrowBlock(void* const pOld, const size_t nNewBytes, const uint8 nFill)
{
	const size_t nOldBytes = pOld ? std::min(v_Server_msize(pOld), nNewBytes) : 0;
	uint8* const pNew = static_cast<uint8*>(v_ServerOperatorNew(nNewBytes));

	if (nOldBytes)
		memcpy(pNew, pOld, nOldBytes);

	memset(pNew + nOldBytes, nFill, nNewBytes - nOldBytes);

	if (pOld)
		v_ServerFree(pOld);

	return pNew;
}

//-----------------------------------------------------------------------------
// Purpose: capacity of the node array that holds 'nNeeded' nodes
//-----------------------------------------------------------------------------
static int AI_GetNodeArrayCapacity(const int nNeeded)
{
	int nCapacity = AI_NODE_ARRAY_STOCK_CAPACITY;

	while (nCapacity < nNeeded)
		nCapacity *= 2;

	return std::min(nCapacity, AI_MAX_NODES);
}

//-----------------------------------------------------------------------------
// Purpose: grows an edit tools table of the network to 'nCapacity' entries
//          when it holds fewer than 'nNeeded'
//-----------------------------------------------------------------------------
static void AI_GrowEditToolsTable(const uintp pEditTools, const ptrdiff_t nOffset, const size_t nElemSize,
	const uint8 nFill, const int nNeeded, const int nCapacity)
{
	void** const ppTable = reinterpret_cast<void**>(pEditTools + nOffset);

	// The Worldcraft position table exists only in edit mode.
	if (!*ppTable || AI_GetBlockCapacity(*ppTable, nElemSize) >= static_cast<size_t>(nNeeded))
		return;

	*ppTable = AI_GrowBlock(*ppTable, nElemSize * nCapacity, nFill);
}

//-----------------------------------------------------------------------------
// Purpose: the edit tools' tables of the network hold 'nNeeded' nodes
//-----------------------------------------------------------------------------
static void AI_GrowEditToolsTables(const CAI_Network* const pNetwork, const int nNeeded, const int nCapacity)
{
	const CAI_NetworkManager* const pManager = AI_GetNetworkManager();

	if (!pManager)
		return;

	const uintp pEditTools = *reinterpret_cast<const uintp*>(reinterpret_cast<uintp>(pManager) + AINETWORKMANAGER_EDITOPS_OFFSET);

	if (!pEditTools || *reinterpret_cast<const CAI_Network* const*>(pEditTools + AINETWORKEDITTOOLS_NETWORK_OFFSET) != pNetwork)
		return;

	AI_GrowEditToolsTable(pEditTools, AINETWORKEDITTOOLS_NODEINDEXTABLE_OFFSET, sizeof(int),
		AINETWORKEDITTOOLS_HAMMERID_FILL, nNeeded, nCapacity);
	AI_GrowEditToolsTable(pEditTools, AINETWORKEDITTOOLS_WCPOSITIONS_OFFSET, AINETWORKEDITTOOLS_WCPOSITION_SIZE,
		0, nNeeded, nCapacity);
}
//-----------------------------------------------------------------------------
// Purpose: creates a node at the end of the node array
//-----------------------------------------------------------------------------
CAI_Node* CAI_Network::AddNode(const AIVector_t* pOrigin, float flYaw)
{
	auto* const thisptr = this;
	const int nID = thisptr->m_iNumNodes;

	if (nID >= AI_MAX_NODES)
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "Too many path nodes in map (more than %d)\n", AI_MAX_NODES);
		return nullptr;
	}

	const int nCapacity = AI_GetNodeArrayCapacity(nID + 1);

	// As the game: an array without a first node (none yet, or the loader's
	// zeroed array sized by the file) is replaced, not kept.
	if (!thisptr->m_pAInode || !thisptr->m_pAInode[0])
	{
		if (thisptr->m_pAInode)
			v_ServerFree(thisptr->m_pAInode);

		thisptr->m_pAInode = static_cast<CAI_Node**>(v_ServerOperatorNew(sizeof(CAI_Node*) * nCapacity));
	}
	else if (AI_GetBlockCapacity(thisptr->m_pAInode, sizeof(CAI_Node*)) <= static_cast<size_t>(nID))
	{
		thisptr->m_pAInode = static_cast<CAI_Node**>(AI_GrowBlock(thisptr->m_pAInode, sizeof(CAI_Node*) * nCapacity, 0));
	}

	CAI_Node* const pNode = CAI_Node::Create(nID, pOrigin, flYaw);

	thisptr->m_pAInode[nID] = pNode;
	thisptr->m_iNumNodes = nID + 1;

	// Callers write the new node's Hammer id (and position) right after.
	AI_GrowEditToolsTables(thisptr, nID + 1, nCapacity);
	return pNode;
}

DECLARE_HOOK(VAI_MaxNodesAddNode, "server_local.dll + 0x363880 : 48 89 5C 24 10 57 48 83 EC 30 48 8B D9 0F 29 74 24 20 48 8B 89 80 00 00", &v_CAI_Network__AddNode, &CAI_Network::AddNode);
CAI_NodeLink* CAI_Network::CreateLink(int iSrcID, int iDestID)
{
	return CAI_Network__CreateLink(this, iSrcID, iDestID);
}

ON_DLL_LOAD("server_local.dll", VAI_NetworkBindings, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x363950, "48 89 6C 24 10 56 57 41 56 48 83 EC 20 49 63 E8 4C 8B D1 4C 63 F2").GetPtr(CAI_Network__CreateLink);
		LogFunAdr("CAI_Network::CreateLink", CAI_Network__CreateLink);
});
