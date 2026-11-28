#ifndef ENGINE_AUDIO_SOUND_AUDIO_FILE_H
#define ENGINE_AUDIO_SOUND_AUDIO_FILE_H

#include "tier0/platform.h"

constexpr size_t SOUND_ALIAS_RECORD_BYTES = 512;
constexpr size_t SOUND_ALIAS_NAME_FIELD = 0x1E0;
constexpr size_t SOUND_ALIAS_FLAGS_FIELD = 0x1FE;
constexpr size_t SOUND_NAME_RECORD_BYTES = 16;

// Native alias parser +0x43900 writes the index and interned name; sound
// flags are read at +0x1FE (+0x41290/+0x50F40). Unrecovered bytes stay opaque.
struct SoundAliasRecord_t
{
	int m_nIndex;
	uint8 m_Unknown004[SOUND_ALIAS_NAME_FIELD - sizeof(int)];
	const char* m_pszName;
	uint8 m_Unknown1E8[SOUND_ALIAS_FLAGS_FIELD - SOUND_ALIAS_NAME_FIELD - sizeof(const char*)];
	uint8 m_nFlags;
	uint8 m_Unknown1FF;
};
static_assert(sizeof(SoundAliasRecord_t) == SOUND_ALIAS_RECORD_BYTES);
static_assert(offsetof(SoundAliasRecord_t, m_nIndex) == 0);
static_assert(offsetof(SoundAliasRecord_t, m_pszName) == SOUND_ALIAS_NAME_FIELD);
static_assert(offsetof(SoundAliasRecord_t, m_nFlags) == SOUND_ALIAS_FLAGS_FIELD);

// The native lookup +0x468A0 and sort +0x46E40 consume this separate table.
struct SoundAliasNameRecord_t
{
	const char* m_pszLowercaseName;
	int m_nAliasIndex;
	uint8 m_Unknown00C[SOUND_NAME_RECORD_BYTES - sizeof(const char*) - sizeof(int)];
};
static_assert(sizeof(SoundAliasNameRecord_t) == SOUND_NAME_RECORD_BYTES);
static_assert(offsetof(SoundAliasNameRecord_t, m_nAliasIndex) == sizeof(const char*));

// Live count at engine.dll+0x18836F4, shared by file loading and startup.
int SoundAlias_GetCount(void);
uint32 SoundAlias_GetScriptCrc(void);
int SoundAlias_GetVariationCount(void);
const SoundAliasRecord_t* SoundAlias_Find(const char* pszName);
const uint8* SoundAlias_GetVariationRecords(void);

const uint8* SoundAlias_GetAliasRecords(void);
const char* SoundAlias_GetAliasName(int nIndex);

void S_LoadGameSoundManifest();

#endif // ENGINE_AUDIO_SOUND_AUDIO_FILE_H
