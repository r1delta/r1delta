//=============================================================================//
//
// Purpose: Big-endian reads of the P2P wire formats, shared by the packet
//          codec and the identity tokens.
//
//=============================================================================//
#ifndef P2P_WIRE_H
#define P2P_WIRE_H

#include "tier0/platform.h"

namespace p2p
{

inline uint16 ReadU16(const uint8* p)
{
	return static_cast<uint16>((p[0] << 8) | p[1]);
}

inline uint32 ReadU32(const uint8* p)
{
	return (static_cast<uint32>(p[0]) << 24) | (static_cast<uint32>(p[1]) << 16) |
		   (static_cast<uint32>(p[2]) << 8) | static_cast<uint32>(p[3]);
}

inline uint64 ReadU64(const uint8* p)
{
	uint64 v = 0;
	for (int i = 0; i < 8; ++i)
		v = (v << 8) | p[i];
	return v;
}

} // namespace p2p

#endif // P2P_WIRE_H
