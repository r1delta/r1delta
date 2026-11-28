//=============================================================================//
//
// Purpose: The Opus voice codec.
//
//=============================================================================//
#include "core/stdafx.h"
#include "codecs/ivoicecodec.h"
#include "codecs/voice_opus.h"
#include "thirdparty/opus/include/opus.h"

constexpr int VOICE_OPUS_CHANNELS = 1;
constexpr int VOICE_OPUS_FRAME_SAMPLES = 240; // 10 ms at 24 kHz
constexpr int VOICE_OPUS_FRAME_BYTES = VOICE_OPUS_FRAME_SAMPLES * VOICE_BYTES_PER_SAMPLE;
constexpr int VOICE_OPUS_PACKET_BYTES = 40;
constexpr opus_int32 VOICE_OPUS_BITRATE = 40000;
constexpr int VOICE_OPUS_COMPLEXITY = 10;

// Noise gate: samples quieter than this amplitude fade out with this release.
constexpr float VOICE_GATE_THRESHOLD = 500.0f;
constexpr double VOICE_GATE_RELEASE_SECONDS = 0.01;

// CreateInterface return codes (Source 'IFACE_OK' and 'IFACE_FAILED').
constexpr int VOICE_IFACE_OK = 0;
constexpr int VOICE_IFACE_FAILED = 1;

// Message box style of the original codec DLL (MB_ICONERROR).
constexpr UINT VOICE_FAILURE_MESSAGEBOX_STYLE = MB_ICONERROR;

class CVoiceCodec_Opus final : public IVoiceCodec
{
public:
	virtual bool Init(int nQuality, unsigned int nSamplesPerSec) override;
	virtual void Release() override { delete this; }
	virtual int Compress(const char* pUncompressed, int nSamples, char* pCompressed, int nMaxCompressedBytes) override;
	virtual int Decompress(const char* pCompressed, int nCompressedBytes, char* pUncompressed, int nMaxUncompressedBytes) override;
	virtual bool ResetState() override;

private:
	virtual ~CVoiceCodec_Opus() override;

	void ApplyNoiseGate(int16* pSamples);
	void EncodeFrame(int16* pSamples, char* pPacket);

	OpusEncoder* m_pEncoder = nullptr;
	OpusDecoder* m_pDecoder = nullptr;
	float m_flGateGain = 1.0f;

	// Samples of the frame that is not complete yet.
	int16 m_EncodeBuffer[VOICE_OPUS_FRAME_SAMPLES] = {};
	int m_nEncodeBufferSamples = 0;
};

CVoiceCodec_Opus::~CVoiceCodec_Opus()
{
	if (m_pEncoder)
		opus_encoder_destroy(m_pEncoder);

	if (m_pDecoder)
		opus_decoder_destroy(m_pDecoder);
}

//-----------------------------------------------------------------------------
// Purpose: creates the encoder and decoder; the stream rate is fixed
//-----------------------------------------------------------------------------
bool CVoiceCodec_Opus::Init(int /*nQuality*/, unsigned int nSamplesPerSec)
{
	if (nSamplesPerSec != VOICE_OPUS_SAMPLE_RATE)
	{
		Error(eDLL_T::AUDIO, 0, "Opus voice codec: the engine records voice at %u Hz, the codec needs %u Hz\n",
			nSamplesPerSec, VOICE_OPUS_SAMPLE_RATE);
		return false;
	}

	int nError = OPUS_OK;
	m_pEncoder = opus_encoder_create(VOICE_OPUS_SAMPLE_RATE, VOICE_OPUS_CHANNELS, OPUS_APPLICATION_AUDIO, &nError);

	if (nError != OPUS_OK)
	{
		MessageBoxA(NULL, "Encoder State Failed", "Encoder State Failed", VOICE_FAILURE_MESSAGEBOX_STYLE);
		return false;
	}

	m_pDecoder = opus_decoder_create(VOICE_OPUS_SAMPLE_RATE, VOICE_OPUS_CHANNELS, &nError);

	if (nError != OPUS_OK)
	{
		MessageBoxA(NULL, "Decoder State Failed", "Decoder State Failed", VOICE_FAILURE_MESSAGEBOX_STYLE);
		return false;
	}

	opus_encoder_ctl(m_pEncoder, OPUS_SET_BITRATE(VOICE_OPUS_BITRATE));
	opus_encoder_ctl(m_pEncoder, OPUS_SET_COMPLEXITY(VOICE_OPUS_COMPLEXITY));
	opus_encoder_ctl(m_pEncoder, OPUS_SET_MAX_BANDWIDTH(OPUS_BANDWIDTH_FULLBAND));
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: fades the frame out where it stays under the gate threshold
//-----------------------------------------------------------------------------
void CVoiceCodec_Opus::ApplyNoiseGate(int16* const pSamples)
{
	static const float s_flSmoothing = static_cast<float>(1.0 - std::exp(-1.0 / (VOICE_OPUS_SAMPLE_RATE * VOICE_GATE_RELEASE_SECONDS)));

	for (int i = 0; i < VOICE_OPUS_FRAME_SAMPLES; i++)
	{
		const float flTarget = std::abs(static_cast<float>(pSamples[i])) > VOICE_GATE_THRESHOLD ? 1.0f : 0.0f;
		m_flGateGain += (flTarget - m_flGateGain) * s_flSmoothing;
		pSamples[i] = static_cast<int16>(pSamples[i] * m_flGateGain);
	}
}

//-----------------------------------------------------------------------------
// Purpose: encodes one frame into one packet of exactly
//          VOICE_OPUS_PACKET_BYTES bytes; the receiver splits on that size
//-----------------------------------------------------------------------------
void CVoiceCodec_Opus::EncodeFrame(int16* const pSamples, char* const pPacket)
{
	ApplyNoiseGate(pSamples);

	unsigned char* const pData = reinterpret_cast<unsigned char*>(pPacket);
	const opus_int32 nLength = opus_encode(m_pEncoder, pSamples, VOICE_OPUS_FRAME_SAMPLES, pData, VOICE_OPUS_PACKET_BYTES);

	if (nLength < 0)
	{
		Error(eDLL_T::AUDIO, 0, "Opus voice codec: encoding failed (%s); the frame is sent as silence\n", opus_strerror(nLength));
		memset(pPacket, 0, VOICE_OPUS_PACKET_BYTES);
		return;
	}

	// A shorter packet is padded losslessly, so the decoder never reads
	// bytes the encoder did not write.
	if (nLength < VOICE_OPUS_PACKET_BYTES)
	{
		const int nPad = opus_packet_pad(pData, nLength, VOICE_OPUS_PACKET_BYTES);

		if (nPad != OPUS_OK)
		{
			Error(eDLL_T::AUDIO, 0, "Opus voice codec: padding a %d byte packet failed (%s); the frame is sent as silence\n",
				nLength, opus_strerror(nPad));
			memset(pPacket, 0, VOICE_OPUS_PACKET_BYTES);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: encodes every complete frame that fits the output and keeps the
//          rest of the input for the next call
//-----------------------------------------------------------------------------
int CVoiceCodec_Opus::Compress(const char* const pUncompressed, int nSamples, char* const pCompressed, const int nMaxCompressedBytes)
{
	if (!m_pEncoder || nSamples < 0)
		return 0;

	const int16* pInput = reinterpret_cast<const int16*>(pUncompressed);
	int nCompressedBytes = 0;

	while (m_nEncodeBufferSamples + nSamples >= VOICE_OPUS_FRAME_SAMPLES
		&& nMaxCompressedBytes - nCompressedBytes >= VOICE_OPUS_PACKET_BYTES)
	{
		const int nTake = VOICE_OPUS_FRAME_SAMPLES - m_nEncodeBufferSamples;

		int16 frame[VOICE_OPUS_FRAME_SAMPLES];
		memcpy(frame, m_EncodeBuffer, m_nEncodeBufferSamples * VOICE_BYTES_PER_SAMPLE);
		memcpy(&frame[m_nEncodeBufferSamples], pInput, nTake * VOICE_BYTES_PER_SAMPLE);

		pInput += nTake;
		nSamples -= nTake;
		m_nEncodeBufferSamples = 0;

		EncodeFrame(frame, &pCompressed[nCompressedBytes]);
		nCompressedBytes += VOICE_OPUS_PACKET_BYTES;
	}

	// Keep the newest samples that fit the partial frame.
	const int nKeep = Min(nSamples, VOICE_OPUS_FRAME_SAMPLES - m_nEncodeBufferSamples);

	if (nKeep > 0)
	{
		memcpy(&m_EncodeBuffer[m_nEncodeBufferSamples], &pInput[nSamples - nKeep], nKeep * VOICE_BYTES_PER_SAMPLE);
		m_nEncodeBufferSamples += nKeep;
	}

	return nCompressedBytes;
}

//-----------------------------------------------------------------------------
// Purpose: decodes every whole packet that fits the output
//-----------------------------------------------------------------------------
int CVoiceCodec_Opus::Decompress(const char* const pCompressed, const int nCompressedBytes, char* const pUncompressed, const int nMaxUncompressedBytes)
{
	if (!m_pDecoder || !pCompressed || !pUncompressed)
		return 0;

	int nRead = 0;
	int nWritten = 0;

	while (nRead + VOICE_OPUS_PACKET_BYTES <= nCompressedBytes && nWritten + VOICE_OPUS_FRAME_BYTES <= nMaxUncompressedBytes)
	{
		opus_int16* const pFrame = reinterpret_cast<opus_int16*>(&pUncompressed[nWritten]);
		const int nDecoded = opus_decode(m_pDecoder, reinterpret_cast<const unsigned char*>(&pCompressed[nRead]),
			VOICE_OPUS_PACKET_BYTES, pFrame, VOICE_OPUS_FRAME_SAMPLES, 0);

		// A damaged packet plays as one frame of silence.
		if (nDecoded != VOICE_OPUS_FRAME_SAMPLES)
			memset(pFrame, 0, VOICE_OPUS_FRAME_BYTES);

		nRead += VOICE_OPUS_PACKET_BYTES;
		nWritten += VOICE_OPUS_FRAME_BYTES;
	}

	return nWritten / VOICE_BYTES_PER_SAMPLE;
}

bool CVoiceCodec_Opus::ResetState()
{
	if (!m_pEncoder || !m_pDecoder)
		return false;

	opus_encoder_ctl(m_pEncoder, OPUS_RESET_STATE);
	opus_decoder_ctl(m_pDecoder, OPUS_RESET_STATE);
	m_flGateGain = 1.0f;
	m_nEncodeBufferSamples = 0;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the codec module's factory; Voice_Init calls it once per codec
//          object it needs (voice_loader.h makes this DLL the codec module)
//-----------------------------------------------------------------------------
DLL_EXPORT void* CreateInterface(const char* const pszName, int* const pReturnCode)
{
	if (!pszName || strcmp(pszName, VOICE_CODEC_MODULE_NAME) != 0)
	{
		if (pReturnCode)
			*pReturnCode = VOICE_IFACE_FAILED;

		return nullptr;
	}

	if (pReturnCode)
		*pReturnCode = VOICE_IFACE_OK;

	return static_cast<IVoiceCodec*>(new CVoiceCodec_Opus());
}
