//=============================================================================//
//
// Purpose: Wrap-safe native DirectSound microphone sampling.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "codecs/ivoicecodec.h"
#include "codecs/voice_opus.h"
#include "codecs/voice_ptt.h"
#include "codecs/voice_ptt_ring.h"
#include "engine/audio/valve_voice/voice.h"
#include <cstring>

static int (*VoiceRecord_DSound__GetRecordedData)(VoiceRecord_DSound*, int16*, int);

//-----------------------------------------------------------------------------
// Purpose: Query the live read cursor without relying on asynchronous wrap
//          notifications. Clear the auto-reset event if it is signaled.
//-----------------------------------------------------------------------------
bool VoiceRecord_DSound::QueryCaptureCursor(DWORD& dwOutReadPos)
{
	if (!m_pCaptureBuffer || m_nCaptureBufferBytes < 2)
		return false;

	DWORD dwStatus = 0;
	if (FAILED(m_pCaptureBuffer->GetStatus(&dwStatus)) || (dwStatus & DSCBSTATUS_CAPTURING) == 0)
		return false;

	if (m_hWrapEvent)
		WaitForSingleObject(m_hWrapEvent, 0);

	DWORD dwCapturePos = 0;
	DWORD dwReadPos = 0;
	if (FAILED(m_pCaptureBuffer->GetCurrentPosition(&dwCapturePos, &dwReadPos)))
		return false;

	dwOutReadPos = dwReadPos;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: Discard old microphone audio in O(1), without Lock/Unlock calls.
//-----------------------------------------------------------------------------
void VoiceRecord_DSound::SnapCaptureCursor()
{
	DWORD dwReadPos = 0;
	if (QueryCaptureCursor(dwReadPos))
		m_nLastReadPos = static_cast<int64>(VoicePtt_SnapPos(m_nCaptureBufferBytes, dwReadPos));
}

//-----------------------------------------------------------------------------
// Purpose: Read bounded 16-bit mono PCM using modulo ring arithmetic, avoiding
//          the native wrap-event race and unsigned read-position underflow.
//-----------------------------------------------------------------------------
int VoiceRecord_DSound::GetRecordedData(VoiceRecord_DSound* const pRecord, int16* const pOut, const int nMaxBytes)
{
	if (!Voice_AlwaysSampleMic())
		return VoiceRecord_DSound__GetRecordedData(pRecord, pOut, nMaxBytes);

	if (!pRecord || !pOut || nMaxBytes < VOICE_BYTES_PER_SAMPLE)
		return 0;

	DWORD dwReadPos = 0;
	if (!pRecord->QueryCaptureCursor(dwReadPos))
		return 0;

	const VoicePttReadSpan_t span = VoicePtt_ComputeReadSpan(
		pRecord->m_nCaptureBufferBytes,
		pRecord->m_nLastReadPos,
		dwReadPos,
		static_cast<uint32>(nMaxBytes));

	if (span.m_bSnapped || span.m_nByteCount == 0)
	{
		pRecord->m_nLastReadPos = static_cast<int64>(span.m_nNextPos);
		return 0;
	}

	IDirectSoundCaptureBuffer* const pBuffer = pRecord->m_pCaptureBuffer;
	void* pData1 = nullptr;
	void* pData2 = nullptr;
	DWORD dwLen1 = 0;
	DWORD dwLen2 = 0;
	if (FAILED(pBuffer->Lock(span.m_nStartOffset, span.m_nByteCount,
		&pData1, &dwLen1, &pData2, &dwLen2, 0)))
	{
		return 0;
	}

	const uint64 nLockedBytes = static_cast<uint64>(dwLen1) + static_cast<uint64>(dwLen2);
	int nSamplesCopied = 0;
	if (nLockedBytes == span.m_nByteCount)
	{
		if (pData1 && dwLen1 > 0)
			memcpy(pOut, pData1, dwLen1);
		if (pData2 && dwLen2 > 0)
			memcpy(reinterpret_cast<uint8*>(pOut) + dwLen1, pData2, dwLen2);

		pRecord->m_nLastReadPos = static_cast<int64>(span.m_nNextPos);
		nSamplesCopied = static_cast<int>(nLockedBytes / VOICE_BYTES_PER_SAMPLE);
	}

	pBuffer->Unlock(pData1, dwLen1, pData2, dwLen2);
	return nSamplesCopied;
}

DECLARE_HOOK(VoiceRecord_DSound_GetRecordedData,
	"engine.dll + 0x56E60 : 40 53 57 41 57 48 83 EC 70 48 8B F9 41 8B D8 48 8B 49 18 4C 8B FA",
	&VoiceRecord_DSound__GetRecordedData,
	static_cast<decltype(VoiceRecord_DSound__GetRecordedData)>(&VoiceRecord_DSound::GetRecordedData),
	[] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("engine.dll", VVoiceCaptureBuffer, [](CModule& module)
{
	// The native 22,000-byte buffer lasts only 0.458 seconds at 24 kHz.
	// Retain its original one-second duration; caps and notification positions
	// are obtained dynamically by the recorder's existing initialization.
	constexpr uint32 nCaptureBufferBytes = VOICE_OPUS_SAMPLE_RATE * VOICE_BYTES_PER_SAMPLE;
	Module_CheckedRVA(module, 0x56CD1, "C7 44 24 50 F0 55 00 00").Offset(4).Patch({
		static_cast<uint8>(nCaptureBufferBytes),
		static_cast<uint8>(nCaptureBufferBytes >> 8),
		static_cast<uint8>(nCaptureBufferBytes >> 16),
		static_cast<uint8>(nCaptureBufferBytes >> 24),
	});
});
