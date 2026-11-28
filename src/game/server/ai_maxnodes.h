//=============================================================================//
//
// Purpose: AI path node limit (MAX_NODES) of the node graph for converted
//          maps with more than the stock 4000 nodes
//
// The node pointer array (stock: 4000 entries, allocated by AddNode) and
// the edit tools' per node tables (Hammer id, Worldcraft position; stock:
// 4000 entries from the edit tools constructor) grow with the node count up
// to AI_MAX_NODES; the .ain loader accepts files up to AI_MAX_NODES nodes.
// Every other per node structure of the server is sized from the node count.
// See docs/re/r2maps.md, "AI path node limit".
//
//=============================================================================//
#ifndef GAME_SERVER_AI_MAXNODES_H
#define GAME_SERVER_AI_MAXNODES_H
#include "tier0/platform.h"
#include "game/server/ai_network.h"

// Largest node count. Node ids are signed 16 bit in CAI_NodeLink and in the
// .ain links and cluster member lists (the loader and the link walkers sign
// extend them), so ids stop at 32766.
constexpr int AI_MAX_NODES = 32767;


// 'cmp r12d, 0FA0h' of CAI_NetworkManager::LoadNetworkGraph: a file with more
// nodes is reported corrupt.
inline CMemory g_pAINetworkLoadNodeCountCheck;


#endif // GAME_SERVER_AI_MAXNODES_H
