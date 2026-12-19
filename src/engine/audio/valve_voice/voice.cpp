//=============================================================================//
//
// Purpose: Native decoded voice playback with sender-to-channel mapping.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/audio/valve_voice/voice.h"
#include "tier0/threadtools.h"
#include "tier1/convar.h"
#include "public/cdll_int.h"
#include <xaudio2.h>
#include <algorithm>
#include <cmath>
#include "core/init.h"
#include "codecs/ivoicecodec.h"
#include "codecs/voice_opus.h"
#include "codecs/voice_ptt.h"

// The native XAudio2 source voice has the pre-2.8 GetState signature, without
// Flags. Its complete ten-entry tail follows the unchanged IXAudio2Voice base;
// do not call it through the newer SDK's IXAudio2SourceVoice declaration.
namespace XAudio2Legacy
{
class IXAudio2SourceVoice : public ::IXAudio2Voice
{
public:
	virtual HRESULT STDMETHODCALLTYPE Start(UINT32 Flags, UINT32 OperationSet) = 0;
	virtual HRESULT STDMETHODCALLTYPE Stop(UINT32 Flags, UINT32 OperationSet) = 0;
	virtual HRESULT STDMETHODCALLTYPE SubmitSourceBuffer(const XAUDIO2_BUFFER* pBuffer, const XAUDIO2_BUFFER_WMA* pBufferWMA) = 0;
	virtual HRESULT STDMETHODCALLTYPE FlushSourceBuffers() = 0;
	virtual HRESULT STDMETHODCALLTYPE Discontinuity() = 0;
	virtual HRESULT STDMETHODCALLTYPE ExitLoop(UINT32 OperationSet) = 0;
	virtual void STDMETHODCALLTYPE GetState(XAUDIO2_VOICE_STATE* pVoiceState) = 0;
	virtual HRESULT STDMETHODCALLTYPE SetFrequencyRatio(float Ratio, UINT32 OperationSet) = 0;
	virtual void STDMETHODCALLTYPE GetFrequencyRatio(float* pRatio) = 0;
	virtual HRESULT STDMETHODCALLTYPE SetSourceSampleRate(UINT32 NewSourceSampleRate) = 0;

	IXAudio2SourceVoice() = delete;
	IXAudio2SourceVoice(const IXAudio2SourceVoice&) = delete;
	IXAudio2SourceVoice& operator=(const IXAudio2SourceVoice&) = delete;

protected:
	~IXAudio2SourceVoice() = default;
};
}

static CMemory g_pVoiceWaveFormat;
static CMemory g_pS_InitVoiceRate;
static CMemory g_pS_InitVoiceByteRate;
static CMemory g_pSoundRestartVoiceRate;
static CMemory g_pSoundRestartVoiceByteRate;
static CMemory g_pVoice_InitFallbackRate;
static CMemory g_pVoice_DeinitFallbackRate;
static CMemory g_pVoice_SendFallbackRate;
static CMemory g_pVoice_EntryPcmRingBytes;

// Native output storage is 19 channel records of 0xC8 bytes with one source
// voice each. The native PCM rings are 0x4000 samples (0.68 s at 24 kHz) and
// are reset to offset 0 mid-wrap, so queued XAudio2 buffers still pointing at
// the ring start get overwritten; size our own rings to cover a full queue of
// the largest decoded packet (the native 0x2000-byte PCM buffer).
static constexpr int VOICE_CHANNELS = 19;
static constexpr int VOICE_MAX_BUFFER_SAMPLES = 0x1000;
static constexpr int VOICE_RING_SAMPLES = (XAUDIO2_MAX_QUEUED_BUFFERS + 1) * VOICE_MAX_BUFFER_SAMPLES;

enum class SoundPlaybackState : int
{
	Free = 0,
	WaitingForObstruction = 1,
	Playing = 2,
	FadingOut = 3,
	Draining = 4,
};

enum class SoundPlaybackStopReason : int
{
	None = 0,
	LayerLimit = 1,
	ChannelLimit = 2,
};

struct SoundPlaybackChannel_t
{
	SoundPlaybackState m_State;
	int m_nSampleOffset;
	int m_nStreamChunk;
	int m_nSubmittedBuffers;
	int m_nCompletedBuffers;
	int m_nReleasedBuffers;
	double m_flStartTime;
	double m_flEndTime;
	const void* m_pWaveData; // Native wave/cache object.
	int m_nAliasIndex;
	int m_nLayerIndex;
	unsigned int m_nSourceEntity;
	bool m_bFollowEntity;
	float m_flBaseVolume;
	float m_flPlaybackRate;
	float m_flFadeStartVolume;
	float m_flFadeTargetVolume;
	double m_flFadeStartTime;
	double m_flFadeEndTime;
	float m_InitialOrigin[3];
	float m_CurrentOrigin[3];
	float m_Velocity[3];
	float m_flOutputVolume;
	float m_flDistanceAttenuation;
	float m_flListenerDistance;
	bool m_bObstructionEnabled;
	bool m_bObstructed;
	double m_flObstructionTransitionTime;
	double m_flLastObstructionTraceTime;
	bool m_bObstructionTracePending;
	SoundPlaybackStopReason m_StopReason;
	bool m_bStarved;
	double m_flStarvationStartTime;
	XAudio2Legacy::IXAudio2SourceVoice* m_pSourceVoice;
};
static_assert(offsetof(SoundPlaybackChannel_t, m_flStartTime) == 0x18);
static_assert(offsetof(SoundPlaybackChannel_t, m_pWaveData) == 0x28);
static_assert(offsetof(SoundPlaybackChannel_t, m_bFollowEntity) == 0x3C);
static_assert(offsetof(SoundPlaybackChannel_t, m_flFadeStartTime) == 0x50);
static_assert(offsetof(SoundPlaybackChannel_t, m_InitialOrigin) == 0x60);
static_assert(offsetof(SoundPlaybackChannel_t, m_CurrentOrigin) == 0x6C);
static_assert(offsetof(SoundPlaybackChannel_t, m_Velocity) == 0x78);
static_assert(offsetof(SoundPlaybackChannel_t, m_bObstructionEnabled) == 0x90);
static_assert(offsetof(SoundPlaybackChannel_t, m_flObstructionTransitionTime) == 0x98);
static_assert(offsetof(SoundPlaybackChannel_t, m_bObstructionTracePending) == 0xA8);
static_assert(offsetof(SoundPlaybackChannel_t, m_StopReason) == 0xAC);
static_assert(offsetof(SoundPlaybackChannel_t, m_flStarvationStartTime) == 0xB8);
static_assert(offsetof(SoundPlaybackChannel_t, m_pSourceVoice) == 0xC0);
static_assert(sizeof(SoundPlaybackChannel_t) == 0xC8);

static CThreadMutex* g_pVoicePlaybackMutex;
static void** g_ppVoiceXAudio2;
static ConVar** g_ppVoiceEnableCVar;
static ConVar** g_ppVoiceVolumeCVar;
static ConVar** g_ppSoundMinDbCVar;
static IBaseClientDLL** g_ppVoiceClientDLL;
static const float* g_pflVoiceDbScale;
static SoundPlaybackChannel_t* g_pVoiceChannels;
static VoiceRecord_DSound** g_ppVoiceRecord;
static ConVar** g_ppVoiceVoxCVar;
static bool* g_pbVoicePushToTalk;
static bool* g_pbVoiceRecording;


// Native voice code intentionally reads these declarations' own CVValue_t,
// not m_pParent. Typed fields preserve those direct-value semantics.
static int Voice_ConVarInt(ConVar** const ppCVar)
{
	return (*ppCVar)->m_Value.m_nValue;
}

static float Voice_ConVarFloat(ConVar** const ppCVar)
{
	return (*ppCVar)->m_Value.m_fValue;
}

static void Voice_AlwaysSampleChanged(IConVar*, const char*, float, ChangeUserData_t)
{
	// The native path uses an unwrapped position, the repaired path a modulo
	// position. Re-sync on either transition without transmitting stale audio.
	if (g_ppVoiceRecord && *g_ppVoiceRecord)
		(*g_ppVoiceRecord)->m_nLastReadPos = -1;
}

static ConVar voice_always_sample_mic(
	"voice_always_sample_mic",
	"1",
	FCVAR_ARCHIVE,
	"Keep the microphone capture ring continuously drained and wrap-safe to prevent push-to-talk freezes (0 = stock behavior).",
	true, 0.0f, true, 1.0f,
	&Voice_AlwaysSampleChanged);

bool Voice_AlwaysSampleMic()
{
	return voice_always_sample_mic.GetBool();
}

// [INFERENCE] Voice_FlushMicBuffer names the sole +pushtotalk drain helper.
// The native loop can spin 262,144 times when the capture cursor wraps before
// its asynchronous notification arrives; snap instead of locking old audio.
DECLARE_HOOK(Voice_FlushMicBuffer,
	"engine.dll + 0x54DF0 : 40 53 48 81 EC 80 00 00 00 48 8B 1D ?? ?? ?? ?? 48 85 DB 0F 84 85 01 00 00",
	[](auto& hook) -> void
{
	if (!Voice_AlwaysSampleMic())
	{
		hook.Original();
		return;
	}

	if (*g_ppVoiceRecord)
		(*g_ppVoiceRecord)->SnapCaptureCursor();
}, [] { return !IsDedicated(); });

DECLARE_HOOK(Voice_Idle,
	"engine.dll + 0x549A0 : 48 83 EC 38 48 8B 05 ?? ?? ?? ?? 83 78 64 00 75 0C",
	[](auto& hook, const float flFrameTime) -> bool
{
	// Native idle owns initialization/deinitialization, including voice_enable
	// changes. Never retain a recorder across it or bypass capture shutdown.
	const bool bResult = hook.Original(flFrameTime);
	if (!Voice_AlwaysSampleMic() || Voice_ConVarInt(g_ppVoiceEnableCVar) == 0 || !*g_ppVoiceRecord)
		return bResult;

	const bool bRecording = *g_pbVoiceRecording;
	const bool bVox = Voice_ConVarInt(g_ppVoiceVoxCVar) != 0;
	const bool bPttHeld = *g_pbVoicePushToTalk;
	if (!bRecording && (!bVox || !bPttHeld))
		(*g_ppVoiceRecord)->SnapCaptureCursor();

	return bResult;
}, [] { return !IsDedicated(); });

// Sender ownership and LRU clock are shared by every decoded playback call,
// protected by the same native mutex that guards channel records and PCM rings.
static int s_nChannelSender[VOICE_CHANNELS] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
static uint64 s_nChannelLastUse[VOICE_CHANNELS];
static uint64 s_nChannelClock;
static int s_nChannelWriteCursor[VOICE_CHANNELS];
static int16 s_PcmRings[VOICE_CHANNELS][VOICE_RING_SAMPLES];
static XAudio2Legacy::IXAudio2SourceVoice* s_pChannelSourceVoice[VOICE_CHANNELS];

static int Voice_ChannelForSender(const int nSender, bool& bReassigned)
{
	int nFree = -1;
	int nOldest = 0;
	for (int i = 0; i < VOICE_CHANNELS; i++)
	{
		if (s_nChannelSender[i] == nSender)
		{
			s_nChannelLastUse[i] = ++s_nChannelClock;
			bReassigned = false;
			return i;
		}
		if (s_nChannelSender[i] < 0 && nFree < 0)
			nFree = i;
		if (s_nChannelLastUse[i] < s_nChannelLastUse[nOldest])
			nOldest = i;
	}

	const int nChannel = (nFree >= 0) ? nFree : nOldest;
	bReassigned = s_nChannelSender[nChannel] >= 0 && s_nChannelSender[nChannel] != nSender;
	s_nChannelSender[nChannel] = nSender;
	s_nChannelLastUse[nChannel] = ++s_nChannelClock;
	return nChannel;
}


DECLARE_HOOK(Voice_AddIncomingData, "engine.dll + 0x50A30 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 70 48 C7 40 88",
	[](auto&, const int16* const pSamples, const int nSamples, const int nSender) -> void
{
	CThreadMutex::Lock(g_pVoicePlaybackMutex);
	if (*g_ppVoiceXAudio2 && Voice_ConVarInt(g_ppVoiceEnableCVar) != 0 && pSamples && nSamples > 0 &&
		nSamples <= VOICE_MAX_BUFFER_SAMPLES && (nSender < 0 || !(*g_ppVoiceClientDLL)->IsPlayerVoiceMuted(nSender)))
	{
		bool bReassigned = false;
		const int nChannel = Voice_ChannelForSender(nSender, bReassigned);
		XAudio2Legacy::IXAudio2SourceVoice* const pSourceVoice = g_pVoiceChannels[nChannel].m_pSourceVoice;
		if (pSourceVoice)
		{
			// A new device/voice or a reassigned speaker must not inherit queued
			// audio from the previous owner of this channel.
			const bool bNewVoice = s_pChannelSourceVoice[nChannel] != pSourceVoice;
			s_pChannelSourceVoice[nChannel] = pSourceVoice;

			XAUDIO2_VOICE_STATE state = {};
			pSourceVoice->GetState(&state);
			if (bNewVoice || bReassigned || state.BuffersQueued >= XAUDIO2_MAX_QUEUED_BUFFERS)
			{
				// Native flushes all queued voice at 64 buffers and drops the new
				// packet; flush the stale backlog and still play the new audio.
				if (state.BuffersQueued > 0)
					pSourceVoice->FlushSourceBuffers();
				s_nChannelWriteCursor[nChannel] = 0;
			}

			int nCursor = s_nChannelWriteCursor[nChannel];
			if (nCursor + nSamples > VOICE_RING_SAMPLES)
				nCursor = 0;

			int16* const pRing = &s_PcmRings[nChannel][0] + nCursor;
			const int nBytes = nSamples * int(sizeof(int16));
			memmove(pRing, pSamples, static_cast<size_t>(nBytes));
			s_nChannelWriteCursor[nChannel] = nCursor + nSamples;

			XAUDIO2_BUFFER buffer = {};
			buffer.AudioBytes = static_cast<uint32>(nBytes);
			buffer.pAudioData = reinterpret_cast<const uint8*>(pRing);

			// sound_volume_voice clamped to [0,1], mapped through sound_min_db.
			float flVolume = Voice_ConVarFloat(g_ppVoiceVolumeCVar);
			if (flVolume < 0.0f)
				flVolume = 0.0f;
			else
			{
				flVolume = std::min(flVolume, 1.0f);
				if (flVolume <= 0.0f)
					flVolume = 0.0f;
				else if (flVolume < 1.0f)
					flVolume = powf(10.0f, Voice_ConVarFloat(g_ppSoundMinDbCVar) * *g_pflVoiceDbScale * (flVolume - 1.0f));
			}

			pSourceVoice->SetVolume(flVolume, 0);
			pSourceVoice->SubmitSourceBuffer(&buffer, nullptr);
		}
	}
	CThreadMutex::Unlock(g_pVoicePlaybackMutex);
});

// Both-side registration intentionally retained: dedicated mode binds/checks
// the same native data and hook even though it does not play decoded audio.
ON_DLL_LOAD("engine.dll", VVoicePlaybackBindings, [](CModule&)
{
	g_pVoicePlaybackMutex = g_EngineDll.Offset(0x232F5F0).RCast<CThreadMutex*>();
	g_ppVoiceXAudio2 = g_EngineDll.Offset(0x1ED4A70).RCast<void**>();
	g_ppVoiceEnableCVar = g_EngineDll.Offset(0x6C01E0).RCast<ConVar**>();
	g_ppVoiceVolumeCVar = g_EngineDll.Offset(0x6BF090).RCast<ConVar**>();
	g_ppSoundMinDbCVar = g_EngineDll.Offset(0x6BDB70).RCast<ConVar**>();
	g_ppVoiceClientDLL = g_EngineDll.Offset(0x1ED9178).RCast<IBaseClientDLL**>();
	g_pflVoiceDbScale = g_EngineDll.Offset(0x5A7564).RCast<const float*>();
	g_pVoiceChannels = g_EngineDll.Offset(0x232F620).RCast<SoundPlaybackChannel_t*>();
	g_ppVoiceRecord = g_EngineDll.Offset(0x1ED90E8).RCast<VoiceRecord_DSound**>();
	g_ppVoiceVoxCVar = g_EngineDll.Offset(0x6BFC20).RCast<ConVar**>();
	g_pbVoicePushToTalk = g_EngineDll.Offset(0x1ED90C0).RCast<bool*>();
	g_pbVoiceRecording = g_EngineDll.Offset(0x1ED90C3).RCast<bool*>();
	LogVarAdr("g_VoicePlaybackMutex", g_pVoicePlaybackMutex);
	LogVarAdr("g_pVoiceXAudio2", g_ppVoiceXAudio2);
	LogVarAdr("g_VoiceChannels", g_pVoiceChannels);
});
constexpr uint32 VOICE_OPUS_BYTE_RATE = VOICE_OPUS_SAMPLE_RATE * VOICE_BYTES_PER_SAMPLE;

// Offsets of the rate fields in the voice WAVEFORMATEX.
constexpr ptrdiff_t WAVEFORMAT_SAMPLES_PER_SEC_OFFSET = 4;
constexpr ptrdiff_t WAVEFORMAT_AVG_BYTES_PER_SEC_OFFSET = 8;

// Offsets of the 32-bit immediates in the patched instructions.
constexpr ptrdiff_t MOV_RSP_DISP8_IMM32_OFFSET = 4; // C7 44 24 xx imm32
constexpr ptrdiff_t MOV_RBP_DISP8_IMM32_OFFSET = 3; // C7 45 xx imm32
constexpr ptrdiff_t MOV_R14D_IMM32_OFFSET = 2;      // 41 BE imm32
constexpr ptrdiff_t MOV_R32_IMM32_OFFSET = 1;       // BF/B9 imm32

//-----------------------------------------------------------------------------
// Purpose: S_Init and the voice convar callbacks load the codec named by
//          their caller; the callbacks pass the value of 'sv_voicecodec'.
//          The codec is always the Opus one this DLL serves under the stock
//          name, so no convar value can make the engine load another module.
//-----------------------------------------------------------------------------
// Per-sender voice records built at engine startup (+0x54?470): the decoded
// PCM ring capacity at +0x10 was one second at 11025 Hz (22050 bytes). The
// code immediate and any already constructed records both need the 24 kHz size.
constexpr ptrdiff_t VOICE_ENTRY_PCM_RING_BYTES_OFFSET = 0x10;
constexpr ptrdiff_t VOICE_ENTRY_SIZE = 0x56A8;
constexpr int VOICE_ENTRY_COUNT = 16;

DECLARE_HOOK(Voice_Init, "engine.dll + 0x54530 : 40 57 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 48 8B F9 83 78 64 00",
	[](auto& hook, const char* /*pszCodecName*/) -> bool
{
	uint8* const pEntries = g_EngineDll.Offset(0x2330500).RCast<uint8*>();
	for (int i = 0; i < VOICE_ENTRY_COUNT; i++)
		*reinterpret_cast<uint32*>(pEntries + i * VOICE_ENTRY_SIZE + VOICE_ENTRY_PCM_RING_BYTES_OFFSET) = VOICE_OPUS_BYTE_RATE;

	return hook.Original(VOICE_CODEC_MODULE_NAME);
}, [] { return !IsDedicated(); });

static void Voice_PatchImmediate(const CMemory& site, const ptrdiff_t nOffset, const uint32 nValue)
{
	site.Offset(nOffset).Patch({
		static_cast<uint8>(nValue),
		static_cast<uint8>(nValue >> 8),
		static_cast<uint8>(nValue >> 16),
		static_cast<uint8>(nValue >> 24),
	});
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VVoiceEngineBindings, [](CModule&)
{
	g_pVoiceWaveFormat = Module_CheckedRVA(g_EngineDll, 0x6B8CD8, "01 00 01 00 11 2B 00 00 22 56 00 00 02 00 10 00");
	g_pS_InitVoiceRate = Module_CheckedRVA(g_EngineDll, 0x4ABB0, "C7 44 24 5C 11 2B 00 00");
	g_pS_InitVoiceByteRate = Module_CheckedRVA(g_EngineDll, 0x4ABC0, "C7 44 24 60 22 56 00 00");
	g_pSoundRestartVoiceRate = Module_CheckedRVA(g_EngineDll, 0x4FDF5, "C7 45 B3 11 2B 00 00");
	g_pSoundRestartVoiceByteRate = Module_CheckedRVA(g_EngineDll, 0x4FE03, "C7 45 B7 22 56 00 00");
	g_pVoice_InitFallbackRate = Module_CheckedRVA(g_EngineDll, 0x54594, "41 BE 11 2B 00 00");
	g_pVoice_DeinitFallbackRate = Module_CheckedRVA(g_EngineDll, 0x54D29, "BF 11 2B 00 00");
	g_pVoice_SendFallbackRate = Module_CheckedRVA(g_EngineDll, 0x55096, "B9 11 2B 00 00");
	g_pVoice_EntryPcmRingBytes = Module_CheckedRVA(g_EngineDll, 0x54494, "C7 43 10 22 56 00 00");
	LogVarAdr("g_pVoiceWaveFormat", g_pVoiceWaveFormat);
});


ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VVoiceEnginePatches, VVoiceEngineBindings, [](CModule&)
{
	// The dedicated server has no voice chat of its own (S_Init does not
	// run); voice data passes through it unchanged.

	// The voice format was 11025 Hz, 22050 bytes per second: the rate the
	// codec gets in Init, the recorder captures at and the send path paces
	// itself with.
	Voice_PatchImmediate(g_pVoiceWaveFormat, WAVEFORMAT_SAMPLES_PER_SEC_OFFSET, VOICE_OPUS_SAMPLE_RATE);
	Voice_PatchImmediate(g_pVoiceWaveFormat, WAVEFORMAT_AVG_BYTES_PER_SEC_OFFSET, VOICE_OPUS_BYTE_RATE);

	// The 19 voice output voices played decoded voice at 11025 Hz.
	Voice_PatchImmediate(g_pS_InitVoiceRate, MOV_RSP_DISP8_IMM32_OFFSET, VOICE_OPUS_SAMPLE_RATE);
	Voice_PatchImmediate(g_pS_InitVoiceByteRate, MOV_RSP_DISP8_IMM32_OFFSET, VOICE_OPUS_BYTE_RATE);
	Voice_PatchImmediate(g_pSoundRestartVoiceRate, MOV_RBP_DISP8_IMM32_OFFSET, VOICE_OPUS_SAMPLE_RATE);
	Voice_PatchImmediate(g_pSoundRestartVoiceByteRate, MOV_RBP_DISP8_IMM32_OFFSET, VOICE_OPUS_BYTE_RATE);

	// The alternative fixed rate of 11025 Hz, so the voice rate is the
	// codec's on every path.
	Voice_PatchImmediate(g_pVoice_InitFallbackRate, MOV_R14D_IMM32_OFFSET, VOICE_OPUS_SAMPLE_RATE);
	Voice_PatchImmediate(g_pVoice_DeinitFallbackRate, MOV_R32_IMM32_OFFSET, VOICE_OPUS_SAMPLE_RATE);
	Voice_PatchImmediate(g_pVoice_SendFallbackRate, MOV_R32_IMM32_OFFSET, VOICE_OPUS_SAMPLE_RATE);

	// The per-sender decoded voice ring kept one second at 11025 Hz (22050
	// bytes); keep one second at 24 kHz as well.
	Voice_PatchImmediate(g_pVoice_EntryPcmRingBytes, 3, VOICE_OPUS_BYTE_RATE);
});
