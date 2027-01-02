//=============================================================================//
//
// Purpose: Sound rebuild and diagnostics.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/threadtools.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "engine/baseclientstate.h"
#include "filesystem/filecache.h"
#include "filesystem/negative_path_cache.h"
#include "engine/filesystem_engine.h"
#include "engine/audio/sound_main_client.h"
#include "engine/audio/sound_audio_file.h"
#include "codecs/sound_cache.h"
#include "codecs/sound_commands.h"
#include "codecs/sound_device.h"
#include "codecs/sound_stream.h"
#include "codecs/sound_source.h"

#include <chrono>

// Frames decoded per probe read, and the default probe window.
constexpr size_t SOUND_PROBE_BLOCK_FRAMES = 4096;
constexpr double SOUND_PROBE_DEFAULT_SECONDS = 4.0;
constexpr uint64 SOUND_PROBE_MIDDLE_WINDOWS = 3;

//-----------------------------------------------------------------------------
// Purpose: S_Shutdown stops every sound and waits for their stream reads
//          (engine.dll+0x480E0), so no record built from the previous files
//          is in use when they are dropped; S_Init and S_LoadSoundCache then
//          bring the sound system and the sound scripts back. S_Shutdown
//          frees the stream buffer and only S_LoadSoundCache allocates the
//          next one: the sound mutex is held from one to the other so the
//          stream worker cannot start a read into the freed buffer.
//-----------------------------------------------------------------------------
static void Sound_Rebuild(const bool bRescanLooseFiles)
{
	// Wait for any queued WT_AsyncCall(S_MixWorker) before locking
	// g_pSoundMutex; S_MixWorker locks g_pSoundMutex (and yields it every N
	// voices), so waiting while holding g_pSoundMutex would deadlock.
	S_WaitAsyncUpdate();

	// After a failed start S_Shutdown would skip the drain and the stream
	// buffer free, and S_Init would leave the sound system off.
	SoundDevice_ResetUnavailable();

	CThreadMutex::Lock(g_pSoundMutex);
	{
		// Drain in-flight SDK stream workers and block re-entrant submissions
		// across the whole S_Shutdown -> S_Init -> S_LoadSoundCache window
		// while the 192 MiB stream buffer is freed.
		SoundStream_ScopedPause streamPause;

		S_Shutdown();
		SoundCache_Discard();

		if (bRescanLooseFiles)
		{
			FileSystem_InvalidateNegativePathCache();

			CModFileCache& cache = ModFileCache();

			if (cache.IsStarted())
			{
				cache.BeginAddonSearchPathUpdate();

				if (!cache.EndAddonSearchPathUpdate())
					Warning(eDLL_T::AUDIO, "Audio: could not rebuild sound\n");
			}
		}

		S_Init();
		v_S_LoadSoundCache();
	}
	CThreadMutex::Unlock(g_pSoundMutex);
}

static void Sound_Rebuild_f(const CCommand& /*args*/)
{
	Sound_Rebuild(true);
	Msg(eDLL_T::AUDIO, "Audio: reloading sound\n");
}

static void Sound_CacheInfo_f(const CCommand& /*args*/)
{
	SoundCache_Report();

	const bool bReady = !*g_pbSoundUnavailable && *g_ppXAudio2 != nullptr;
	const char* const pszCacheFile = *g_ppszSoundCacheFile ? *g_ppszSoundCacheFile : "(no sound cache file)";

	Msg(eDLL_T::AUDIO, "R1Delta audio: native sound aliases %d, sound script crc %08x, %s holds %d of %d records, native audio engine %s\n",
		SoundAlias_GetCount(), SoundAlias_GetScriptCrc(), pszCacheFile, *g_pnSoundCacheRecords, SOUND_CACHE_RECORD_CAPACITY,
		bReady ? "ready" : "NOT ready");
}

//-----------------------------------------------------------------------------
// Purpose: 'delta_audio_probe <path under sound/> [seconds]': builds the
//          record a lookup would build and decodes the start, middle and end
//          the way its stream is read
//-----------------------------------------------------------------------------
static void Sound_Probe_f(const CCommand& args)
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::AUDIO, "usage: delta_audio_probe <wave path under sound/> [seconds]\n");
		return;
	}

	const auto begin = std::chrono::steady_clock::now();

	std::string svStem(args.Arg(1));
	for (char& c : svStem)
		c = c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));

	if (svStem.compare(0, 6, "sound/") != 0)
		svStem.insert(0, "sound/");

	const size_t nDot = svStem.find('.', svStem.rfind('/'));
	if (nDot != std::string::npos)
		svStem.resize(nDot);

	std::string svError;
	const std::shared_ptr<SoundCacheEntry_t> pEntry = SoundCache_Generate(svStem, svError);

	if (!pEntry)
	{
		Msg(eDLL_T::AUDIO, "delta_audio_probe: no record for '%s' (%s)\n", args.Arg(1), svError.c_str());
		return;
	}

	const SoundCacheRecord_t& record = pEntry->m_Record;
	const double flSeconds = args.ArgC() > 2 ? atof(args.Arg(2)) : SOUND_PROBE_DEFAULT_SECONDS;

	Msg(eDLL_T::AUDIO, "delta_audio_probe: %s channels=%d samples=%d duration=%.2fs loop=%d streamFrame=%llu lookup %.2f ms\n",
		record.m_szName, record.m_nChannels, record.m_nSampleCount, record.m_flDuration, record.m_bLoop,
		static_cast<unsigned long long>(record.m_nStreamFrame),
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());

	CSoundSource source;
	if (!source.Open(pEntry->m_svSource.c_str(), svError))
	{
		Msg(eDLL_T::AUDIO, "delta_audio_probe: %s cannot be reopened: %s\n", pEntry->m_svSource.c_str(), svError.c_str());
		return;
	}

	std::vector<int16> vecPcm(SOUND_PROBE_BLOCK_FRAMES * record.m_nChannels);

	const auto ReadRange = [&](const char* const pszLabel, const uint64 nFirstFrame, const uint64 nFrames)
	{
		double flPeak = 0.0, flSum = 0.0;
		std::vector<double> vecChannelSum(record.m_nChannels, 0.0);
		uint64 nSamples = 0;
		const auto start = std::chrono::steady_clock::now();

		for (uint64 nDone = 0; nDone < nFrames;)
		{
			const size_t nCount = static_cast<size_t>(Min<uint64>(SOUND_PROBE_BLOCK_FRAMES, nFrames - nDone));

			if (!source.ReadMixerFrames(nFirstFrame + nDone, nCount, vecPcm.data(), svError))
			{
				Msg(eDLL_T::AUDIO, "delta_audio_probe: %s read failed at frame %llu: %s\n",
					pszLabel, static_cast<unsigned long long>(nFirstFrame + nDone), svError.c_str());
				return;
			}

			for (size_t i = 0; i < nCount * record.m_nChannels; ++i)
			{
				const double flValue = std::abs(vecPcm[i]) / 32768.0;
				flPeak = Max(flPeak, flValue);
				flSum += flValue * flValue;
				vecChannelSum[i % record.m_nChannels] += flValue * flValue;
				++nSamples;
			}

			nDone += nCount;
		}

		// Per channel rms in WAVE order (FL FR FC LFE BL BR for six channels).
		std::string svChannels;
		const double flChannelFrames = static_cast<double>(nSamples / record.m_nChannels);

		for (const double flChannelSum : vecChannelSum)
		{
			char szRms[32];
			snprintf(szRms, sizeof(szRms), "%s%.4f", svChannels.empty() ? "" : " ", flChannelFrames > 0.0 ? std::sqrt(flChannelSum / flChannelFrames) : 0.0);
			svChannels += szRms;
		}

		Msg(eDLL_T::AUDIO, "delta_audio_probe: %s frames=%llu peak=%.3f rms=%.4f channel_rms=[%s] read %.1f ms\n",
			pszLabel, static_cast<unsigned long long>(nSamples / record.m_nChannels), flPeak,
			nSamples ? std::sqrt(flSum / static_cast<double>(nSamples)) : 0.0, svChannels.c_str(),
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	};

	const uint64 nTotal = pEntry->m_nFrames;
	const uint64 nWindow = static_cast<uint64>(Max(flSeconds, 0.0) * SOUND_MIXER_RATE);

	ReadRange("start", 0, Min(nWindow, nTotal));

	if (nTotal > nWindow * SOUND_PROBE_MIDDLE_WINDOWS)
		ReadRange("middle", nTotal / 2, nWindow);

	if (nTotal > nWindow)
		ReadRange("end", nTotal - nWindow, nWindow);
}

static bool s_bPendingAddonSoundRebuild = false;

//-----------------------------------------------------------------------------
// Purpose: rebuilds sounds once the client is disconnected if the addon set
//          changed while a server's sound alias indices were still in use
//-----------------------------------------------------------------------------
static void Sound_OnHostFrame(double)
{
	if (!s_bPendingAddonSoundRebuild)
		return;
	if (!g_pClientState || g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE)
		return;

	s_bPendingAddonSoundRebuild = false;
	Sound_Rebuild(false);
	Msg(eDLL_T::AUDIO, "R1Delta audio: rebuilt sounds for the new addon set\n");
}

//-----------------------------------------------------------------------------
// Purpose: the sound scripts and the generated records describe the addon
//          set they were loaded with; rebuild them for the new one while no
//          server's alias indices are in use
//-----------------------------------------------------------------------------
static void Sound_OnAddonsChanged()
{
	// The first update runs while the engine loads its search paths, before
	// the sound scripts are loaded.
	if (SoundAlias_GetCount() <= 0)
		return;

	if (g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE)
	{
		s_bPendingAddonSoundRebuild = true;
		Warning(eDLL_T::AUDIO, "R1Delta audio: addon search paths changed while connected; sounds keep the previous addon set until the client disconnects\n");
		return;
	}

	Sound_Rebuild(false);
	Msg(eDLL_T::AUDIO, "R1Delta audio: rebuilt sounds for the new addon set\n");
}

static void SoundCommands_OnHostInit()
{
	new ConCommand("delta_audio_rebuild", &Sound_Rebuild_f,
		"Stop/drain audio, discard generated metadata, and reload game_sounds manifests. No wav.acache required.", FCVAR_NONE);
	new ConCommand("delta_audio_cache_info", &Sound_CacheInfo_f,
		"Report generated audio metadata and bounded prefetch memory.", FCVAR_NONE);
	new ConCommand("delta_audio_probe", &Sound_Probe_f,
		"Decode a sound path the way generated records are streamed and report peak/rms (works without an audio device).", FCVAR_NONE);
}

void SoundCommands_Init()
{
	Host_AddInitCallback(&SoundCommands_OnHostInit);
	Host_AddFrameCallback(&Sound_OnHostFrame);
	FileSystem_AddAddonsChangedCallback(&Sound_OnAddonsChanged);
}
