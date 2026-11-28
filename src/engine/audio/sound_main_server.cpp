//=============================================================================//
//
// Purpose: What the server needs to know about a sound alias, and a delayed
//          start for the next sound it emits (see sound_main_server.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/audio/sound_main_server.h"
#include "engine/audio/sound_audio_file.h"
#include "codecs/sound_cache.h"
#include "game/client/r1/sound_internal.h"
#include "game/server/usermessages.h"
#include "irecipientfilter.h"

#include <unordered_map>

// Alias record (512 bytes, engine/audio/sound_audio_file.cpp): number of variations and
// their indexes into the variation table.
constexpr size_t SOUNDALIAS_VARIATION_COUNT = 266;   // uint8
constexpr size_t SOUNDALIAS_VARIATION_INDEXES = 400; // int32 x 16

// Variation record (400 bytes): the interned name of its first wave
// ("sound/<path without extension>", lowercase), the number of waves, and the
// pitch range in percent the client rolls from (0 when the alias names none).
constexpr size_t SOUNDALIAS_VARIATION_RECORD_BYTES = 400;
constexpr size_t SOUNDALIAS_VARIATION_WAVE_NAME = 0;       // const char*
constexpr size_t SOUNDALIAS_VARIATION_WAVE_COUNT = 272;    // uint8
constexpr size_t SOUNDALIAS_VARIATION_PITCH_MIN = 273;     // uint8
constexpr size_t SOUNDALIAS_VARIATION_PITCH_MAX = 274;     // uint8
constexpr float SOUNDALIAS_PITCH_UNITY = 100.0f;

struct AliasPlayTime_t
{
	SoundAliasTime_t m_eResult;
	float m_flSeconds;
};

// By lowercase alias name, valid for the sound scripts that were loaded when
// the entries were made. Server main thread only.
static std::unordered_map<std::string, AliasPlayTime_t> s_PlayTimes;
static uint32 s_nPlayTimeCrc = 0;
static int s_nPlayTimeAliases = 0;

// Seconds the next emit starts late; see SoundAlias_SetEmitDelay.
static float s_flEmitDelay = 0.0f;

static AliasPlayTime_t SoundAlias_ReadPlayTime(const char* const pszAlias)
{
	const uint8* const pAlias = reinterpret_cast<const uint8*>(SoundAlias_Find(pszAlias));

	if (!pAlias)
		return { SoundAliasTime_t::NO_ALIAS, 0.0f };

	if (!pAlias[SOUNDALIAS_VARIATION_COUNT])
	{
		Warning(eDLL_T::AUDIO, "Sound alias '%s' has no wave; its length is unknown\n", pszAlias);
		return { SoundAliasTime_t::UNREADABLE, 0.0f };
	}

	const int nVariation = *reinterpret_cast<const int*>(pAlias + SOUNDALIAS_VARIATION_INDEXES);

	if (nVariation < 0 || nVariation >= SoundAlias_GetVariationCount())
	{
		Warning(eDLL_T::AUDIO, "Sound alias '%s' names variation %d of %d\n", pszAlias, nVariation, SoundAlias_GetVariationCount());
		return { SoundAliasTime_t::UNREADABLE, 0.0f };
	}

	const uint8* const pVariation = SoundAlias_GetVariationRecords() + static_cast<size_t>(nVariation) * SOUNDALIAS_VARIATION_RECORD_BYTES;
	const char* const pszStem = *reinterpret_cast<const char* const*>(pVariation + SOUNDALIAS_VARIATION_WAVE_NAME);

	if (!pVariation[SOUNDALIAS_VARIATION_WAVE_COUNT] || !pszStem)
	{
		Warning(eDLL_T::AUDIO, "Sound alias '%s' has no wave; its length is unknown\n", pszAlias);
		return { SoundAliasTime_t::UNREADABLE, 0.0f };
	}

	std::string svError;
	const std::shared_ptr<SoundCacheEntry_t> pEntry = SoundCache_Generate(pszStem, svError);

	if (!pEntry)
	{
		Warning(eDLL_T::AUDIO, "Sound alias '%s': cannot read the length of '%s': %s\n", pszAlias, pszStem, svError.c_str());
		return { SoundAliasTime_t::UNREADABLE, 0.0f };
	}

	// 0 means "no pitch field", which plays at unity; the client rolls
	// RandomFloat(min, max) / 100, so the middle is the expected pitch.
	const float flMin = pVariation[SOUNDALIAS_VARIATION_PITCH_MIN] ? pVariation[SOUNDALIAS_VARIATION_PITCH_MIN] : SOUNDALIAS_PITCH_UNITY;
	const float flMax = pVariation[SOUNDALIAS_VARIATION_PITCH_MAX] ? pVariation[SOUNDALIAS_VARIATION_PITCH_MAX] : SOUNDALIAS_PITCH_UNITY;
	const float flPitch = (flMin + flMax) * 0.5f;

	return { SoundAliasTime_t::OK, pEntry->m_Record.m_flDuration * SOUNDALIAS_PITCH_UNITY / flPitch };
}

SoundAliasTime_t SoundAlias_GetPlayTime(const char* const pszAlias, float& flSeconds)
{
	if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszAlias))
	{
		flSeconds = pEvent->m_flDuration;
		return SoundAliasTime_t::OK;
	}

	if (SoundAlias_GetScriptCrc() != s_nPlayTimeCrc || SoundAlias_GetCount() != s_nPlayTimeAliases)
	{
		s_PlayTimes.clear();
		s_nPlayTimeCrc = SoundAlias_GetScriptCrc();
		s_nPlayTimeAliases = SoundAlias_GetCount();
	}

	std::string svKey(pszAlias);
	for (char& c : svKey)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	auto it = s_PlayTimes.find(svKey);

	if (it == s_PlayTimes.end())
		it = s_PlayTimes.emplace(std::move(svKey), SoundAlias_ReadPlayTime(pszAlias)).first;

	flSeconds = it->second.m_flSeconds;
	return it->second.m_eResult;
}

void SoundAlias_SetEmitDelay(const float flSeconds)
{
	s_flEmitDelay = flSeconds;
}

//-----------------------------------------------------------------------------
// Purpose: adds the pending delay to the emit as a negative seek (SVC_Sounds
//          type 3), unless the emit has its own seek or fade in
//-----------------------------------------------------------------------------
DECLARE_HOOK(ISoundS002_EmitSound,
	"engine.dll + 0x538B0 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 68 A8 48 81 EC 30 01 00 00",
	[](auto& hook, void* const thisptr, const char* const pszAlias, const uint32 nEntityIndex, const float* const pOrigin, void* const pFilter, float flSeek, const float flFadeIn) -> double
{
	if (s_flEmitDelay > 0.0f && flSeek == 0.0f && flFadeIn == 0.0f)
	{
		flSeek = -s_flEmitDelay;
		s_flEmitDelay = 0.0f;
	}
	if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszAlias))
	{
		SoundMiles_Send(MilesEventCommand_t::Emit, pEvent->m_nSoundId, nEntityIndex,
			reinterpret_cast<const Vector*>(pOrigin), static_cast<IRecipientFilter*>(pFilter), flSeek);
		return 0.0;
	}
	return hook.Original(thisptr, pszAlias, nEntityIndex, pOrigin, pFilter, flSeek, flFadeIn);
});

static void SoundMiles_WriteFloat(const float flValue)
{
	uint32 nBits;
	memcpy(&nBits, &flValue, sizeof(nBits));
	UserMessage_WriteBits(nBits, 32);
}

void SoundMiles_Send(const MilesEventCommand_t command, const SoundId_t soundId, const int32 nEntity,
	const Vector* const pOrigin, IRecipientFilter* const pFilter, const float flSeek)
{
	// Keep the original native filter, including suppression, reliability and
	// init-message state. Do not replace radius/team/single-player recipients.
	if (!pFilter || !UserMessage_Begin(*pFilter, "MilesEvent"))
		return;
	UserMessage_WriteBits(static_cast<uint8>(command), 8);
	UserMessage_WriteBits(static_cast<uint32>(soundId), 32);
	UserMessage_WriteBits(static_cast<uint32>(soundId >> 32), 32);
	UserMessage_WriteBits(static_cast<uint32>(nEntity), 32);
	UserMessage_WriteBits(pOrigin != nullptr, 1);
	if (pOrigin)
	{
		SoundMiles_WriteFloat(pOrigin->x);
		SoundMiles_WriteFloat(pOrigin->y);
		SoundMiles_WriteFloat(pOrigin->z);
	}
	SoundMiles_WriteFloat(flSeek);
	UserMessage_End();
}

DECLARE_HOOK(ISoundS002_StopSound, "engine.dll + 0x53C60 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 81 EC F0 00 00 00",
	[](auto& hook, void* pThis, const char* pszName, uint32 nEntity, IRecipientFilter* pFilter) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			SoundMiles_Send(MilesEventCommand_t::Stop, pEvent->m_nSoundId, nEntity, nullptr, pFilter);
			return 0;
		}
		return hook.Original(pThis, pszName, nEntity, pFilter);
	});

DECLARE_HOOK(ISoundS002_StopSoundAtPosition, "engine.dll + 0x53DF0 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 81 EC F0 00 00 00",
	[](auto& hook, void* pThis, const char* pszName, const Vector* pOrigin, IRecipientFilter* pFilter) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			SoundMiles_Send(MilesEventCommand_t::StopAtPosition, pEvent->m_nSoundId, 0, pOrigin, pFilter);
			return 0;
		}
		return hook.Original(pThis, pszName, pOrigin, pFilter);
	});

DECLARE_HOOK(ISoundS002_FadeOutSound, "engine.dll + 0x53F90 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 68 C8 48 81 EC 10 01 00 00",
	[](auto& hook, void* pThis, const char* pszName, uint32 nEntity, float flFade, IRecipientFilter* pFilter) -> uintp
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
		{
			SoundMiles_Send(MilesEventCommand_t::Stop, pEvent->m_nSoundId, nEntity, nullptr, pFilter);
			return 0;
		}
		return hook.Original(pThis, pszName, nEntity, flFade, pFilter);
	});


DECLARE_HOOK(ISoundS002_IsSoundEnabled, "engine.dll + 0x54130 : 48 83 EC 28 48 8B CA E8 64 27 FF FF 48 85 C0 0F 95 C0 48 83 C4 28 C3",
	[](auto& hook, void* pThis, const char* pszName) -> bool
	{
		return MilesAudio_FindEvent(pszName) || hook.Original(pThis, pszName);
	});

DECLARE_HOOK(ISoundS002_GetSoundRadius, "engine.dll + 0x54150 : 48 83 EC 28 48 8B CA E8 44 27 FF FF 48 85 C0 75 08 0F 57 C0",
	[](auto& hook, void* pThis, const char* pszName) -> float
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
			return pEvent->m_flRadius > 0.0f ? pEvent->m_flRadius : 0.0f;
		return hook.Original(pThis, pszName);
	});

DECLARE_HOOK(ISoundS002_IsGlobalSound, "engine.dll + 0x54180 : 48 83 EC 28 48 8B CA E8 14 27 FF FF 48 85 C0 74 08 48 63 00 83 F8 FF",
	[](auto& hook, void* pThis, const char* pszName) -> bool
	{
		if (const MilesEventInfo_t* pEvent = MilesAudio_FindEvent(pszName))
			return pEvent->m_flRadius <= 0.0f;
		return hook.Original(pThis, pszName);
	});
