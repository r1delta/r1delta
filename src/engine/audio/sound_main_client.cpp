//=============================================================================//
//
// Purpose: Native sound startup/shutdown and dedicated '-nosound' guards.
//          See docs/re/dedicated_host.md E12 and docs/re/rendering_audio.md.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/audio/sound_audio_file.h"
#include "engine/audio/sound_main_client.h"
#include "codecs/sound_cache.h"
#include "codecs/sound_stream.h"
#include "tier0/threadtools.h"
#include "game/client/r1/sound_internal.h"
#include "icliententity.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>


// The native entry belongs to client audio even when the dedicated runtime
// invokes it. All engine load callbacks finish before this detour attaches.
void S_Init()
{
	v_S_Init();
	MilesAudio_Init();

	if (!IsDedicated() || SoundAlias_GetCount() != 0)
		return;

	S_LoadGameSoundManifest();
	if (SoundAlias_GetCount() <= 0)
		Warning(eDLL_T::AUDIO, "No sound aliases loaded from 'scripts/game_sounds_manifest.txt'; native server sounds are dropped\n");
}

DECLARE_HOOK(S_Init, "engine.dll + 0x4A8A0 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D A8 18", &v_S_Init, &S_Init);

// The TFO S_Shutdown entry also shuts down Bink video services. Dedicated
// startup does not create that service; retain the native null-service guard.
static void** g_ppBikVideoServices = nullptr;

ON_DLL_LOAD("engine.dll", VSoundDedicatedVideoBindings, [](CModule&)
{
	g_ppBikVideoServices = g_EngineDll.Offset(0x22FB6C8).RCast<void**>();
	LogVarAdr("g_ppBikVideoServices", g_ppBikVideoServices);
});

void S_WaitAsyncUpdate()
{
	if (!IsDedicated() && v_S_WaitAsyncUpdate)
		v_S_WaitAsyncUpdate();
}

void S_Shutdown()
{
	MilesAudio_Shutdown();
	if (IsDedicated() && !*g_ppBikVideoServices)
		return;
	S_WaitAsyncUpdate();
	v_S_Shutdown();
}

DECLARE_HOOK(VideoServices_Shutdown, "engine.dll + 0x4FB70 : 40 53 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 8D 1D 6A FA 2D 02",
	&v_S_Shutdown, &S_Shutdown);
///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSoundCacheBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_EngineDll, 0x4A830, "48 83 EC 28 8B 05 ?? ?? ?? ?? 85 C0 74 05 83 F8 02 75 12").GetPtr(v_S_LoadSoundCache);
	Module_CheckedRVA(g_EngineDll, 0x49420, "48 83 EC 28 80 3D 57 B8 E8 01 00 74 15 8B 15 61 FC E8 01 33 C9 FF 15 4D C8 48 00").GetPtr(v_S_WaitAsyncUpdate);
	g_pnSoundCacheMode = g_EngineDll.Offset(0x6B8CC4).RCast<const int*>();
	g_ppszSoundCacheFile = g_EngineDll.Offset(0x6BDA18).RCast<const char* const*>();
	g_pnSoundCacheRecords = g_EngineDll.Offset(0x18CCFF0).RCast<const int*>();
	g_pnSoundPrefetchFrames = g_EngineDll.Offset(0x6B8CC0).RCast<const int*>();
	g_ppXAudio2 = g_EngineDll.Offset(0x1ED4A70).RCast<void**>();
	g_pbSoundUnavailable = g_EngineDll.Offset(0x1ED4C81).RCast<bool*>();
	g_pSoundMutex = g_EngineDll.Offset(0x232F5F0).RCast<CThreadMutex*>();
	g_pStreamSlotTable = g_EngineDll.Offset(0x1ECD620).RCast<void*>();
	g_ppStreamBuffer = g_EngineDll.Offset(0x1ED4628).RCast<void**>();
	LogFunAdr("S_Shutdown", v_S_Shutdown);
	LogFunAdr("S_LoadSoundCache", v_S_LoadSoundCache);
	LogFunAdr("S_WaitAsyncUpdate", v_S_WaitAsyncUpdate);
	LogVarAdr("g_pnSoundCacheMode", g_pnSoundCacheMode);
	LogVarAdr("g_ppszSoundCacheFile", g_ppszSoundCacheFile);
	LogVarAdr("g_pnSoundCacheRecords", g_pnSoundCacheRecords);
	LogVarAdr("g_pnSoundPrefetchFrames", g_pnSoundPrefetchFrames);
	LogVarAdr("g_ppXAudio2", g_ppXAudio2);
	LogVarAdr("g_pbSoundUnavailable", g_pbSoundUnavailable);
	LogVarAdr("g_pSoundMutex", g_pSoundMutex);
	LogVarAdr("g_pStreamSlotTable", g_pStreamSlotTable);
	LogVarAdr("g_ppStreamBuffer", g_ppStreamBuffer);
});
static __m128(*v_S_GetMasterVolume)();

ON_DLL_LOAD_CLIENT("engine.dll", VSoundMilesGainBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x49B40, "48 83 EC 28 80 3D 8D 56 69 00 00 48 8B 05 FE 46 67 00 8B 48 64 75 0C").GetPtr(v_S_GetMasterVolume);
});

float SoundMiles_GetMasterVolume()
{
	return !IsDedicated() && v_S_GetMasterVolume ? _mm_cvtss_f32(v_S_GetMasterVolume()) : 0.0f;
}

float SoundMiles_GetChannelVolume(const SoundMilesChannel_t channel)
{
	static const char* const names[SOUND_MILES_CHANNEL_COUNT] = {
		nullptr, nullptr, "sound_volume_music_game",
		"sound_volume_music_lobby", "sound_volume_voice"
	};
	static ConVar* vars[SOUND_MILES_CHANNEL_COUNT]{};
	if (!names[channel])
		return 1.0f;
	ConVar*& var = vars[channel];
	if (!var)
	{
		var = g_pCVar->FindVar(names[channel]);
		if (!var)
			Error(eDLL_T::AUDIO, SDK_FATAL_EXIT_CODE, "Native audio ConVar '%s' is missing\n", names[channel]);
	}
	const float volume = std::clamp(var->GetFloat(), 0.0f, 1.0f);
	if (volume <= 0.0f || volume >= 1.0f)
		return volume;
	static ConVar* const minDb = g_pCVar->FindVar("sound_min_db");
	if (!minDb)
		Error(eDLL_T::AUDIO, SDK_FATAL_EXIT_CODE, "Native audio ConVar 'sound_min_db' is missing\n");
	return powf(10.0f, -0.05f * minDb->GetFloat() * (volume - 1.0f));
}

bool SoundMiles_GetEntityOrigin(const int32 nEntity, Vector& origin)
{
	if (IsDedicated() || nEntity <= 0)
		return false;
	void* const pEntityList = *g_EngineDll.Offset(0x1ED9148).RCast<void**>();
	if (!pEntityList)
		return false;
	using GetClientEntityFn = IClientEntity*(*)(void*, int32);
	const auto pGetEntity = reinterpret_cast<GetClientEntityFn>((*static_cast<void***>(pEntityList))[3]);
	IClientEntity* const pEntity = pGetEntity(pEntityList, nEntity);
	if (!pEntity)
		return false;
	origin = pEntity->GetAbsOrigin();
	return origin.IsValid();
}

// Bank event names hash with '.' folded to '_'; aliases keep their '.', and
// their hash is the same as the event name the server hashed.
static const char* SoundMiles_FindFallbackAlias(const SoundId_t soundId)
{
	static std::unordered_map<SoundId_t, int> s_Aliases;
	static int s_nAliases = -1;
	static uint32 s_nCrc = 0;
	const int nAliases = SoundAlias_GetCount();
	if (nAliases != s_nAliases || SoundAlias_GetScriptCrc() != s_nCrc)
	{
		s_Aliases.clear();
		s_Aliases.reserve(std::max(nAliases, 0));
		for (int i = 0; i < nAliases; ++i)
			if (const char* const pszName = SoundAlias_GetAliasName(i))
				s_Aliases.emplace(SoundId_GenerateIdFromName(pszName), i);
		s_nAliases = nAliases;
		s_nCrc = SoundAlias_GetScriptCrc();
	}
	const auto found = s_Aliases.find(soundId);
	return found == s_Aliases.end() ? nullptr : SoundAlias_GetAliasName(found->second);
}

// The client's named entries below take the alias path for a name no enabled
// bank has; none of the native implementations reads its interface pointer.
using ClientEmitSoundFn = __m128(*)(void*, const char*, uint32, const Vector*, const Vector*, float, float);
using ClientStopSoundFn = uintp(*)(void*, const char*, uint32);
using ClientStopSoundAtPositionFn = uintp(*)(void*, const char*, const Vector*);

void SoundMiles_EmitFallback(const SoundId_t soundId, const int32 nEntity, const Vector* const pOrigin, const float flSeek)
{
	const char* const pszAlias = SoundMiles_FindFallbackAlias(soundId);
	if (!pszAlias)
		return;
	// The native client emit reads both vectors unconditionally (a null one faulted at engine
	// 0x51705): an entity event without a position starts at the entity's origin.
	Vector origin(0, 0, 0);
	if (pOrigin)
		origin = *pOrigin;
	else
		SoundMiles_GetEntityOrigin(nEntity, origin);
	const Vector velocity(0, 0, 0);
	// A negative seek is the server's start delay, which the native client emit has no form for.
	g_EngineDll.Offset(0x49450).RCast<ClientEmitSoundFn>()(nullptr, pszAlias, static_cast<uint32>(nEntity), &origin, &velocity,
		std::max(flSeek, 0.0f), 0.0f);
}

void SoundMiles_StopFallback(const SoundId_t soundId, const int32 nEntity)
{
	if (const char* const pszAlias = SoundMiles_FindFallbackAlias(soundId))
		g_EngineDll.Offset(0x49510).RCast<ClientStopSoundFn>()(nullptr, pszAlias, static_cast<uint32>(nEntity));
}

void SoundMiles_StopFallbackAtPosition(const SoundId_t soundId, const Vector& origin)
{
	if (const char* const pszAlias = SoundMiles_FindFallbackAlias(soundId))
		g_EngineDll.Offset(0x49540).RCast<ClientStopSoundAtPositionFn>()(nullptr, pszAlias, &origin);
}

DECLARE_HOOK(ISoundC002_EmitSound, "engine.dll + 0x49450 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30",
	[](auto& hook, void* pThis, const char* pszName, uint32 nEntity, const Vector* pOrigin, const Vector* pVelocity, float flSeek, float flFade) -> __m128
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			MilesAudio_Emit(pEvent->m_nSoundId, nEntity, pOrigin, flSeek);
			return _mm_set_ss(pEvent->m_flDuration);
		}
		return hook.Original(pThis, pszName, nEntity, pOrigin, pVelocity, flSeek, flFade);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(S_PlayUISound, "engine.dll + 0x531B0 : 40 57 48 83 EC 40 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 50",
	[](auto& hook, const char* pszName) -> void
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
			MilesAudio_Emit(pEvent->m_nSoundId, 0, nullptr);
		else
			hook.Original(pszName);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(ISoundC002_StopSound, "engine.dll + 0x49510 : 40 53 48 83 EC 20 48 8B CA 41 8B D8 E8 7F D3 FF FF 48 85 C0",
	[](auto& hook, void* pThis, const char* pszName, uint32 nEntity) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			MilesAudio_Stop(pEvent->m_nSoundId, nEntity);
			return 1;
		}
		return hook.Original(pThis, pszName, nEntity);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(ISoundC002_StopSoundAtPosition, "engine.dll + 0x49540 : 40 53 48 83 EC 20 48 8B CA 49 8B D8 E8 4F D3 FF FF 48 85 C0",
	[](auto& hook, void* pThis, const char* pszName, const Vector* pOrigin) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			if (pOrigin)
				MilesAudio_StopAtPosition(pEvent->m_nSoundId, *pOrigin);
			return 1;
		}
		return hook.Original(pThis, pszName, pOrigin);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(ISoundC002_FadeOutSound, "engine.dll + 0x49580 : 40 53 48 83 EC 20 48 8B CA 41 8B D8 E8 0F D3 FF FF 48 85 C0",
	[](auto& hook, void* pThis, const char* pszName, uint32 nEntity, float flFade) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			MilesAudio_Stop(pEvent->m_nSoundId, nEntity);
			return 1;
		}
		return hook.Original(pThis, pszName, nEntity, flFade);
	}, [] { return !IsDedicated(); });



DECLARE_HOOK(S_StopEntitySounds, "engine.dll + 0x4A630 : 48 8B C4 57 41 56 41 57 48 83 EC 60 48 C7 40 A8 FE FF FF FF 48 89 58 08",
	[](auto& hook, uint32 nEntity) -> void
	{
		MilesAudio_Stop(0, nEntity);
		hook.Original(nEntity);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(ISoundC002_IsSoundEnabled, "engine.dll + 0x495B0 : 48 83 EC 28 48 8B CA E8 E4 D2 FF FF 48 85 C0 0F 95 C0 48 83 C4 28 C3",
	[](auto& hook, void* pThis, const char* pszName) -> bool
	{
		return MilesAudio_FindEvent(pszName) || hook.Original(pThis, pszName);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(ISoundC002_GetSoundRadius, "engine.dll + 0x495D0 : 48 83 EC 28 48 8B CA E8 C4 D2 FF FF 48 85 C0 75 08 0F 57 C0",
	[](auto& hook, void* pThis, const char* pszName) -> float
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
			return pEvent->m_flRadius > 0.0f ? pEvent->m_flRadius : 0.0f;
		return hook.Original(pThis, pszName);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(S_SoundDuration, "engine.dll + 0x492A0 : 48 83 EC 28 80 3D D6 B9 E8 01 00 74 08 0F 57 C0 48 83 C4 28 C3",
	[](auto& hook, const char* pszName) -> float
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
			return pEvent->m_flDuration;
		return hook.Original(pszName);
	}, [] { return !IsDedicated(); });
DECLARE_HOOK(S_StopAllSounds, "engine.dll + 0x4A2D0 : 48 8B C4 57 41 56 41 57 48 83 EC 50 48 C7 40 B8 FE FF FF FF 48 89 58 10",
	[](auto& hook) -> void
	{
		MilesAudio_StopAll();
		hook.Original();
	}, [] { return !IsDedicated(); });

// S_Update copies 48 bytes: origin and the three tightly packed camera axes.
// The 16-byte copy boundaries are not Vector boundaries (forward is +12).
DECLARE_HOOK(S_Update, "engine.dll + 0x4F720 : 48 8B C4 88 48 08 48 81 EC C8 00 00 00 48 83 3D 3B 53 E8 01 00",
	[](auto& hook, bool bSynchronous) -> void
{
	// S_DrainAndFree calls S_Update(true) to finish fading voices during
	// shutdown; drop any re-entrant async S_Update(false) while paused so no
	// new WT_AsyncCall(S_MixWorker) can be queued against a torn-down buffer.
	if (!bSynchronous && SoundStream_IsPaused())
		return;

	const Vector* pOrigin = g_EngineDll.Offset(0x23225A0).RCast<const Vector*>();
	MilesAudio_SetListener(pOrigin[0], pOrigin[1], pOrigin[3]);
	hook.Original(bSynchronous);
}, [] { return !IsDedicated(); });

// S_DrainAndFree stops sounds, spins on slot state/refcounts, then deletes the
// 192 MiB stream buffer without nulling g_ppStreamBuffer or clearing the 512
// slot entries. Drain SDK workers first and zero the table right after free so
// nothing can submit into or read from a dangling buffer before S_LoadSoundCache.
DECLARE_HOOK(S_DrainAndFree, "engine.dll + 0x480E0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 E8 DC 21 00 00",
	[](auto& hook) -> void
{
	SoundStream_ScopedPause streamPause;
	hook.Original();

	if (*g_pnSoundCacheMode == SOUND_CACHE_MODE_WAV || *g_pnSoundCacheMode == SOUND_CACHE_MODE_OGG)
		memset(g_pStreamSlotTable, 0, SOUND_STREAM_TABLE_BYTES);
}, [] { return !IsDedicated(); });

// Reject both stock and SDK stream submissions while teardown/rebuild is
// active or the stream buffer has been freed.
DECLARE_HOOK(S_StreamSubmit, "engine.dll + 0x48520 : 48 8B C4 44 89 40 18 89 50 10 48 89 48 08 55 53",
	[](auto& hook, void* pRecord, int nChunk, int nStartFrame) -> void
{
	if (SoundStream_IsPaused() || !g_ppStreamBuffer || !*g_ppStreamBuffer)
		return;

	hook.Original(pRecord, nChunk, nStartFrame);
}, [] { return !IsDedicated(); });

// The engine's sound_reload_aliases path resets the stream buffer without
// joining the async mix worker or holding g_pSoundMutex.
DECLARE_HOOK(S_ResetStreamBuffer, "engine.dll + 0x48E60 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 E8 5C 14 00 00",
	[](auto& hook) -> void
{
	S_WaitAsyncUpdate();
	CThreadMutex::Lock(g_pSoundMutex);
	{
		SoundStream_ScopedPause streamPause;
		hook.Original();
	}
	CThreadMutex::Unlock(g_pSoundMutex);
}, [] { return !IsDedicated(); });
