//=============================================================================//
// Purpose: SDK client Miles playback and engine integration.
//=============================================================================//
#ifndef GAME_CLIENT_R1_SOUND_INTERNAL_H
#define GAME_CLIENT_R1_SOUND_INTERNAL_H

#include "miles/miles_bank.h"
#include "mathlib/vector.h"

const MilesEventInfo_t* MilesAudio_FindEvent(const char* pszName);
const MilesEventInfo_t* MilesAudio_FindEvent(SoundId_t soundId);

// Client commands use the complete bank catalog, not native sound-alias IDs.
// A null origin is a local/non-positional event. Entity zero is a fixed origin.
// Channel levels follow existing audio convars; event fades are bank-authored.
void MilesAudio_Emit(SoundId_t soundId, int32 nEntity, const Vector* pOrigin, float flSeek = 0.0f);
void MilesAudio_Stop(SoundId_t soundId, int32 nEntity);
void MilesAudio_StopAtPosition(SoundId_t soundId, const Vector& origin);
void MilesAudio_StopAll();
void MilesAudio_SetListener(const Vector& origin, const Vector& forward, const Vector& up);

// Called at native audio startup/shutdown, including sound_reboot/device reset.
// Shutdown drains queues and streaming before releasing DLLs or bank storage.
void MilesAudio_Init();
void MilesAudio_Shutdown();
void MilesAudio_Report();

enum SoundMilesChannel_t
{
	SOUND_MILES_SFX,
	SOUND_MILES_DIALOGUE,
	SOUND_MILES_MUSIC_GAME,
	SOUND_MILES_MUSIC_LOBBY,
	SOUND_MILES_VOICE,
	SOUND_MILES_CHANNEL_COUNT
};

// Native engine inputs consumed by the SDK's client Miles coordinator.
bool SoundMiles_GetEntityOrigin(int32 nEntity, Vector& origin);
float SoundMiles_GetMasterVolume();
float SoundMiles_GetChannelVolume(SoundMilesChannel_t channel);

// A bank event the server sent as a MilesEvent that this client has no
// enabled bank for: the native sound alias of the same name plays instead
// (no Titanfall 2 install here, while the server has one).
void SoundMiles_EmitFallback(SoundId_t soundId, int32 nEntity, const Vector* pOrigin, float flSeek);
void SoundMiles_StopFallback(SoundId_t soundId, int32 nEntity);
void SoundMiles_StopFallbackAtPosition(SoundId_t soundId, const Vector& origin);

#endif // GAME_CLIENT_R1_SOUND_INTERNAL_H
