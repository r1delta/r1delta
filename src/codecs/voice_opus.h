//=============================================================================//
//
// Purpose: The Opus voice codec the engine's voice chat uses instead of the
//          stock 'vaudio_speex.dll'.
//
// 24 kHz mono, 10 ms frames of 240 samples, each sent as one Opus packet
// padded to exactly 40 bytes (40 kbit/s target, complexity 10, fullband).
// Samples are encoded as captured without level gating; the engine's voice
// activation controls when voice is sent.
// The engine module gets it through 'CreateInterface' exported by this DLL
// (voice_loader.h); every player runs the same build, so no codec is
// negotiated.
//
//=============================================================================//
#ifndef VOICE_OPUS_H
#define VOICE_OPUS_H

class CSysModule;

// Returns an owned module reference for the embedded voice codec.
CSysModule* VoiceCodec_LoadModule();

// Codec module name the engine asks for; the codec answers only this name.
constexpr char VOICE_CODEC_MODULE_NAME[] = "vaudio_speex";

// Sample rate of the Opus streams; the engine's voice rate is patched to it
// (engine/audio/valve_voice/voice.cpp).
constexpr unsigned int VOICE_OPUS_SAMPLE_RATE = 24000;

#endif // VOICE_OPUS_H
