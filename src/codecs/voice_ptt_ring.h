//=============================================================================//
//
// Purpose: Wrap-safe circular buffer cursor math for DirectSound voice
//          capture (engine-free so unit tests can exercise it directly).
//
//=============================================================================//
#ifndef CODECS_VOICE_PTT_RING_H
#define CODECS_VOICE_PTT_RING_H

#include "tier0/platform.h"

struct VoicePttReadSpan_t
{
	uint32 m_nStartOffset; // Byte offset inside [0, nBufferBytes)
	uint32 m_nByteCount;   // Even byte count in [0, min(nBufferBytes, nMaxBytes)]
	uint32 m_nNextPos;     // Next modulo read position in [0, nBufferBytes)
	bool m_bSnapped;      // True when m_nLastReadPos was negative and snapped to current pos
};

//-----------------------------------------------------------------------------
// Purpose: snaps a DirectSound read cursor into [0, nBufferBytes)
//-----------------------------------------------------------------------------
inline uint32 VoicePtt_SnapPos(const uint32 nBufferBytes, const uint32 nCurReadPos)
{
	if (nBufferBytes == 0)
		return 0;

	return nCurReadPos % nBufferBytes;
}

//-----------------------------------------------------------------------------
// Purpose: computes a wrap-safe, non-underflowing read span inside a circular
//          16-bit PCM capture buffer.
//
//          Stock VoiceRecord_DSound tracked an unwrapped 32-bit position via
//          an auto-reset wrap event (m_hWrapEvent) and subtracted
//          (dwReadPos + m_WrapOffset) - m_LastReadPos as unsigned 32-bit.
//          When GetCurrentPosition wrapped ahead of the asynchronous wrap
//          event or missed a wrap during a hitch, the subtraction underflowed
//          to ~0xFFFFxxxx and pushed m_LastReadPos ahead of dwCurPos, causing
//          +pushtotalk's drain loop (engine.dll+0x54DF0) to spin ~262,144
//          times on Lock/Unlock until 32-bit wraparound.
//
//          Modulo arithmetic over [0, nBufferBytes) cannot underflow and does
//          not depend on m_hWrapEvent timing.
//-----------------------------------------------------------------------------
inline VoicePttReadSpan_t VoicePtt_ComputeReadSpan(
	const uint32 nBufferBytes,
	const int64 nLastReadPos,
	const uint32 nCurReadPos,
	const uint32 nMaxBytes)
{
	VoicePttReadSpan_t span = {};

	if (nBufferBytes < 2)
		return span;

	const uint32 nCurMod = nCurReadPos % nBufferBytes;

	// Negative m_LastReadPos (set by Voice_RecordStart or ConVar toggle)
	// snaps directly to the live capture cursor so no stale pre-PTT audio is
	// transmitted.
	if (nLastReadPos < 0)
	{
		span.m_nStartOffset = nCurMod;
		span.m_nByteCount = 0;
		span.m_nNextPos = nCurMod;
		span.m_bSnapped = true;
		return span;
	}

	// Normalize positions >= nBufferBytes (for example, if the user toggles
	// voice_always_sample_mic from 0 to 1 while a stock unwrapped cursor is
	// stored).
	const uint32 nLastMod = static_cast<uint32>(
		static_cast<uint64>(nLastReadPos) % static_cast<uint64>(nBufferBytes));

	const uint32 nAvail = (nCurMod >= nLastMod)
		? (nCurMod - nLastMod)
		: (nBufferBytes - nLastMod + nCurMod);

	uint32 nTake = nAvail;
	if (nTake > nMaxBytes)
		nTake = nMaxBytes;
	if (nTake > nBufferBytes)
		nTake = nBufferBytes;

	// 16-bit mono PCM: always lock an even number of bytes.
	nTake &= ~uint32(1);

	span.m_nStartOffset = nLastMod;
	span.m_nByteCount = nTake;
	span.m_nNextPos = (nLastMod + nTake) % nBufferBytes;
	span.m_bSnapped = false;
	return span;
}

#endif // CODECS_VOICE_PTT_RING_H
