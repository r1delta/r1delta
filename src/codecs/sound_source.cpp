//=============================================================================//
//
// Purpose: Sound file decoding and conversion to the mixer format.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/basefilesystem.h"
#include "codecs/sound_source.h"

#include <algorithm>
#include <charconv>
#include <numeric>

constexpr uint32 SOUND_MIN_SOURCE_RATE = 8000;
constexpr uint32 SOUND_MAX_SOURCE_RATE = 192000;

// Frames converted per source read, and the half width of the conversion
// filter in source frames.
constexpr size_t SOUND_CONVERT_BLOCK_FRAMES = 4096;
constexpr int SOUND_FILTER_RADIUS = 24;
constexpr int SOUND_FILTER_TAPS = 2 * SOUND_FILTER_RADIUS + 1;
// Sources with more distinct output phases than this (unusual rates) compute
// the weights per frame instead of keeping a table (1024 phases = 392 KiB).
constexpr uint64 SOUND_FILTER_MAX_PHASES = 1024;

// Largest ov_read request.
constexpr int SOUND_VORBIS_READ_BYTES = 64 * 1024;

constexpr uint16 WAVE_FORMAT_PCM_CODE = 1;
constexpr uint16 WAVE_FORMAT_IEEE_FLOAT_CODE = 3;
constexpr uint16 WAVE_FORMAT_EXTENSIBLE_CODE = 0xFFFE;
constexpr uint32 WAVE_MASK_MONO = 0x4;
constexpr uint32 WAVE_MASK_STEREO = 0x3;
constexpr uint32 WAVE_MASK_5POINT1 = 0x3F;

constexpr double PCM16_SCALE = 32768.0;
constexpr double PCM16_MIN = -32768.0;
constexpr double PCM16_MAX = 32767.0;

//-----------------------------------------------------------------------------
// Purpose: weight of a source frame 'flDistance' source frames from an output
//          frame: Blackman-windowed sinc with the cutoff at the lower Nyquist
//          frequency; 0 outside the radius
//-----------------------------------------------------------------------------
static double SoundSource_FilterWeight(const double flDistance, const double flCutoff)
{
	if (std::abs(flDistance) >= SOUND_FILTER_RADIUS)
		return 0.0;

	constexpr double PI = 3.14159265358979323846;
	const double flPhase = PI * flDistance * flCutoff;
	const double flSinc = std::abs(flPhase) < 1e-12 ? 1.0 : std::sin(flPhase) / flPhase;
	const double flWindow = 0.42 + 0.5 * std::cos(PI * flDistance / SOUND_FILTER_RADIUS)
		+ 0.08 * std::cos(2.0 * PI * flDistance / SOUND_FILTER_RADIUS);

	return flCutoff * flSinc * flWindow;
}

static uint16 U16(const uint8* const p) { return static_cast<uint16>(p[0] | (p[1] << 8)); }
static uint32 U32(const uint8* const p) { return static_cast<uint32>(U16(p)) | (static_cast<uint32>(U16(p + 2)) << 16); }
static bool Tag(const uint8* const p, const char* const pszTag) { return memcmp(p, pszTag, 4) == 0; }

static bool Fail(std::string& svError, const char* const pszFormat, ...)
{
	char szBuf[512];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szBuf, sizeof(szBuf), pszFormat, args);
	va_end(args);
	svError = szBuf;
	return false;
}

CSoundSource::~CSoundSource()
{
	if (m_bVorbisOpen)
		v_ov_clear(&m_Vorbis);

	if (m_pFile)
		g_pFullFileSystem->Close(m_pFile);
}

//-----------------------------------------------------------------------------
// Purpose: file access through the game's filesystem (loose, addon and VPK
//          files resolve as for every other GAME read)
//-----------------------------------------------------------------------------
size_t CSoundSource::ReadSome(void* const pOut, size_t nBytes)
{
	nBytes = static_cast<size_t>(Min<uint64>(nBytes, m_nFileSize - m_nPosition));

	if (!nBytes)
		return 0;

	const int64 nRead = m_pFile->Read(pOut, static_cast<int64>(nBytes), static_cast<int64>(nBytes));

	if (nRead <= 0)
		return 0;

	const size_t nGot = Min(static_cast<size_t>(nRead), nBytes);
	m_nPosition += nGot;
	return nGot;
}

bool CSoundSource::ReadAt(const uint64 nOffset, void* const pOut, const size_t nBytes, std::string& svError)
{
	if (nOffset > m_nFileSize || nBytes > m_nFileSize - nOffset)
		return Fail(svError, "truncated source file");

	m_pFile->Seek(static_cast<int64>(nOffset), SEEK_SET);
	m_nPosition = nOffset;

	if (ReadSome(pOut, nBytes) != nBytes)
		return Fail(svError, "the filesystem read fewer bytes than the file holds");

	return true;
}

size_t CSoundSource::Vorbis_Read(void* const pBuffer, const size_t nSize, const size_t nCount, void* const pDataSource)
{
	if (!nSize || nCount > SIZE_MAX / nSize)
		return 0;

	return static_cast<CSoundSource*>(pDataSource)->ReadSome(pBuffer, nSize * nCount) / nSize;
}

int CSoundSource::Vorbis_Seek(void* const pDataSource, const int64 nOffset, const int nWhence)
{
	CSoundSource* const pSource = static_cast<CSoundSource*>(pDataSource);
	int64 nBase;

	switch (nWhence)
	{
	case SEEK_SET: nBase = 0; break;
	case SEEK_CUR: nBase = static_cast<int64>(pSource->m_nPosition); break;
	case SEEK_END: nBase = static_cast<int64>(pSource->m_nFileSize); break;
	default: return -1;
	}

	const int64 nTarget = nBase + nOffset;

	if (nTarget < 0 || static_cast<uint64>(nTarget) > pSource->m_nFileSize)
		return -1;

	pSource->m_pFile->Seek(nTarget, SEEK_SET);
	pSource->m_nPosition = static_cast<uint64>(nTarget);
	return 0;
}

long CSoundSource::Vorbis_Tell(void* const pDataSource)
{
	return static_cast<long>(static_cast<CSoundSource*>(pDataSource)->m_nPosition);
}

//-----------------------------------------------------------------------------
// Purpose: what the engine can play: a mono, stereo or 5.1 voice, and a
//          sample count that fits its 32-bit fields
//-----------------------------------------------------------------------------
static bool ValidateInfo(const SoundSourceInfo_t& info, std::string& svError)
{
	if (info.m_nChannels != 1 && info.m_nChannels != 2 && info.m_nChannels != 6)
		return Fail(svError, "the engine plays mono, stereo or 5.1 audio; this file has %u channels", info.m_nChannels);

	if (info.m_nRate < SOUND_MIN_SOURCE_RATE || info.m_nRate > SOUND_MAX_SOURCE_RATE)
		return Fail(svError, "supported source sample rates are %u through %u Hz, this file has %u Hz",
			SOUND_MIN_SOURCE_RATE, SOUND_MAX_SOURCE_RATE, info.m_nRate);

	if (!info.m_nFrames)
		return Fail(svError, "source contains no audio frames");

	if (info.m_nFrames > (UINT64_MAX - info.m_nRate / 2) / SOUND_MIXER_RATE)
		return Fail(svError, "source frame count overflows the sample rate conversion");

	const uint64 nFrames = (info.m_nFrames * SOUND_MIXER_RATE + info.m_nRate / 2) / info.m_nRate;

	if (!nFrames || nFrames > static_cast<uint64>(INT32_MAX) / (2 * info.m_nChannels))
		return Fail(svError, "the converted sound is longer than the engine's signed 32-bit sample count");

	return true;
}

static bool SetLoop(SoundSourceInfo_t& info, const uint64 nStart, const uint64 nEnd, std::string& svError)
{
	if (nStart != 0 || nEnd != info.m_nFrames)
		return Fail(svError, "partial loop cannot be represented by the engine's whole-sound loop flag; provide a whole-sound loop or split the asset");

	info.m_bLoopSpecified = true;
	info.m_bLoop = true;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: reads the RIFF WAVE chunks: format, data, and the loop from
//          'smpl' or 'cue '
//-----------------------------------------------------------------------------
bool CSoundSource::ParseWave(std::string& svError)
{
	uint8 header[12];

	if (!ReadAt(0, header, sizeof(header), svError))
		return false;

	if (!Tag(header, "RIFF") || !Tag(header + 8, "WAVE"))
		return Fail(svError, "source is neither RIFF WAVE nor Ogg (RF64, RIFX and raw PCM are unsupported)");

	const uint64 nEnd = static_cast<uint64>(U32(header + 4)) + 8;

	if (nEnd > m_nFileSize || nEnd < sizeof(header))
		return Fail(svError, "invalid RIFF length");

	SoundSourceInfo_t& info = m_Info;
	bool bHaveFormat = false, bHaveData = false, bHaveSampleLoop = false;
	uint64 nDataBytes = 0, nLoopStart = 0, nLoopEnd = 0;
	uint32 nCueCount = 0, nCueStart = 0;

	for (uint64 nCursor = sizeof(header); nCursor < nEnd;)
	{
		if (nEnd - nCursor < 8)
			return Fail(svError, "truncated RIFF chunk header");

		uint8 chunk[8];
		if (!ReadAt(nCursor, chunk, sizeof(chunk), svError))
			return false;

		const uint32 nLength = U32(chunk + 4);
		const uint64 nPayload = nCursor + 8;

		if (nLength > nEnd - nPayload)
			return Fail(svError, "RIFF chunk exceeds the declared file length");

		if (Tag(chunk, "fmt "))
		{
			if (bHaveFormat || nLength < 16)
				return Fail(svError, "duplicate or truncated WAVE format chunk");

			uint8 format[40] = {};
			if (!ReadAt(nPayload, format, Min<size_t>(nLength, sizeof(format)), svError))
				return false;

			info.m_nFormat = U16(format);
			info.m_nChannels = U16(format + 2);
			info.m_nRate = U32(format + 4);
			info.m_nBits = U16(format + 14);

			if (info.m_nFormat == WAVE_FORMAT_EXTENSIBLE_CODE)
			{
				if (nLength < 40 || U16(format + 16) < 22 || U16(format + 18) != info.m_nBits)
					return Fail(svError, "unsupported WAVE_FORMAT_EXTENSIBLE valid-bit layout");

				static constexpr uint8 s_GuidSuffix[12] = { 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71 };
				if (U16(format + 26) != 0 || memcmp(format + 28, s_GuidSuffix, sizeof(s_GuidSuffix)) != 0)
					return Fail(svError, "unsupported WAVE_FORMAT_EXTENSIBLE codec GUID");

				info.m_nFormat = U16(format + 24);

				const uint32 nMask = U32(format + 20);
				const uint32 nExpected = info.m_nChannels == 1 ? WAVE_MASK_MONO : info.m_nChannels == 2 ? WAVE_MASK_STEREO : WAVE_MASK_5POINT1;

				if (nMask && nMask != nExpected)
					return Fail(svError, "unsupported WAVE channel mask (expected mono, stereo, or FL/FR/FC/LFE/BL/BR)");
			}

			const bool bPcm = info.m_nFormat == WAVE_FORMAT_PCM_CODE
				&& (info.m_nBits == 8 || info.m_nBits == 16 || info.m_nBits == 24 || info.m_nBits == 32);
			const bool bFloat = info.m_nFormat == WAVE_FORMAT_IEEE_FLOAT_CODE && (info.m_nBits == 32 || info.m_nBits == 64);

			if (!bPcm && !bFloat)
				return Fail(svError, "unsupported WAVE codec; expected PCM8/16/24/32 or IEEE float32/64");

			if (U16(format + 12) != info.m_nChannels * (info.m_nBits / 8)
				|| static_cast<uint64>(U32(format + 8)) != static_cast<uint64>(info.m_nRate) * U16(format + 12))
			{
				return Fail(svError, "inconsistent WAVE block alignment or byte rate");
			}

			bHaveFormat = true;
		}
		else if (Tag(chunk, "data"))
		{
			if (bHaveData)
				return Fail(svError, "multiple WAVE data chunks are unsupported");

			info.m_nDataOffset = nPayload;
			nDataBytes = nLength;
			bHaveData = true;
		}
		else if (Tag(chunk, "smpl"))
		{
			if (nLength < 36)
				return Fail(svError, "truncated smpl chunk");

			uint8 sample[60] = {};
			if (!ReadAt(nPayload, sample, Min<size_t>(nLength, sizeof(sample)), svError))
				return false;

			const uint32 nLoops = U32(sample + 28);

			if (nLoops > 1 || (nLoops && (nLength < 60 || U32(sample + 40) || U32(sample + 52) || U32(sample + 56))))
				return Fail(svError, "the engine cannot play multiple, alternating, fractional or finite-count smpl loops");

			if (nLoops)
			{
				if (bHaveSampleLoop)
					return Fail(svError, "duplicate smpl loop");

				nLoopStart = U32(sample + 44);
				nLoopEnd = static_cast<uint64>(U32(sample + 48)) + 1; // smpl end is inclusive
				bHaveSampleLoop = true;
			}
		}
		else if (Tag(chunk, "cue "))
		{
			if (nLength < 4)
				return Fail(svError, "truncated cue chunk");

			uint8 count[4];
			if (!ReadAt(nPayload, count, sizeof(count), svError))
				return false;

			const uint32 nCues = U32(count);
			if (nCues > (nLength - 4) / 24)
				return Fail(svError, "truncated WAVE cue records");

			for (uint32 i = 0; i < nCues; ++i)
			{
				uint8 cue[24];
				if (!ReadAt(nPayload + 4 + static_cast<uint64>(i) * 24, cue, sizeof(cue), svError))
					return false;

				if (!Tag(cue + 8, "data") || U32(cue + 12) || U32(cue + 16))
					return Fail(svError, "unsupported segmented WAVE cue");

				if (!nCueCount)
					nCueStart = U32(cue + 20);

				++nCueCount;
			}
		}

		nCursor = nPayload + nLength + (nLength & 1);

		if (nCursor > nEnd)
			return Fail(svError, "missing RIFF chunk padding");
	}

	if (!bHaveFormat || !bHaveData)
		return Fail(svError, "WAVE requires both fmt and data chunks");

	const uint32 nAlignment = info.m_nChannels * (info.m_nBits / 8);
	if (!nAlignment || nDataBytes % nAlignment)
		return Fail(svError, "WAVE data ends in a partial frame");

	info.m_nFrames = nDataBytes / nAlignment;

	if (!ValidateInfo(info, svError))
		return false;

	if (bHaveSampleLoop)
		return SetLoop(info, nLoopStart, nLoopEnd, svError);

	// Source-style cue loop: one cue marks the loop start.
	if (nCueCount)
	{
		if (nCueCount != 1)
			return Fail(svError, "multiple WAVE cues have no unambiguous whole-sound loop");

		return SetLoop(info, nCueStart, info.m_nFrames, svError);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: finds a numeric Vorbis comment ('NAME=value', name compared
//          without case, as vorbis_comment_query does)
//-----------------------------------------------------------------------------
static bool Vorbis_CommentNumber(const VorbisComment_t& comments, const char* const pszName, bool& bFound, uint64& nValue, std::string& svError)
{
	const size_t nNameLen = strlen(pszName);
	bFound = false;

	for (int i = 0; i < comments.m_nComments; ++i)
	{
		const char* const pszComment = comments.m_ppUserComments[i];
		const int nLength = comments.m_pCommentLengths[i];

		if (nLength <= static_cast<int>(nNameLen) || pszComment[nNameLen] != '=' || _strnicmp(pszComment, pszName, nNameLen) != 0)
			continue;

		if (bFound)
			return Fail(svError, "duplicate Vorbis loop tag %s", pszName);

		const char* const pszValue = pszComment + nNameLen + 1;
		const char* const pszEnd = pszComment + nLength;
		const std::from_chars_result result = std::from_chars(pszValue, pszEnd, nValue);

		if (result.ec != std::errc{} || result.ptr != pszEnd)
			return Fail(svError, "Vorbis loop tag %s must be an unsigned frame index", pszName);

		bFound = true;
	}

	return true;
}

bool CSoundSource::OpenVorbis(std::string& svError)
{
	if (m_nFileSize > static_cast<uint64>(LONG_MAX))
		return Fail(svError, "Vorbis source exceeds the seekable Win64 vorbisfile size limit");

	m_pFile->Seek(0, SEEK_SET);
	m_nPosition = 0;

	const OvCallbacks_t callbacks = { &CSoundSource::Vorbis_Read, &CSoundSource::Vorbis_Seek, nullptr, &CSoundSource::Vorbis_Tell };
	const int nStatus = v_ov_open_callbacks(this, &m_Vorbis, nullptr, 0, callbacks);

	if (nStatus != 0)
		return Fail(svError, "Vorbis open failed: %d (Opus and other Ogg codecs are unsupported)", nStatus);

	m_bVorbisOpen = true;

	const uint8* const pFile = m_Vorbis.m_Data;
	const int bSeekable = *reinterpret_cast<const int*>(pFile + OGGVORBISFILE_SEEKABLE_OFFSET);
	const int nLinks = *reinterpret_cast<const int*>(pFile + OGGVORBISFILE_LINKS_OFFSET);

	if (!bSeekable)
		return Fail(svError, "Vorbis source is not seekable");

	if (nLinks != 1)
		return Fail(svError, "chained Vorbis streams are unsupported");

	const int64* const pPcmLengths = *reinterpret_cast<int64* const*>(pFile + OGGVORBISFILE_PCMLENGTHS_OFFSET);
	const VorbisInfo_t* const pInfo = *reinterpret_cast<VorbisInfo_t* const*>(pFile + OGGVORBISFILE_VI_OFFSET);
	const VorbisComment_t* const pComments = *reinterpret_cast<VorbisComment_t* const*>(pFile + OGGVORBISFILE_VC_OFFSET);

	// pcmlengths holds { first granule, length } per link.
	if (!pPcmLengths || !pInfo || !pComments || pPcmLengths[1] <= 0 || pInfo->m_nRate <= 0 || pInfo->m_nChannels <= 0)
		return Fail(svError, "invalid Vorbis stream metadata");

	m_Info.m_bVorbis = true;
	m_Info.m_nRate = static_cast<uint32>(pInfo->m_nRate);
	m_Info.m_nChannels = static_cast<uint32>(pInfo->m_nChannels);
	m_Info.m_nFrames = static_cast<uint64>(pPcmLengths[1]);
	m_Info.m_nBits = 16;

	if (!ValidateInfo(m_Info, svError))
		return false;

	bool bHasStart, bHasEnd, bHasLength;
	uint64 nStart = 0, nEnd = 0, nLength = 0;

	if (!Vorbis_CommentNumber(*pComments, "LOOPSTART", bHasStart, nStart, svError)
		|| !Vorbis_CommentNumber(*pComments, "LOOPEND", bHasEnd, nEnd, svError)
		|| !Vorbis_CommentNumber(*pComments, "LOOPLENGTH", bHasLength, nLength, svError))
	{
		return false;
	}

	if (!bHasStart && !bHasEnd && !bHasLength)
		return true;

	if (!bHasStart || (!bHasEnd && !bHasLength))
		return Fail(svError, "Vorbis loop needs LOOPSTART and LOOPEND or LOOPLENGTH");

	if (bHasLength)
	{
		if (nLength > UINT64_MAX - nStart || (bHasEnd && nEnd != nStart + nLength))
			return Fail(svError, "inconsistent Vorbis loop extent");

		nEnd = nStart + nLength;
	}

	return SetLoop(m_Info, nStart, nEnd, svError); // LOOPEND is exclusive
}

bool CSoundSource::Open(const char* const pszPath, std::string& svError)
{
	if (m_pFile)
		return Fail(svError, "source is already open");

	if (!g_pFullFileSystem)
		return Fail(svError, "the filesystem is not initialized");

	m_pFile = g_pFullFileSystem->OpenEx(pszPath, "rb", 0, "GAME", nullptr);

	if (!m_pFile)
		return Fail(svError, "not found on the GAME search paths");

	m_nFileSize = static_cast<uint64>(Max<int64>(m_pFile->Size(), 0));
	m_nPosition = 0;

	uint8 magic[4];
	if (!ReadAt(0, magic, sizeof(magic), svError))
		return false;

	return Tag(magic, "OggS") ? OpenVorbis(svError) : ParseWave(svError);
}

uint64 CSoundSource::MixerFrames() const
{
	return (m_Info.m_nFrames * SOUND_MIXER_RATE + m_Info.m_nRate / 2) / m_Info.m_nRate;
}

//-----------------------------------------------------------------------------
// Purpose: reads source frames as floats in WAVE channel order
//-----------------------------------------------------------------------------
bool CSoundSource::ReadSourceFrames(const uint64 nFirst, const size_t nCount, std::vector<float>& vecOut, std::string& svError)
{
	if (nFirst > m_Info.m_nFrames || nCount > m_Info.m_nFrames - nFirst)
		return Fail(svError, "source frame request exceeds the end of the file");

	const uint32 nChannels = m_Info.m_nChannels;
	vecOut.resize(nCount * nChannels);

	if (m_Info.m_bVorbis)
	{
		const int nSeek = v_ov_pcm_seek(&m_Vorbis, static_cast<int64>(nFirst));
		if (nSeek != 0)
			return Fail(svError, "Vorbis seek to frame %llu failed: %d", static_cast<unsigned long long>(nFirst), nSeek);

		const size_t nFrameBytes = nChannels * sizeof(int16);
		m_Scratch.resize(SOUND_VORBIS_READ_BYTES);

		for (size_t nDone = 0; nDone < nCount;)
		{
			const int nWant = static_cast<int>(Min<size_t>((nCount - nDone) * nFrameBytes, SOUND_VORBIS_READ_BYTES / nFrameBytes * nFrameBytes));
			int nBitstream = 0;
			const long nGot = v_ov_read(&m_Vorbis, reinterpret_cast<char*>(m_Scratch.data()), nWant, 0, sizeof(int16), 1, &nBitstream);

			if (nGot == VORBIS_OV_HOLE)
				continue;

			if (nGot <= 0 || nGot % nFrameBytes)
				return Fail(svError, "Vorbis decode failed before the declared end: %ld", nGot);

			const int16* const pPcm = reinterpret_cast<const int16*>(m_Scratch.data());
			const size_t nFrames = static_cast<size_t>(nGot) / nFrameBytes;

			// The content set's six channel Oggs are stored in WAVE order (FL FR FC LFE BL BR; the encoder wrote no
			// channel mask), so the planes are interleaved as they come: remapping them as Vorbis I order put the
			// front right signal in the centre slot and the LFE in the rear left slot.
			for (size_t nFrame = 0; nFrame < nFrames; ++nFrame)
			{
				for (uint32 nChannel = 0; nChannel < nChannels; ++nChannel)
				{
					vecOut[(nDone + nFrame) * nChannels + nChannel] = static_cast<float>(pPcm[nFrame * nChannels + nChannel] / PCM16_SCALE);
				}
			}

			nDone += nFrames;
		}

		return true;
	}

	const uint32 nWidth = m_Info.m_nBits / 8;
	m_Scratch.resize(nCount * nChannels * nWidth);

	if (!ReadAt(m_Info.m_nDataOffset + nFirst * nChannels * nWidth, m_Scratch.data(), m_Scratch.size(), svError))
		return false;

	for (size_t i = 0; i < vecOut.size(); ++i)
	{
		const uint8* const p = m_Scratch.data() + i * nWidth;
		double flSample;

		if (m_Info.m_nFormat == WAVE_FORMAT_IEEE_FLOAT_CODE)
		{
			if (nWidth == 4)
			{
				float flValue;
				memcpy(&flValue, p, sizeof(flValue));
				flSample = flValue;
			}
			else
			{
				memcpy(&flSample, p, sizeof(flSample));
			}
		}
		else if (nWidth == 1)
			flSample = (static_cast<int>(*p) - 128) / 128.0;
		else if (nWidth == 2)
			flSample = static_cast<int16>(U16(p)) / PCM16_SCALE;
		else if (nWidth == 3)
		{
			int32 nValue = static_cast<int32>(p[0]) | (static_cast<int32>(p[1]) << 8) | (static_cast<int32>(p[2]) << 16);
			if (nValue & 0x800000)
				nValue -= 0x1000000;
			flSample = nValue / 8388608.0;
		}
		else
			flSample = static_cast<int32>(U32(p)) / 2147483648.0;

		if (!std::isfinite(flSample))
			return Fail(svError, "WAVE contains a non-finite floating-point sample");

		vecOut[i] = static_cast<float>(flSample);
	}

	return true;
}

static int16 ToPcm16(const double flValue)
{
	return static_cast<int16>(std::clamp(std::round(flValue * PCM16_SCALE), PCM16_MIN, PCM16_MAX));
}

//-----------------------------------------------------------------------------
// Purpose: converts to the mixer rate with a Blackman-windowed sinc; the
//          phase is computed from the absolute frame, so separate reads of
//          adjacent ranges join exactly
//-----------------------------------------------------------------------------
bool CSoundSource::ReadMixerFrames(uint64 nFirstFrame, size_t nFrames, int16* pOut, std::string& svError)
{
	const uint32 nChannels = m_Info.m_nChannels;
	const uint32 nRate = m_Info.m_nRate;
	const uint64 nSourceFrames = m_Info.m_nFrames;

	if (nFirstFrame > MixerFrames() || nFrames > MixerFrames() - nFirstFrame)
		return Fail(svError, "mixer frame request exceeds the end of the sound");

	while (nFrames)
	{
		const size_t nBlock = Min(nFrames, SOUND_CONVERT_BLOCK_FRAMES);

		if (nRate == SOUND_MIXER_RATE)
		{
			if (!ReadSourceFrames(nFirstFrame, nBlock, m_SourceFrames, svError))
				return false;

			for (size_t i = 0; i < nBlock * nChannels; ++i)
				*pOut++ = ToPcm16(m_SourceFrames[i]);
		}
		else
		{
			const uint64 nFirstSource = nFirstFrame * nRate / SOUND_MIXER_RATE;
			const uint64 nLastSource = (nFirstFrame + nBlock - 1) * nRate / SOUND_MIXER_RATE;
			const uint64 nBegin = nFirstSource > SOUND_FILTER_RADIUS ? nFirstSource - SOUND_FILTER_RADIUS : 0;
			const uint64 nEnd = Min<uint64>(nSourceFrames, nLastSource + SOUND_FILTER_RADIUS + 2);

			if (!ReadSourceFrames(nBegin, static_cast<size_t>(nEnd - nBegin), m_SourceFrames, svError))
				return false;

			const double flCutoff = Min(1.0, static_cast<double>(SOUND_MIXER_RATE) / nRate);

			// The fraction of an output frame is a multiple of gcd(rate, mixer
			// rate) / mixer rate, so a common rate has few distinct phases
			// (147 for 48 kHz); their weights are computed once per source.
			const uint64 nPhaseStep = std::gcd(static_cast<uint64>(nRate), static_cast<uint64>(SOUND_MIXER_RATE));
			const uint64 nPhases = SOUND_MIXER_RATE / nPhaseStep;
			const bool bTable = nPhases <= SOUND_FILTER_MAX_PHASES;

			if (bTable && m_nWeightRate != nRate)
			{
				m_Weights.resize(static_cast<size_t>(nPhases * SOUND_FILTER_TAPS));

				for (uint64 nPhase = 0; nPhase < nPhases; ++nPhase)
				{
					const double flFraction = static_cast<double>(nPhase * nPhaseStep) / SOUND_MIXER_RATE;

					for (int nTap = -SOUND_FILTER_RADIUS; nTap <= SOUND_FILTER_RADIUS; ++nTap)
						m_Weights[static_cast<size_t>(nPhase * SOUND_FILTER_TAPS + nTap + SOUND_FILTER_RADIUS)] = SoundSource_FilterWeight(nTap - flFraction, flCutoff);
				}

				m_nWeightRate = nRate;
			}

			for (size_t nFrame = 0; nFrame < nBlock; ++nFrame)
			{
				const uint64 nNumerator = (nFirstFrame + nFrame) * nRate;
				const uint64 nCenter = nNumerator / SOUND_MIXER_RATE;
				const uint64 nRemainder = nNumerator % SOUND_MIXER_RATE;
				const double flFraction = static_cast<double>(nRemainder) / SOUND_MIXER_RATE;
				const double* const pWeights = bTable ? &m_Weights[static_cast<size_t>(nRemainder / nPhaseStep * SOUND_FILTER_TAPS)] : nullptr;

				double values[6] = {};
				double flWeightSum = 0.0;

				for (int nTap = -SOUND_FILTER_RADIUS; nTap <= SOUND_FILTER_RADIUS; ++nTap)
				{
					const double flDistance = nTap - flFraction;
					if (std::abs(flDistance) >= SOUND_FILTER_RADIUS)
						continue;

					const double flWeight = pWeights ? pWeights[nTap + SOUND_FILTER_RADIUS] : SoundSource_FilterWeight(flDistance, flCutoff);

					const int64 nIndex = std::clamp<int64>(static_cast<int64>(nCenter) + nTap, 0, static_cast<int64>(nSourceFrames) - 1);
					const float* const pSource = &m_SourceFrames[(static_cast<uint64>(nIndex) - nBegin) * nChannels];

					for (uint32 nChannel = 0; nChannel < nChannels; ++nChannel)
						values[nChannel] += flWeight * pSource[nChannel];

					flWeightSum += flWeight;
				}

				for (uint32 nChannel = 0; nChannel < nChannels; ++nChannel)
				{
					const double flValue = values[nChannel] / flWeightSum;
					if (!std::isfinite(flValue))
						return Fail(svError, "decoded audio contains a non-finite sample");

					*pOut++ = ToPcm16(flValue);
				}
			}
		}

		nFirstFrame += nBlock;
		nFrames -= nBlock;
	}

	return true;
}

ON_DLL_LOAD("filesystem_stdio.dll", VSoundVorbisBindings, [](CModule&)
{
	Module_CheckedRVA(g_FileSystemDll, 0xC6C30, "40 53 48 83 EC 50 48 8B 84 24 80 00 00 00 48 8B DA 0F 10 00").GetPtr(v_ov_open_callbacks);
	Module_CheckedRVA(g_FileSystemDll, 0xC6B10, "40 53 48 83 EC 20 48 8B D9 48 85 C9 0F 84 FC 00 00 00").GetPtr(v_ov_clear);
	Module_CheckedRVA(g_FileSystemDll, 0xC6C80, "40 55 56 41 54 41 57 48 83 EC 78 45 33 FF 4C 8B E2 41 8B EF").GetPtr(v_ov_pcm_seek);
	Module_CheckedRVA(g_FileSystemDll, 0xC7AE0, "48 83 EC 58 33 C0 48 89 44 24 40 48 89 44 24 38 48 8B 84 24").GetPtr(v_ov_read);
	LogFunAdr("ov_open_callbacks", v_ov_open_callbacks);
	LogFunAdr("ov_clear", v_ov_clear);
	LogFunAdr("ov_pcm_seek", v_ov_pcm_seek);
	LogFunAdr("ov_read", v_ov_read);
});
