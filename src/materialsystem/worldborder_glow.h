//===========================================================================//
//
// Purpose: Contact glow of the world border wall: the wall is drawn brighter
//          where it meets the scene (ground, rocks, buildings), from the
//          scene's depth. A pass of our own over the wall's vertices: the
//          stock wall material cannot read depth.
//
//===========================================================================//
#ifndef WORLDBORDER_GLOW_H
#define WORLDBORDER_GLOW_H

#include "tier0/platform.h"

// The wall's vertex: position 3 floats, color 4 unsigned bytes (red, green,
// blue, alpha), texture coordinate 2 floats.
constexpr uint32 WORLDBORDER_GLOW_VERTEX_STRIDE = 24;

struct WorldBorderGlowFrame_t
{
	float m_ViewProj[16];    // row-major; clip = m_ViewProj * (x, y, z, 1)
	float m_flDepthOffset;   // view depth of a scene pixel = m_flDepthScale / (hardware depth - m_flDepthOffset)
	float m_flDepthScale;
	float m_flWidth;         // view depth behind the wall over which the glow fades out, in world units
	float m_flBrightness;
};

// Queues the glow of this view's wall into the current render context, after
// the wall's own draw. Main thread.
void WorldBorderGlow_Queue(const WorldBorderGlowFrame_t& frame, const void* pVerts, uint32 nVerts);

// The render context's BeginPIXEvent hook hands every event here. True when
// it was a glow marker, which is then drawn on the calling thread: the one
// that issues the D3D11 calls.
bool WorldBorderGlow_ExecuteMarker(unsigned long nColor, const char* pszName);

// Prints the state of the pass and the GPU time measured since the last call,
// and measures the next frames. Main thread.
void WorldBorderGlow_PrintStatus();

#endif // WORLDBORDER_GLOW_H
