//=============================================================================//
//
// Purpose: Sound metadata for sounds the shipped 'sound/ogg.acache' does not
//          describe.
//
// The TFO engine plays a sound only through a record of its sound cache
// file: length, channels, loop flag and the first 1024 frames as PCM. It
// streams the rest through the filesystem's Vorbis decoder. A sound without
// a record stays silent, and a record describes the file it was built from
// even when a loose or addon file now replaces it. This lookup builds a
// record for every sound that has no cache record or is replaced by a loose
// or addon file, from the WAV or Ogg file the GAME search paths resolve
// (sound_source.h); its PCM is streamed by sound_stream.h. All other sounds
// keep their cache record. docs/re/rendering_audio.md, section
// "Sound sources".
//
//=============================================================================//
#ifndef SOUND_CACHE_H
#define SOUND_CACHE_H

#include "tier0/platform.h"

//-----------------------------------------------------------------------------
// Purpose: a record of the engine's sound cache (sound/ogg.acache, read by
//          engine.dll+0x47AC0; looked up by engine.dll+0x47D10)
//-----------------------------------------------------------------------------
struct SoundCacheRecord_t
{
	char m_szName[260];         //0x0000 "sound/<path>.ogg"; compared up to the first '.'
	int32 m_nSampleCount;     //0x0104 interleaved samples at 44100 Hz
	float m_flDuration;         //0x0108 seconds
	int32 m_nChannels;        //0x010C 1, 2 or 6
	uint8 m_bLoop;            //0x0110
	uint8 m_Pad111[7];        //0x0111
	uint64 m_nStreamFrame;    //0x0118 first frame streamed after the prefetch
	const int16* m_pPrefetch; //0x0120 the first frames
	int16 m_nPrefetchBytes;   //0x0128
	uint8 m_Pad12A[6];        //0x012A
};
static_assert(sizeof(SoundCacheRecord_t) == 304);
static_assert(offsetof(SoundCacheRecord_t, m_nStreamFrame) == 0x118);
static_assert(offsetof(SoundCacheRecord_t, m_nPrefetchBytes) == 0x128);

// Records the cache file holds at most (the engine reads a fixed 6252072
// byte block: count, padding and this many records).
constexpr int SOUND_CACHE_RECORD_CAPACITY = 20566;

// Values of the cache mode (engine.dll+0x6B8CC4, set by -wav).
constexpr int SOUND_CACHE_MODE_WAV = 0;
constexpr int SOUND_CACHE_MODE_XMA = 1;
constexpr int SOUND_CACHE_MODE_OGG = 2;

// A record the SDK built, with the memory its record points into.
struct SoundCacheEntry_t
{
	SoundCacheRecord_t m_Record = {};
	std::string m_svSource;            // the file decoded, e.g. "sound/x.wav"
	std::vector<int16> m_Prefetch;
	uint64 m_nFrames = 0;            // at 44100 Hz
};

// Builds the entry for one sound path without its extension (no lookup,
// nothing kept). Null with the reason when no playable source exists.
std::shared_ptr<SoundCacheEntry_t> SoundCache_Generate(const std::string& svStem, std::string& svError);

// True when an enabled addon ships the sound (path without extension, as
// above): in its archive, or in its directory under the addons folder. False
// for the game's own sounds, including the mod directory's loose files.
bool SoundCache_IsAddonSound(const std::string& svStem);

// The entry whose record is 'pszRecord', for the stream reads that name it.
std::shared_ptr<const SoundCacheEntry_t> SoundCache_FindStreamEntry(const char* pszRecord);

// Forgets every built record and decision. Only after S_Shutdown, which
// stops all sounds and waits for their stream reads.
void SoundCache_Discard();

// Prints the counts of built records, failed sources and prefetch bytes.
void SoundCache_Report();

#endif // SOUND_CACHE_H
