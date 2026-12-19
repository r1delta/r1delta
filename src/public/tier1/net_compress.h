//=============================================================================//
//
// Purpose: Network packet compression: Zstd streams with the engine's LZSS
//          stream header shape, and bounded decoding for runtime and guards.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"

// Compressed stream header (the engine's lzss_header_t shape): 4-byte stream
// id then the little-endian uncompressed size. Zstd streams add a 4-byte
// compressed frame size before the standard Zstd frame:
//   [id:4][uncompressed size:4][compressed frame size:4][zstd frame]
// The engine's stock LZSS id is still decoded by the runtime for old streams.
constexpr size_t NET_COMPRESS_HEADER_SIZE = 8;
constexpr size_t NET_ZSTD_SIZE_FIELD_SIZE = sizeof(uint32);
constexpr size_t NET_ZSTD_PREFIX_SIZE = NET_COMPRESS_HEADER_SIZE + NET_ZSTD_SIZE_FIELD_SIZE;

// Memory bytes 'Z','S','T','D' (big-endian big-word spelling like LZSS_ID).
constexpr uint32 NET_COMPRESS_ZSTD_ID = 0x4454535A;

// Zstd streams are only used when they are smaller than the uncompressed input,
// matching the engine's rule for LZSS packets.
bool NetCompress_IsZstdStream(const uint8* pInput, size_t nInputSize);

// Decodes a Zstd stream (header included). Returns the decoded size, or 0 when
// the stream is malformed, larger than nOutputCap, or not declared correctly.
// nInputSize may be SIZE_MAX when the caller does not know the input length;
// the stream's own compressed-size field is still bounded by the declared
// uncompressed size and the output capacity.
uint32 NetCompress_DecodeZstd(const uint8* pInput, size_t nInputSize, uint8* pOutput, uint32 nOutputCap);

// Encodes pSource into the Zstd wire format in pDest. On success sets
// *pOutLen and returns true; returns false (leaving *pOutLen untouched) when
// the result would not be smaller than the input or does not fit pDestCap.
bool NetCompress_EncodeZstd(const uint8* pSource, size_t nSourceLen, uint8* pDest, size_t nDestCap, size_t* pOutLen);
