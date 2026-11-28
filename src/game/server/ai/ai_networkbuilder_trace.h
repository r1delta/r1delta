//=============================================================================//
//
// Purpose: Hull sizes and traces the node graph build uses.
//
//=============================================================================//
#ifndef AI_NETWORKBUILDER_TRACE_H
#define AI_NETWORKBUILDER_TRACE_H
#include "tier0/platform.h"
#include "game/server/ai_node.h"
#include "bspflags.h"

// Size of the buffer a trace result is written to; larger than trace_t.
constexpr size_t AIN_TRACE_RESULT_SIZE = 4096;

// trace_t members.
constexpr ptrdiff_t TRACE_ENDPOS_OFFSET       = 0x10; // Vector
constexpr ptrdiff_t TRACE_FRACTION_OFFSET     = 0x30; // float
constexpr ptrdiff_t TRACE_STARTSOLID_OFFSET   = 0x3B; // bool
constexpr ptrdiff_t TRACE_SURFACEFLAGS_OFFSET = 0x54; // unsigned char, low byte of csurface_t::flags


//-----------------------------------------------------------------------------
// Purpose: a trace result as the server writes it
//-----------------------------------------------------------------------------
struct AINTrace_t
{
	alignas(16) char m_Data[AIN_TRACE_RESULT_SIZE];

	AIVector_t EndPos() const { return *reinterpret_cast<const AIVector_t*>(&m_Data[TRACE_ENDPOS_OFFSET]); }
	float Fraction() const { return *reinterpret_cast<const float*>(&m_Data[TRACE_FRACTION_OFFSET]); }
	bool StartSolid() const { return m_Data[TRACE_STARTSOLID_OFFSET] != 0; }
	unsigned char SurfaceFlags() const { return static_cast<unsigned char>(m_Data[TRACE_SURFACEFLAGS_OFFSET]); }
};

// Bounds of a hull, or null for an invalid hull.
const AIVector_t* AIN_GetHullMins(const int nHull);
const AIVector_t* AIN_GetHullMaxs(const int nHull);

// Sweeps a box through the world with the build's node placement mask
// (enginetrace->TraceRay with a CTraceFilterSimple that ignores nothing).
// False when the engine trace interface is not available.
bool AIN_TraceHull(const AIVector_t& vStart, const AIVector_t& vEnd, const AIVector_t& vMins, const AIVector_t& vMaxs, AINTrace_t& trace);

#endif // AI_NETWORKBUILDER_TRACE_H
