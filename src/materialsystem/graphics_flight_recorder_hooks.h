#ifndef GRAPHICS_FLIGHT_RECORDER_HOOKS_H
#define GRAPHICS_FLIGHT_RECORDER_HOOKS_H

#include "tier0/platform.h"
#include "materialsystem/graphics_flight_recorder.h"

// Shared passive correlation for hooks at the native CTexture/DX11 owners.
struct GfrUploadContext_t
{
	uintp m_nTexture;
	uintp m_nDescriptorArray;
	uint64 m_nFormatAndDepth;
	uint64 m_nCountAndFlags;
};

inline thread_local const GfrUploadContext_t* s_pUploadContext = nullptr;

inline uint64 Gfr_Pack32(const uint32 nLow, const uint32 nHigh)
{
	return nLow | (static_cast<uint64>(nHigh) << 32);
}

inline uintp Gfr_CallerRva(void* const pAddress)
{
	const uintp nBase = static_cast<uintp>(g_MaterialSystemDll.GetModuleBase());
	const uintp nCaller = reinterpret_cast<uintp>(pAddress);
	return nCaller >= nBase && nCaller - nBase < g_MaterialSystemDll.GetModuleSize() ? nCaller - nBase : 0;
}

inline void Gfr_RecordUploadBegin(const GfrUploadContext_t& context, const uintp nKey = 0, const uint64 nGeneration = 0)
{
	// nKey == 0 is the execution boundary; a nonzero key is a creation inside
	// that execution, linking the upload arguments to a generation.
	GraphicsFlightRecorder_Record(GfrEventKind_t::TextureUploadBegin, nKey, nGeneration,
		context.m_nTexture, context.m_nDescriptorArray, context.m_nFormatAndDepth, context.m_nCountAndFlags);
}

uintp Gfr_TextureKey(const int16 nHandle);
uint64 Gfr_BeginCreation(int64* const pRecord, const GfrResourceDescription_t& description, void* const pCaller);
void Gfr_EndCreation(int64* const pRecord, const uint64 nGeneration, GfrResourceDescription_t& description, const int64 nResult);

// Texture record pool: 'g_ppTextureBuckets[(h-1)>>7]' points at a bucket of a
// 16-byte allocation bitmap and 128 records of 72 bytes; 'g_pnTextureBucketCount'
// buckets exist (at most 256, grown in groups of 32).
inline const uintp* g_ppTextureBuckets;
inline const uint32* g_pnTextureBucketCount;


#endif // GRAPHICS_FLIGHT_RECORDER_HOOKS_H
