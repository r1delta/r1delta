//===========================================================================//
//
// Purpose: Unit tests for VoicePtt circular-ring cursor arithmetic
//          (src/codecs/voice_ptt_ring.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "codecs/voice_ptt_ring.h"
#include "tier0/platform.h"

void VoicePtt_RunTests()
{
	// SnapPos edge cases.
	::Check(VoicePtt_SnapPos(0, 1234) == 0, "VoicePtt_SnapPos zero buffer");
	::Check(VoicePtt_SnapPos(48000, 0) == 0, "VoicePtt_SnapPos zero pos");
	::Check(VoicePtt_SnapPos(48000, 47999) == 47999, "VoicePtt_SnapPos in range");
	::Check(VoicePtt_SnapPos(48000, 48000) == 0, "VoicePtt_SnapPos exact wrap");
	::Check(VoicePtt_SnapPos(48000, 96124) == 124, "VoicePtt_SnapPos multi-wrap");

	// Degenerate buffer sizes.
	{
		const VoicePttReadSpan_t s0 = VoicePtt_ComputeReadSpan(0, 0, 100, 1024);
		::Check(s0.m_nByteCount == 0 && !s0.m_bSnapped, "VoicePtt zero buffer");

		const VoicePttReadSpan_t s1 = VoicePtt_ComputeReadSpan(1, 0, 0, 1024);
		::Check(s1.m_nByteCount == 0 && !s1.m_bSnapped, "VoicePtt 1-byte buffer");
	}

	// Negative m_nLastReadPos snaps directly to live cursor without copying stale audio.
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, -1, 12346, 16384);
		::Check(s.m_bSnapped, "VoicePtt negative last pos sets snapped");
		::Check(s.m_nByteCount == 0, "VoicePtt negative last pos copies 0 bytes");
		::Check(s.m_nStartOffset == 12346 && s.m_nNextPos == 12346, "VoicePtt negative last pos snaps offset");
	}

	// Normal linear read without wrap.
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 1000, 2920, 16384);
		::Check(!s.m_bSnapped, "VoicePtt linear read not snapped");
		::Check(s.m_nStartOffset == 1000, "VoicePtt linear start");
		::Check(s.m_nByteCount == 1920, "VoicePtt linear byte count");
		::Check(s.m_nNextPos == 2920, "VoicePtt linear next pos");
	}

	// Odd available byte count rounds down to even 16-bit PCM sample boundary.
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 1000, 1005, 16384);
		::Check(s.m_nStartOffset == 1000, "VoicePtt odd avail start");
		::Check(s.m_nByteCount == 4, "VoicePtt odd avail rounds down");
		::Check(s.m_nNextPos == 1004, "VoicePtt odd avail leaves 1 byte for next read");
	}

	// Wrap-around read when GetCurrentPosition wrapped past buffer end (stock underflow case!).
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 47000, 920, 16384);
		::Check(!s.m_bSnapped, "VoicePtt wrap not snapped");
		::Check(s.m_nStartOffset == 47000, "VoicePtt wrap start");
		::Check(s.m_nByteCount == 1920, "VoicePtt wrap byte count (1000 + 920)");
		::Check(s.m_nNextPos == 920, "VoicePtt wrap next pos");
	}

	// Wrap-around read clamped by nMaxBytes (and odd nMaxBytes aligned down).
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 40000, 10000, 4097);
		::Check(s.m_nStartOffset == 40000, "VoicePtt wrap clamp start");
		::Check(s.m_nByteCount == 4096, "VoicePtt wrap clamp even max bytes");
		::Check(s.m_nNextPos == 44096, "VoicePtt wrap clamp next pos");
	}

	// Wrap-around read crossing buffer end while clamped by nMaxBytes.
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 46000, 10000, 4096);
		::Check(s.m_nStartOffset == 46000, "VoicePtt wrap cross start");
		::Check(s.m_nByteCount == 4096, "VoicePtt wrap cross byte count");
		::Check(s.m_nNextPos == 2096, "VoicePtt wrap cross next pos wrapped");
	}

	// Zero available bytes (cursor hasn't moved).
	{
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, 12000, 12000, 16384);
		::Check(!s.m_bSnapped, "VoicePtt zero avail not snapped");
		::Check(s.m_nByteCount == 0, "VoicePtt zero avail copies 0");
		::Check(s.m_nNextPos == 12000, "VoicePtt zero avail preserves cursor");
	}

	// Stock unwrapped cursor >= nBufferBytes (toggling voice_always_sample_mic 0 -> 1).
	{
		const int64 nStockUnwrapped = static_cast<int64>(48000) * 100 + 47500;
		const VoicePttReadSpan_t s = VoicePtt_ComputeReadSpan(48000, nStockUnwrapped, 500, 16384);
		::Check(!s.m_bSnapped, "VoicePtt stock unwrapped normalized");
		::Check(s.m_nStartOffset == 47500, "VoicePtt stock unwrapped start");
		::Check(s.m_nByteCount == 1000, "VoicePtt stock unwrapped span across wrap");
		::Check(s.m_nNextPos == 500, "VoicePtt stock unwrapped next pos");
	}
}
