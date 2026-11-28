//=============================================================================//
//
// Purpose: Support for building a map's AI node graph once, offline, in a
//          dedicated server:
//            - the header CRC of a written graph is the CRC the server's
//              header check computes for the loaded map, so the graph is
//              current for the stock check;
//            - every build stage is timed and logged with the trace
//              statistics of the vphysics trace index
//              (vphysics/physicscollision_traceindex.cpp);
//            - 'ai_graph_show' draws the loaded graph's links (TFO has no
//              ai_show_connect).
//          docs/re/ai_graph.md, "Graph build".
//
//=============================================================================//
#ifndef GAME_SERVER_AI_GRAPHBUILD_H
#define GAME_SERVER_AI_GRAPHBUILD_H
#include "tier0/platform.h"
#include "game/server/ai_network.h"

// Computes the CRC CAI_NetworkManager::ValidateAinHeader compares with the
// file's (the map CRC from the engine, continued over the text of the
// map's node, hint, traverse and indoor area entities). False when no map
// is loaded.
bool AIGraphBuild_ComputeMapCrc(uint32& nCrc);
// Records AIGraphBuild_ComputeMapCrc when a build starts from the map's
// entities (the existing .ain is suppressed), before anything can change
// the entity text; the writer puts it into the new graph's header instead of
// the header of any .ain on disk.
void AIGraphBuild_CaptureMapCrc();
// The captured CRC; false when this map's graph was not built from its
// entities.
bool AIGraphBuild_GetCapturedMapCrc(uint32& nCrc);

// Logs the time since the previous stage and the trace statistics; called
// by AIN_LogBuildStage.
void AIGraphBuild_OnStage(const char* const pszStage);

// NDebugOverlay::Line(start, end, r, g, b, noDepthTest, duration): drawn for
// the listen server's host (what the script native DebugDrawLine calls).
inline void(*v_NDebugOverlay__Line)(const AIVector_t* pStart, const AIVector_t* pEnd, int r, int g, int b, bool bNoDepthTest, float flDuration);


#endif // GAME_SERVER_AI_GRAPHBUILD_H
