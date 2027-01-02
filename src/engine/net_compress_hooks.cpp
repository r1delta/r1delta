//=============================================================================//
//
// Purpose: Hook engine network compression entry points and stream-id checks
//          so packets use the Zstd stream format with bounded input sizes.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/bounded_lzss.h"
#include "security/datagram_policy.h"
#include "tier1/net_compress.h"
#include "tier1/lzss.h"

namespace
{
// The native stream readers check for the old LZSS id before taking the
// compressed branch. Compression now emits the Zstd id everywhere and there
// is no mixed-version support to keep, so each id check matches Zstd.
void NetCompress_ApplyEnginePatches()
{
	// NET_ReceiveDatagram (engine.dll+0x200430): 'cmp [rsi], LZSS_ID'.
	Module_CheckedRVA(g_EngineDll, 0x20068E, "4C 5A 53 53").Patch({ 0x5A, 0x53, 0x54, 0x44 });
	// Compressed-buffer reader (engine.dll+0x62320): 'cmp [r14], LZSS_ID'.
	Module_CheckedRVA(g_EngineDll, 0x62652, "4C 5A 53 53").Patch({ 0x5A, 0x53, 0x54, 0x44 });
	// Buffered-message reader (engine.dll+0x1AE130): 'cmp [rdx], LZSS_ID'.
	Module_CheckedRVA(g_EngineDll, 0x1AE184, "4C 5A 53 53").Patch({ 0x5A, 0x53, 0x54, 0x44 });
}
} // namespace

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", NetCompressApplyEnginePatches, [](CModule&)
{
	NetCompress_ApplyEnginePatches();
});

// Engine's raw LZSS compressor (engine.dll+0x287550), called by both
// NET_BufferToBufferCompress and the packet builder's compression branch.
DECLARE_HOOK(NetCompressLzssCompress, "engine.dll + 0x287550 : 4C 89 4C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 30 48 8D 6C 24 20 48 89 5D 50 48 8B DA",
	[](auto& /*hook*/, void* /*pContext*/, const uint8* pSource, size_t nSourceLen, uint8* pDest, size_t* pDestLen) -> void*
{
	if (!pDestLen)
		return nullptr;

	const size_t nCapacity = *pDestLen;
	size_t nOutLen = 0;
	if (!NetCompress_EncodeZstd(pSource, nSourceLen, pDest, nCapacity, &nOutLen))
		return nullptr;

	*pDestLen = nOutLen;
	return pDest;
});

// Buffered-message reader (engine.dll+0x1AE130): propagates the exact
// compressed buffer length *(size_t*)(a2 + 16) for **(void**)(a2 + 32) so
// NetCompressLzssDecodeUnbounded (0x287920) never passes SIZE_MAX to Zstd.
DECLARE_HOOK(NetCompressBufferedMessageReader,
	"engine.dll + 0x1AE130 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B 5A 18 33 FF 48 8B F2",
	[](auto& hook, void* pThis, void* pBufferObj) -> int64
{
	if (pBufferObj)
	{
		const uint8* const pBytes = static_cast<const uint8*>(pBufferObj);
		const size_t nBufferSize = *reinterpret_cast<const size_t*>(pBytes + 16);
		const void* const* const ppSource = *reinterpret_cast<const void* const* const*>(pBytes + 32);
		const void* const pInput = ppSource ? *ppSource : nullptr;
		if (pInput && nBufferSize > 0)
		{
			CSecLzssInputScope scope(pInput, nBufferSize);
			return hook.Original(pThis, pBufferObj);
		}
	}

	return hook.Original(pThis, pBufferObj);
});

// Engine's alternate LZSS decoder (engine.dll+0x287920), used by the buffered
// message reader (sub_1801AE130). Uses the bounded input scope from above.
DECLARE_HOOK(NetCompressLzssDecodeUnbounded, "engine.dll + 0x287920 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 33 ED 8B FD 8B DD 44 8B DD 48 85 D2",
	[](auto& hook, void* pContext, const uint8* pInput, uint8* pOutput) -> uint32
{
	const size_t nInputSize = CSecLzssInputScope::CurrentSizeFor(pInput);
	if (pInput && pOutput && NetCompress_IsZstdStream(pInput, nInputSize))
	{
		uint32 nDeclared = 0;
		memcpy(&nDeclared, pInput + sizeof(uint32), sizeof(nDeclared));
		if (nDeclared == 0 || nDeclared > NET_MAX_DECOMPRESSED_SIZE)
			return 0;
		return NetCompress_DecodeZstd(pInput, nInputSize, pOutput, nDeclared);
	}

	return hook.Original(pContext, pInput, pOutput);
});
