//===========================================================================//
//
// Purpose: Unit tests for the Opus voice codec frame path
//          (src/codecs/voice_opus.cpp): packet framing, chunked capture,
//          and quiet input survival.
//
//===========================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "codecs/ivoicecodec.h"
#include "codecs/voice_opus.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

extern "C" void* CreateInterface(const char* pName, int* pReturnCode);

static int s_nOpusErrorCount = 0;

// The codec reports failures through the SDK logger; the test binary has no
// core library, so print them like game_tests.cpp does.
void Error(eDLL_T /*context*/, const unsigned int /*code*/, const char* fmt, ...)
{
	++s_nOpusErrorCount;
	va_list args;
	va_start(args, fmt);
	fputs("[error] ", stderr);
	vfprintf(stderr, fmt, args);
	va_end(args);
}

namespace
{
void MakeSine(int16* const pOut, const int nCount, const int nStartSample, const float flAmplitude)
{
	for (int i = 0; i < nCount; i++)
	{
		const double t = static_cast<double>(nStartSample + i) / VOICE_OPUS_SAMPLE_RATE;
		pOut[i] = static_cast<int16>(flAmplitude * std::sin(2.0 * 3.14159265358979323846 * 440.0 * t));
	}
}

int DecompressFrames(IVoiceCodec* const pCodec, const char* const pCompressed, const int nBytes, int16* const pOut, const int nMaxSamples, int& nPeak)
{
	const int nDecoded = pCodec->Decompress(pCompressed, nBytes, reinterpret_cast<char*>(pOut), nMaxSamples * VOICE_BYTES_PER_SAMPLE);

	for (int i = 0; i < nDecoded; i++)
	{
		const int nSample = pOut[i];
		const int nValue = nSample < 0 ? -nSample : nSample;
		if (nValue > nPeak)
			nPeak = nValue;
	}

	return nDecoded;
}
}

void VoiceOpus_RunTests()
{
	int nReturnCode = 0;
	IVoiceCodec* const pCodec = static_cast<IVoiceCodec*>(CreateInterface(VOICE_CODEC_MODULE_NAME, &nReturnCode));
	::Check(pCodec != nullptr && nReturnCode == 0, "Opus codec CreateInterface");

	if (!pCodec)
		return;

	int nBadReturnCode = -1;
	::Check(CreateInterface("not_the_voice_codec", &nBadReturnCode) == nullptr && nBadReturnCode != 0,
		"Opus codec rejects another interface name");

	::Check(pCodec->Init(3, VOICE_OPUS_SAMPLE_RATE), "Opus codec Init at 24 kHz");

	// 60 fps cadence: 400 samples per call. 24000 samples encode to exactly
	// 100 packets of 40 bytes / 240 samples each.
	{
		::Check(pCodec->ResetState(), "Opus codec ResetState");

		int16 input[400];
		char compressed[2048];
		int16 decoded[4096];

		int nTotalSamples = 0;
		int nTotalPackets = 0;
		int nPeak = 0;

		for (int nCall = 0; nCall < 60; nCall++)
		{
			MakeSine(input, 400, nCall * 400, 8000.0f);

			const int nBytes = pCodec->Compress(reinterpret_cast<const char*>(input), 400, compressed, sizeof(compressed));
			::Check(nBytes >= 0 && nBytes % 40 == 0, "Opus codec Compress returns whole 40-byte packets");

			if (nBytes <= 0)
				continue;

			const int nPackets = nBytes / 40;
			nTotalPackets += nPackets;

			const int nDecoded = DecompressFrames(pCodec, compressed, nBytes, decoded, 4096, nPeak);
			::Check(nDecoded == nPackets * 240, "Opus codec Decompress returns one 10 ms frame per packet");
			nTotalSamples += nDecoded;
		}

		::Check(nTotalPackets == 100, "Opus codec frames 24 kHz 60 fps input without dropping samples");
		::Check(nTotalSamples == 24000, "Opus codec decodes all encoded samples");
		::Check(nPeak > 1000, "Opus codec preserves loud input");
	}

	// Quiet microphones (peak amplitude 300, below the removed 500 gate) must
	// still reach the encoder instead of being gated to silence.
	{
		::Check(pCodec->ResetState(), "Opus codec ResetState quiet");

		int16 input[240];
		char compressed[2048];
		int16 decoded[4096];
		int nPeak = 0;

		for (int nFrame = 0; nFrame < 30; nFrame++)
		{
			MakeSine(input, 240, nFrame * 240, 300.0f);

			const int nBytes = pCodec->Compress(reinterpret_cast<const char*>(input), 240, compressed, sizeof(compressed));
			::Check(nBytes == 40, "Opus codec encodes a quiet whole frame");

			if (nBytes > 0)
				::Check(DecompressFrames(pCodec, compressed, nBytes, decoded, 4096, nPeak) == 240, "Opus codec decodes a quiet frame");
		}

		::Check(nPeak > 100, "Opus codec does not gate quiet microphone input to silence");
	}

	// Chunked capture: partial frames stay buffered until they complete.
	{
		::Check(pCodec->ResetState(), "Opus codec ResetState chunked");

		static const int s_nChunks[] = { 100, 300, 500, 240, 17, 223, 480, 80 };
		int16 input[500];
		char compressed[2048];
		int16 decoded[4096];

		int nFed = 0;
		int nEncodedFrames = 0;
		int nPeak = 0;

		for (const int nChunk : s_nChunks)
		{
			for (int nCall = 0; nCall < 3; nCall++)
			{
				MakeSine(input, nChunk, nFed, 4000.0f);
				nFed += nChunk;

				const int nBytes = pCodec->Compress(reinterpret_cast<const char*>(input), nChunk, compressed, sizeof(compressed));
				::Check(nBytes >= 0 && nBytes % 40 == 0, "Opus codec chunked Compress returns whole packets");

				if (nBytes <= 0)
					continue;

				const int nPackets = nBytes / 40;
				nEncodedFrames += nPackets;
				::Check(DecompressFrames(pCodec, compressed, nBytes, decoded, 4096, nPeak) == nPackets * 240,
					"Opus codec chunked Decompress matches packet count");
			}
		}

		::Check(nEncodedFrames == nFed / 240, "Opus codec does not drop complete frames from chunked input");
		::Check(nEncodedFrames > 0 && nPeak > 100, "Opus codec chunked output decodes");
	}

	// Worst-case high-entropy loud broadband noise + transients must encode
	// inside the 40-byte packet cap without OPUS_BUFFER_TOO_SMALL silence drops.
	{
		::Check(pCodec->ResetState(), "Opus codec ResetState loud broadband");
		const int nErrorsBefore = s_nOpusErrorCount;

		int16 input[240];
		char compressed[40];
		int16 decoded[240];
		uint32 nRng = 0x12345678u;
		int nSilentFrames = 0;

		for (int nFrame = 0; nFrame < 100; ++nFrame)
		{
			for (int i = 0; i < 240; ++i)
			{
				nRng = nRng * 1664525u + 1013904223u;
				input[i] = static_cast<int16>(static_cast<int32>(nRng >> 16) - 32768);
			}

			const int nBytes = pCodec->Compress(reinterpret_cast<const char*>(input), 240, compressed, sizeof(compressed));
			::Check(nBytes == 40, "Opus codec loud noise fits 40-byte packet");

			int nFramePeak = 0;
			const int nDecoded = DecompressFrames(pCodec, compressed, nBytes, decoded, 240, nFramePeak);
			::Check(nDecoded == 240, "Opus codec loud noise decodes 240 samples");
			if (nFrame >= 2 && nFramePeak < 500)
				++nSilentFrames;
		}

		::Check(s_nOpusErrorCount == nErrorsBefore, "Opus codec produces zero OPUS_BUFFER_TOO_SMALL errors on loud noise");
		::Check(nSilentFrames == 0, "Opus codec produces zero silent dropouts on loud noise");
	}

	pCodec->Release();
}
