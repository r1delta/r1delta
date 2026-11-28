//=============================================================================//
//
// Purpose: Decodes a sound file from the GAME search paths into the PCM the
//          engine's mixer plays: 16-bit signed, interleaved, 44100 Hz, in
//          WAVE channel order.
//
// Input: RIFF WAVE PCM 8/16/24/32-bit or IEEE float 32/64 (also
// WAVE_FORMAT_EXTENSIBLE with the standard masks), or single-stream Ogg
// Vorbis (decoded by filesystem_stdio.dll's libvorbisfile, sound_vorbis.h);
// mono, stereo or 5.1; 8000 to 192000 Hz, converted to 44100 Hz with a
// windowed sinc of radius 24. Loops are whole-file only: a WAVE 'smpl' loop
// or a single 'cue ' point at frame 0, or the Vorbis comments LOOPSTART with
// LOOPEND or LOOPLENGTH.
//
//=============================================================================//
#ifndef SOUND_SOURCE_H
#define SOUND_SOURCE_H

#include "tier0/platform.h"

#include "codecs/sound_vorbis.h"

class IFileHandle;

// The mixer rate (the engine's XAudio2 source voices are created at it).
constexpr uint32 SOUND_MIXER_RATE = 44100;

struct SoundSourceInfo_t
{
	uint32 m_nRate = 0;
	uint32 m_nChannels = 0;
	uint64 m_nFrames = 0;     // in the source rate
	uint64 m_nDataOffset = 0; // WAVE: offset of the sample data
	uint16 m_nFormat = 0;     // WAVE: 1 PCM, 3 IEEE float
	uint16 m_nBits = 0;
	bool m_bLoop = false;
	bool m_bLoopSpecified = false;
	bool m_bVorbis = false;
};

class CSoundSource
{
public:
	CSoundSource() = default;
	~CSoundSource();

	CSoundSource(const CSoundSource&) = delete;
	CSoundSource& operator=(const CSoundSource&) = delete;

	// Opens 'pszPath' (relative, on GAME) and reads its format. False with a
	// reason when the file is missing or unsupported.
	bool Open(const char* pszPath, std::string& svError);
	bool IsOpen() const { return m_pFile != nullptr; }

	const SoundSourceInfo_t& Info() const { return m_Info; }

	// Length at the mixer rate.
	uint64 MixerFrames() const;

	// Writes 'nFrames' mixer-rate frames starting at 'nFirstFrame'.
	bool ReadMixerFrames(uint64 nFirstFrame, size_t nFrames, int16* pOut, std::string& svError);

private:
	// File access through the game's filesystem.
	bool ReadAt(uint64 nOffset, void* pOut, size_t nBytes, std::string& svError);
	size_t ReadSome(void* pOut, size_t nBytes);

	bool ParseWave(std::string& svError);
	bool OpenVorbis(std::string& svError);
	bool ReadSourceFrames(uint64 nFirst, size_t nCount, std::vector<float>& vecOut, std::string& svError);

	static size_t Vorbis_Read(void* pBuffer, size_t nSize, size_t nCount, void* pDataSource);
	static int Vorbis_Seek(void* pDataSource, int64 nOffset, int nWhence);
	static long Vorbis_Tell(void* pDataSource);

	IFileHandle* m_pFile = nullptr;
	uint64 m_nFileSize = 0;
	uint64 m_nPosition = 0;

	SoundSourceInfo_t m_Info;

	OggVorbisFile_t m_Vorbis;
	bool m_bVorbisOpen = false;

	std::vector<uint8> m_Scratch;
	std::vector<float> m_SourceFrames;

	// Conversion filter weights per output phase for the rate m_nWeightRate.
	std::vector<double> m_Weights;
	uint32 m_nWeightRate = 0;
};

#endif // SOUND_SOURCE_H
