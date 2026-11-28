//=============================================================================//
//
// Purpose: Native DirectSound microphone recorder and wrap-safe capture.
//
//=============================================================================//
#ifndef CODECS_VOICE_PTT_H
#define CODECS_VOICE_PTT_H

#include "tier0/platform.h"
#include <windows.h>
#include <mmreg.h>
#include <dsound.h>

// Original engine/audio/public/ivoicerecord.h interface. The TFO recorder
// retains all six entries, but GetRecordedData's limit is bytes, not samples.
class IVoiceRecord
{
protected:
	virtual ~IVoiceRecord();

public:
	virtual void Release() = 0;
	virtual bool RecordStart() = 0;
	virtual void RecordStop() = 0;
	virtual void Idle() = 0;
	virtual int GetRecordedData(int16* pOut, int nMaxBytes) = 0;
};

// engine.dll+0x5304F0: six IVoiceRecord entries followed by Init. The native
// constructor at +0x57020 allocates 0x38 bytes and owns capture teardown.
class VoiceRecord_DSound : public IVoiceRecord
{
protected:
	~VoiceRecord_DSound() override;

public:
	void Release() override;
	bool RecordStart() override;
	void RecordStop() override;
	void Idle() override;
	int GetRecordedData(int16* pOut, int nMaxBytes) override;
	virtual bool Init(int nSamplesPerSec);

	VoiceRecord_DSound() = delete;
	VoiceRecord_DSound(const VoiceRecord_DSound&) = delete;
	VoiceRecord_DSound& operator=(const VoiceRecord_DSound&) = delete;

	// Static explicit-receiver replacement, never a virtual dispatch thunk.
	static int GetRecordedData(VoiceRecord_DSound* pRecord, int16* pOut, int nMaxBytes);
	void SnapCaptureCursor();

	HMODULE m_hInstDS;                         // +0x08
	IDirectSoundCapture* m_pCapture;           // +0x10
	IDirectSoundCaptureBuffer* m_pCaptureBuffer; // +0x18
	uint32 m_nCaptureBufferBytes;              // +0x20
	uint32 m_nWrapOffset;                      // +0x24
	HANDLE m_hWrapEvent;                       // +0x28
	int64 m_nLastReadPos;                      // +0x30

private:
	bool QueryCaptureCursor(DWORD& dwOutReadPos);
};
static_assert(offsetof(VoiceRecord_DSound, m_hInstDS) == 0x08);
static_assert(offsetof(VoiceRecord_DSound, m_pCapture) == 0x10);
static_assert(offsetof(VoiceRecord_DSound, m_pCaptureBuffer) == 0x18);
static_assert(offsetof(VoiceRecord_DSound, m_nCaptureBufferBytes) == 0x20);
static_assert(offsetof(VoiceRecord_DSound, m_nWrapOffset) == 0x24);
static_assert(offsetof(VoiceRecord_DSound, m_hWrapEvent) == 0x28);
static_assert(offsetof(VoiceRecord_DSound, m_nLastReadPos) == 0x30);
static_assert(sizeof(VoiceRecord_DSound) == 0x38);

#endif // CODECS_VOICE_PTT_H
