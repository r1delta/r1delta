//=============================================================================//
// Purpose: Native sound-script tables and enabled addon sound-script loading.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/audio/sound_audio_file.h"
#include "engine/audio/sound_alias_capacity.h"
#include "engine/addon_sound_scripts.h"
#include "game/shared/sound_script_check.h"
#include "game/client/r1/sound_internal.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"

static int* g_pnSoundAliasCount;
static uint32* g_pnSoundScriptCrc;
static int* g_pnSoundVariationCount;
static void(*v_S_LoadSoundScript)(const char* pszFile);
static char*(*v_S_FindSoundAlias)(const char* pszName);
static void(*v_S_LoadGameSoundManifest)();
static bool s_bInScriptLoad = false;
static bool s_bAddonsLoaded = false;

int SoundAlias_GetCount()
{
	return *g_pnSoundAliasCount;
}

uint32 SoundAlias_GetScriptCrc()
{
	return *g_pnSoundScriptCrc;
}

int SoundAlias_GetVariationCount()
{
	return *g_pnSoundVariationCount;
}

const SoundAliasRecord_t* SoundAlias_Find(const char* const pszName)
{
	if (!pszName || SoundAlias_GetCount() <= 0)
		return nullptr;
	return reinterpret_cast<const SoundAliasRecord_t*>(v_S_FindSoundAlias(pszName));
}

// The tables may have moved (LOCAL CHANGE: engine/audio/sound_alias_capacity.cpp).
const uint8* SoundAlias_GetAliasRecords()
{
	if (const uint8* const pMoved = SoundAliasCapacity_GetAliasRecords())
		return pMoved;
	return g_EngineDll.Offset(0x6F9110).RCast<const uint8*>();
}

const uint8* SoundAlias_GetVariationRecords()
{
	if (const uint8* const pMoved = SoundAliasCapacity_GetVariationRecords())
		return pMoved;
	return g_EngineDll.Offset(0x100B130).RCast<const uint8*>();
}

const char* SoundAlias_GetAliasName(const int nIndex)
{
	if (nIndex < 0 || nIndex >= SoundAlias_GetCount())
		return nullptr;
	return reinterpret_cast<const SoundAliasRecord_t*>(SoundAlias_GetAliasRecords())[nIndex].m_pszName;
}

const char* SoundAlias_GetFirstWave(const SoundAliasRecord_t* const pAlias)
{
	const uint8* const pRecord = reinterpret_cast<const uint8*>(pAlias);
	if (!pRecord || !pRecord[SOUNDALIAS_VARIATION_COUNT])
		return nullptr;
	const int nVariation = *reinterpret_cast<const int*>(pRecord + SOUNDALIAS_VARIATION_INDEXES);
	if (nVariation < 0 || nVariation >= SoundAlias_GetVariationCount())
		return nullptr;
	const uint8* const pVariation = SoundAlias_GetVariationRecords() + static_cast<size_t>(nVariation) * SOUNDALIAS_VARIATION_RECORD_BYTES;
	if (!pVariation[SOUNDALIAS_VARIATION_WAVE_COUNT])
		return nullptr;
	return *reinterpret_cast<const char* const*>(pVariation + SOUNDALIAS_VARIATION_WAVE_NAME);
}

ON_DLL_LOAD("engine.dll", VSoundAliasBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x44CA0, "48 8B C4 57 48 81 EC 50 01 00 00 48 C7 44 24 30 FE FF FF FF 48 89 58 08").GetPtr(v_S_LoadSoundScript);
	g_pnSoundAliasCount = g_EngineDll.Offset(0x18836F4).RCast<int*>();
	g_pnSoundScriptCrc = g_EngineDll.Offset(0x18836F0).RCast<uint32*>();
	g_pnSoundVariationCount = g_EngineDll.Offset(0x100B110).RCast<int*>();
});

// The dedicated startup path calls this same entry without creating a mixer.
void S_LoadGameSoundManifest()
{
	s_bInScriptLoad = true;
	s_bAddonsLoaded = false;
	v_S_LoadGameSoundManifest();
	s_bInScriptLoad = false;
}

DECLARE_HOOK(S_LoadSoundScripts, "engine.dll + 0x46230 : 40 57 48 83 EC 40 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 58 48 89 74 24",
	&v_S_LoadGameSoundManifest, &S_LoadGameSoundManifest);

// Addon scripts belong to the native table and CRC, before its final name sort.
DECLARE_HOOK(S_SortSoundNames, "engine.dll + 0x46E40 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 4C 89 4C 24 20 57 48 83 EC",
	[](auto& hook, void* const pFirst, void* pLast, int64 nCount, void* const pPred) -> void
	{
		if (s_bInScriptLoad && !s_bAddonsLoaded)
		{
			s_bAddonsLoaded = true;
			AddonSoundScripts_Load(v_S_LoadSoundScript, g_pnSoundAliasCount);
			nCount = SoundAlias_GetCount();
			pLast = static_cast<uint8*>(pFirst) + nCount * SOUND_NAME_RECORD_BYTES;
		}
		hook.Original(pFirst, pLast, nCount, pPred);
	});

// The native lookup reads entry 'count - 1' when the dedicated table is empty.
DECLARE_HOOK(S_FindSoundAlias, "engine.dll + 0x468A0 : 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41",
	&v_S_FindSoundAlias, [](const char* pszName) -> char*
	{
		if (!pszName || SoundAlias_GetCount() <= 0)
			return nullptr;
		return v_S_FindSoundAlias(pszName);
	}, [] { return IsDedicated(); });

static void SoundAlias_TableInfo_f(const CCommand&)
{
	SoundScriptCheck_PrintLocalFingerprint("delta_soundtable_info");
	SoundAliasCapacity_Report();
	MilesAudio_Report();
}

static ConCommand delta_soundtable_info("delta_soundtable_info", SoundAlias_TableInfo_f,
	"Print the native sound alias fingerprint and the separate Miles bank catalog.", FCVAR_NONE);
