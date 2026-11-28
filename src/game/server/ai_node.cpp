//=============================================================================//
// Purpose: Native AI node allocation with the server allocator.
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include "game/server/ai_node.h"

static CAI_Node*(*CAI_Node__CAI_Node)(void* thisptr, int nID, const AIVector_t* pOrigin, float flYaw);
// Size of the stock node allocation (new(0A8h) in AddNode).
constexpr size_t AI_NODE_ALLOC_SIZE = 0xA8;

CAI_Node* CAI_Node::Create(int nID, const AIVector_t* pOrigin, float flYaw)
{
	return CAI_Node__CAI_Node(v_ServerOperatorNew(AI_NODE_ALLOC_SIZE), nID, pOrigin, flYaw);
}

ON_DLL_LOAD("server_local.dll", VAI_NodeBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x36D030, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 33 ED 48 C7").GetPtr(CAI_Node__CAI_Node);
	LogFunAdr("CAI_Node::CAI_Node", CAI_Node__CAI_Node);
});
