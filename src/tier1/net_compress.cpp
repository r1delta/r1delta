//=============================================================================//
//
// Purpose: Network packet compression: Zstd streams in place of LZSS.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/net_compress.h"
#include "tier1/lzss.h"
#include "zstd/zstd.h"
#include <memory>

namespace
{
// Fastest Zstd level: game packets are time-sensitive and the frame is small.
constexpr int NET_ZSTD_COMPRESSION_LEVEL = 1;
} // namespace

bool NetCompress_IsZstdStream(const uint8* const pInput, const size_t nInputSize)
{
	if (!pInput)
		return false;

	if (nInputSize != SIZE_MAX && nInputSize < NET_ZSTD_PREFIX_SIZE)
		return false;

	uint32 nId = 0;
	memcpy(&nId, pInput, sizeof(nId));
	return nId == NET_COMPRESS_ZSTD_ID;
}

uint32 NetCompress_DecodeZstd(const uint8* const pInput, const size_t nInputSize, uint8* const pOutput, const uint32 nOutputCap)
{
	if (!pInput || !pOutput || nOutputCap == 0)
		return 0;

	if (nInputSize != SIZE_MAX && nInputSize < NET_ZSTD_PREFIX_SIZE)
		return 0;

	uint32 nId = 0;
	uint32 nActualSize = 0;
	uint32 nCompressedSize = 0;
	memcpy(&nId, pInput, sizeof(nId));
	memcpy(&nActualSize, pInput + sizeof(nId), sizeof(nActualSize));
	memcpy(&nCompressedSize, pInput + NET_COMPRESS_HEADER_SIZE, sizeof(nCompressedSize));

	if (nId != NET_COMPRESS_ZSTD_ID)
		return 0;

	if (nActualSize == 0 || nActualSize > nOutputCap)
		return 0;

	if (nCompressedSize == 0)
		return 0;

	// A compressed stream is only written when it is smaller than its input,
	// which also bounds reads in a packet buffer when the caller did not pass
	// an input length.
	const size_t nTotalSize = NET_ZSTD_PREFIX_SIZE + static_cast<size_t>(nCompressedSize);
	if (nTotalSize > static_cast<size_t>(nActualSize))
		return 0;

	if (nInputSize != SIZE_MAX && nTotalSize > nInputSize)
		return 0;

	static thread_local std::unique_ptr<ZSTD_DCtx, size_t(*)(ZSTD_DCtx*)> t_pDecoder(ZSTD_createDCtx(), ZSTD_freeDCtx);
	if (!t_pDecoder)
		return 0;

	const size_t nResult = ZSTD_decompressDCtx(t_pDecoder.get(), pOutput, nActualSize,
		pInput + NET_ZSTD_PREFIX_SIZE, nCompressedSize);

	if (ZSTD_isError(nResult) || nResult != nActualSize)
		return 0;

	return nActualSize;
}

bool NetCompress_EncodeZstd(const uint8* const pSource, const size_t nSourceLen, uint8* const pDest, const size_t nDestCap, size_t* const pOutLen)
{
	if (!pSource || !pDest || !pOutLen || nSourceLen == 0 || nSourceLen > UINT32_MAX)
		return false;

	if (nDestCap <= NET_ZSTD_PREFIX_SIZE)
		return false;

	static thread_local std::unique_ptr<ZSTD_CCtx, size_t(*)(ZSTD_CCtx*)> t_pEncoder(ZSTD_createCCtx(), ZSTD_freeCCtx);
	if (!t_pEncoder)
		return false;

	const size_t nMaxFrame = nDestCap - NET_ZSTD_PREFIX_SIZE;
	const size_t nFrameSize = ZSTD_compressCCtx(t_pEncoder.get(), pDest + NET_ZSTD_PREFIX_SIZE, nMaxFrame,
		pSource, nSourceLen, NET_ZSTD_COMPRESSION_LEVEL);

	if (ZSTD_isError(nFrameSize) || nFrameSize == 0)
		return false;

	const size_t nTotalSize = NET_ZSTD_PREFIX_SIZE + nFrameSize;

	// Keep the engine's contract: only report success when the compressed
	// stream is smaller than the input; otherwise callers send it uncompressed.
	if (nTotalSize >= nSourceLen)
		return false;

	uint32 nId = NET_COMPRESS_ZSTD_ID;
	uint32 nActualSize = static_cast<uint32>(nSourceLen);
	uint32 nCompressedSize = static_cast<uint32>(nFrameSize);
	memcpy(pDest, &nId, sizeof(nId));
	memcpy(pDest + sizeof(nId), &nActualSize, sizeof(nActualSize));
	memcpy(pDest + NET_COMPRESS_HEADER_SIZE, &nCompressedSize, sizeof(nCompressedSize));

	*pOutLen = nTotalSize;
	return true;
}
