//=============================================================================//
//
// Purpose: AI path node limit (MAX_NODES) of the node graph
//
// CAI_Network::AddNode is replaced: the stock function allocates the node
// pointer array once with 4000 entries (new(0x7D00) at +0x3638B4) and fails
// fatally from the 4001st node on (cmp 0FA0h at +0x3638C5). The replacement
// starts with the same 4000 entries, so maps within the stock limit use the
// same memory, and doubles the array up to AI_MAX_NODES. The edit tools'
// Hammer id table (and, in edit mode, the Worldcraft position table), which
// CNodeEnt::Spawn and the SDK build index by node id, grow with it.
//
// Capacities are read from the server CRT heap (_msize), so arrays allocated
// by the game (the edit tools constructor's 4000 entries, the loader's table
// sized by the file) and by this file are handled alike.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"
#include <algorithm>
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/ai_maxnodes.h"

// Offset of the node count immediate in 'cmp r12d, imm32'.
constexpr ptrdiff_t AI_LOAD_NODECOUNT_IMM_OFFSET = 3;


ON_DLL_LOAD("server_local.dll", VAI_MaxNodes, [](CModule&)
{
	// cmp r12d, 0FA0h; ja corrupt
	g_pAINetworkLoadNodeCountCheck = Module_CheckedRVA(g_ServerDll, 0x364D7B, "41 81 FC A0 0F 00 00 0F 87 FE 16 00 00");
	LogVarAdr("LoadNetworkGraph node count check", g_pAINetworkLoadNodeCountCheck.RCast<void*>());
});

ON_DLL_LOAD_RELIESON("server_local.dll", VAI_MaxNodesPatches, VAI_MaxNodes, [](CModule&)
{
	// LoadNetworkGraph reports a file with more than 4000 nodes as
	// corrupt ('cmp r12d, 0FA0h; ja'); the limit becomes AI_MAX_NODES.
	// Same length, no relocation in the immediate.
	g_pAINetworkLoadNodeCountCheck.Offset(AI_LOAD_NODECOUNT_IMM_OFFSET).Patch({
		static_cast<uint8>(AI_MAX_NODES),
		static_cast<uint8>(AI_MAX_NODES >> 8),
		static_cast<uint8>(AI_MAX_NODES >> 16),
		static_cast<uint8>(AI_MAX_NODES >> 24) });
});

