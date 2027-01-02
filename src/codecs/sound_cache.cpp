//=============================================================================//
//
// Purpose: Sound metadata for sounds the engine's cache file does not
//          describe.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/filecache.h"
#include "filesystem/vpkmount.h"
#include "filesystem/addons.h"
#include "codecs/sound_cache.h"
#include "codecs/sound_commands.h"
#include "codecs/sound_stream.h"
#include "codecs/sound_device.h"
#include "codecs/sound_source.h"
#include "engine/audio/sound_main_client.h"

// Where a GAME path resolves, in the order the SDK's filesystem looks.
enum class SoundFileTier_t
{
	LOOSE,  // the mod directory or an addon directory
	ADDON,  // an addon VPK
	OTHER,  // the game's own search paths and the base VPKs
};

// What a lookup of one sound path resolved to.
enum class SoundDecision_t
{
	CACHE_FILE, // the engine's record
	GENERATED,  // the SDK's record
	FAILED,     // no record; the warning was printed
};

struct SoundLookup_t
{
	SoundDecision_t m_Decision;
	std::shared_ptr<SoundCacheEntry_t> m_pEntry;
};

static std::mutex s_SoundCacheMutex;
// Keyed by the lowercase path without extension, with '/' separators.
static std::unordered_map<std::string, SoundLookup_t> s_Lookups;
// The built entries by the address of their record.
static std::unordered_map<const void*, std::shared_ptr<SoundCacheEntry_t>> s_Streams;

//-----------------------------------------------------------------------------
// Purpose: the path without extension the engine compares (everything up
//          to the first '.' of the file name), with '/' separators
//-----------------------------------------------------------------------------
static std::string SoundCache_Stem(const char* const pszWave)
{
	std::string svStem(pszWave);

	for (char& c : svStem)
	{
		if (c == '\\')
			c = '/';
	}

	const size_t nSeparator = svStem.rfind('/');
	const size_t nDot = svStem.find('.', nSeparator == std::string::npos ? 0 : nSeparator);

	if (nDot != std::string::npos)
		svStem.resize(nDot);

	return svStem;
}

static std::string SoundCache_Key(std::string svStem)
{
	for (char& c : svStem)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	return svStem;
}

static SoundFileTier_t SoundCache_Tier(const std::string& svPath)
{
	CModFileCache& cache = ModFileCache();

	if (cache.IsStarted())
	{
		char szNormalized[MODFILE_MAX_PATH];
		const size_t nLength = CModFileCache::NormalizePath(svPath.c_str(), szNormalized, sizeof(szNormalized));
		char szResolved[MAX_PATH];

		if (nLength && cache.Resolve(std::string_view(szNormalized, nLength), szResolved, sizeof(szResolved)))
			return SoundFileTier_t::LOOSE;
	}

	uint64 nSize;
	if (VPKMount_GetAddonFileSize(svPath.c_str(), nSize))
		return SoundFileTier_t::ADDON;

	return SoundFileTier_t::OTHER;
}

static bool SoundCache_Exists(const std::string& svPath)
{
	return g_pFullFileSystem->FileExists(svPath.c_str(), "GAME");
}

//-----------------------------------------------------------------------------
// Purpose: true when a loose or addon file replaces the sound; its cache
//          record then describes a file the stream would not read
//-----------------------------------------------------------------------------
static bool SoundCache_IsReplaced(const std::string& svStem)
{
	return SoundCache_Tier(svStem + ".ogg") != SoundFileTier_t::OTHER
		|| SoundCache_Tier(svStem + ".wav") != SoundFileTier_t::OTHER;
}

static std::string SoundCache_PathKey(std::string svPath)
{
	for (char& c : svPath)
		c = c == '/' ? '\\' : static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return svPath;
}

bool SoundCache_IsAddonSound(const std::string& svStem)
{
	CModFileCache& cache = ModFileCache();
	const std::string svAddons = SoundCache_PathKey(Addons_GetDirectory());

	for (const char* const pszExtension : { ".ogg", ".wav" })
	{
		const std::string svPath = svStem + pszExtension;
		uint64 nSize;

		if (VPKMount_GetAddonFileSize(svPath.c_str(), nSize))
			return true;

		if (!cache.IsStarted() || svAddons.empty())
			continue;

		// A loose override is the addon's when it lies in an addon directory
		// (the platform layer resolves in the same scope).
		char szNormalized[MODFILE_MAX_PATH];
		const size_t nLength = CModFileCache::NormalizePath(svPath.c_str(), szNormalized, sizeof(szNormalized));
		char szResolved[MAX_PATH];

		if (!nLength || !cache.Resolve(std::string_view(szNormalized, nLength), szResolved, sizeof(szResolved), ModFileScope_t::OVERRIDES))
			continue;

		const std::string svResolved = SoundCache_PathKey(szResolved);

		if (svResolved.size() > svAddons.size() && svResolved.compare(0, svAddons.size(), svAddons) == 0
			&& svResolved[svAddons.size()] == '\\')
			return true;
	}

	return false;
}

std::shared_ptr<SoundCacheEntry_t> SoundCache_Generate(const std::string& svStem, std::string& svError)
{
	if (!g_pFullFileSystem)
	{
		svError = "the filesystem is not initialized";
		return nullptr;
	}

	const std::string svOgg = svStem + ".ogg";
	const std::string svWave = svStem + ".wav";
	const bool bOgg = SoundCache_Exists(svOgg);
	const bool bWave = SoundCache_Exists(svWave);

	if (!bOgg && !bWave)
	{
		svError = "neither WAV nor Ogg exists on the GAME search paths";
		return nullptr;
	}

	// An Ogg wins a tie; a WAV in a place the filesystem looks at first
	// replaces it.
	const bool bUseOgg = bOgg && (!bWave || SoundCache_Tier(svOgg) <= SoundCache_Tier(svWave));

	std::shared_ptr<SoundCacheEntry_t> pEntry = std::make_shared<SoundCacheEntry_t>();
	pEntry->m_svSource = bUseOgg ? svOgg : svWave;

	if (pEntry->m_svSource.size() >= sizeof(SoundCacheRecord_t::m_szName))
	{
		svError = "sound path exceeds the engine's 260-byte record name";
		return nullptr;
	}

	CSoundSource source;
	if (!source.Open(pEntry->m_svSource.c_str(), svError))
		return nullptr;

	SoundSourceInfo_t info = source.Info();

	// An Ogg converted from a looping WAV keeps the WAV's loop when it has
	// no loop tags of its own and matches it.
	if (info.m_bVorbis && !info.m_bLoopSpecified && bWave)
	{
		CSoundSource wave;
		if (!wave.Open(svWave.c_str(), svError))
			return nullptr;

		const SoundSourceInfo_t& waveInfo = wave.Info();

		if (waveInfo.m_bLoop)
		{
			if (waveInfo.m_nFrames != info.m_nFrames || waveInfo.m_nRate != info.m_nRate || waveInfo.m_nChannels != info.m_nChannels)
			{
				svError = "Ogg lacks loop tags and does not match the corresponding looping WAV; add Vorbis loop tags";
				return nullptr;
			}

			info.m_bLoop = true;
		}
	}

	const uint64 nFrames = source.MixerFrames();
	const uint64 nPrefetchFrames = Min<uint64>(nFrames, static_cast<uint64>(*g_pnSoundPrefetchFrames));

	pEntry->m_nFrames = nFrames;
	pEntry->m_Prefetch.resize(static_cast<size_t>(nPrefetchFrames * info.m_nChannels));

	if (!source.ReadMixerFrames(0, static_cast<size_t>(nPrefetchFrames), pEntry->m_Prefetch.data(), svError))
		return nullptr;

	// The same field values sound/ogg.acache holds for its records.
	SoundCacheRecord_t& record = pEntry->m_Record;
	memcpy(record.m_szName, pEntry->m_svSource.c_str(), pEntry->m_svSource.size() + 1);
	record.m_nSampleCount = static_cast<int32>(nFrames * info.m_nChannels);
	record.m_flDuration = static_cast<float>(static_cast<double>(nFrames) / SOUND_MIXER_RATE);
	record.m_nChannels = static_cast<int32>(info.m_nChannels);
	record.m_bLoop = info.m_bLoop ? 1 : 0;
	record.m_nStreamFrame = nPrefetchFrames;
	record.m_pPrefetch = pEntry->m_Prefetch.data();
	record.m_nPrefetchBytes = static_cast<int16>(pEntry->m_Prefetch.size() * sizeof(int16));

	return pEntry;
}

//-----------------------------------------------------------------------------
// Purpose: S_FindCacheRecord. Every sound start, duration query and the
//          precache pass look a sound up here.
//-----------------------------------------------------------------------------
static uint64 s_uCacheGeneration = 0;
DECLARE_HOOK(S_FindCacheRecord, "engine.dll + 0x47D10 : 40 53 57 48 81 EC 68 03 00 00 8B 05 ?? ?? ?? ?? 48 8B D9 BF 04 01 00 00",
	[](auto& hook, const char* const pszWave) -> SoundCacheRecord_t*
{
	if (SoundStream_IsPaused())
		return nullptr;

	if (!pszWave || *g_pnSoundCacheMode != SOUND_CACHE_MODE_OGG)
		return hook.Original(pszWave);

	const std::string svStem = SoundCache_Stem(pszWave);
	const std::string svKey = SoundCache_Key(svStem);
	uint64 uGeneration = 0;

	{
		std::lock_guard<std::mutex> lock(s_SoundCacheMutex);
		uGeneration = s_uCacheGeneration;
		const auto it = s_Lookups.find(svKey);

		if (it != s_Lookups.end())
		{
			switch (it->second.m_Decision)
			{
			case SoundDecision_t::CACHE_FILE: return hook.Original(pszWave);
			case SoundDecision_t::GENERATED: return &it->second.m_pEntry->m_Record;
			case SoundDecision_t::FAILED: return nullptr;
			}
		}
	}

	SoundCacheRecord_t* const pCacheRecord = hook.Original(pszWave);
	SoundLookup_t lookup = { SoundDecision_t::CACHE_FILE, nullptr };

	if (!pCacheRecord || SoundCache_IsReplaced(svStem))
	{
		std::string svError;
		lookup.m_pEntry = SoundCache_Generate(svStem, svError);
		lookup.m_Decision = lookup.m_pEntry ? SoundDecision_t::GENERATED : SoundDecision_t::FAILED;

		if (!lookup.m_pEntry)
			Warning(eDLL_T::AUDIO, "R1Delta audio metadata '%s': %s\n", pszWave, svError.c_str());
	}

	std::lock_guard<std::mutex> lock(s_SoundCacheMutex);
	// A concurrent or re-entrant discard/rebuild invalidated what we just
	// generated; drop it instead of repopulating the freshly cleared maps.
	if (s_uCacheGeneration != uGeneration || SoundStream_IsPaused())
		return nullptr;

	const auto [it, bInserted] = s_Lookups.emplace(svKey, lookup);

	if (bInserted && it->second.m_pEntry)
		s_Streams.emplace(&it->second.m_pEntry->m_Record, it->second.m_pEntry);

	switch (it->second.m_Decision)
	{
	case SoundDecision_t::GENERATED: return &it->second.m_pEntry->m_Record;
	case SoundDecision_t::CACHE_FILE: return pCacheRecord;
	default: return nullptr;
	}
}, [] { return !IsDedicated(); });

std::shared_ptr<const SoundCacheEntry_t> SoundCache_FindStreamEntry(const char* const pszRecord)
{
	std::lock_guard<std::mutex> lock(s_SoundCacheMutex);

	if (s_Streams.empty())
		return nullptr;

	const auto it = s_Streams.find(pszRecord);
	return it != s_Streams.end() ? it->second : nullptr;
}

void SoundCache_Discard()
{
	std::lock_guard<std::mutex> lock(s_SoundCacheMutex);
	++s_uCacheGeneration;
	s_Lookups.clear();
	s_Streams.clear();
}

void SoundCache_Report()
{
	size_t nGenerated = 0;
	size_t nFailed = 0;
	size_t nPrefetchBytes = 0;
	{
		std::lock_guard<std::mutex> lock(s_SoundCacheMutex);

		for (const auto& [svKey, lookup] : s_Lookups)
		{
			if (lookup.m_Decision == SoundDecision_t::FAILED)
				++nFailed;
			else if (lookup.m_pEntry)
			{
				++nGenerated;
				nPrefetchBytes += lookup.m_pEntry->m_Prefetch.size() * sizeof(int16);
			}
		}
	}

	Msg(eDLL_T::AUDIO, "R1Delta audio: %zu generated records, %zu failed sources, %zu prefetch bytes; no decoded-track cache\n",
		nGenerated, nFailed, nPrefetchBytes);
}




ON_DLL_LOAD_CLIENT("engine.dll", VSoundCachePatches, [](CModule&)
{
	SoundCommands_Init();
	SoundDevice_Init();
});
