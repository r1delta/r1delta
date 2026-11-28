//=============================================================================//
//
// Purpose: What the server needs to know about a sound alias, and a delayed
//          start for the next sound it emits.
//
// TFO's server has no sound system: it sends 'svc_Sounds' messages naming an
// alias, and each client plays the alias with its own mixer. It therefore has
// no sound length. SoundAlias_GetPlayTime reads it the way a client does: the
// alias's first wave from the engine's tables, the file from the GAME search
// paths (codecs/sound_cache.h), the pitch from the alias.
//
// The same message can carry a signed "seek" float (types 3 and 4 of
// engine.dll+0x1800496C0's switch). A negative value delays the start by that
// many seconds on the client's clock; the stock script native
// EmitSoundOnEntityAfterDelay (server.dll+0x5A3360) passes -delay. The server's
// CBaseEntity::EmitSound never sets it, so SoundAlias_SetEmitDelay makes the
// engine's emit function (ISoundS002 slot 0) add it to the next emit.
// docs/re/server_features.md, "Vehicle engine sounds".
//
//=============================================================================//
#ifndef ENGINE_AUDIO_SOUND_MAIN_SERVER_H
#define ENGINE_AUDIO_SOUND_MAIN_SERVER_H

#include "game/shared/usermessages.h"
#include "mathlib/vector.h"
#include "miles/sdk/miles.h"

class IRecipientFilter;

void SoundMiles_Send(MilesEventCommand_t command, SoundId_t soundId, int32 nEntity,
	const Vector* pOrigin, IRecipientFilter* pFilter, float flSeek = 0.0f);

enum class SoundAliasTime_t
{
	OK,          // the play time was read
	NO_ALIAS,    // no alias of that name
	UNREADABLE,  // the alias has no wave, or its file is missing or unsupported (a warning names why)
};

// Seconds the first wave of alias 'pszAlias' takes to play at the alias's
// pitch: the file's length at the mixer rate divided by the pitch factor. The
// client rolls a pitch range ("pitch" "90,105") per play, so a range gives the
// time at its middle only; give an alias that must be timed exactly a single
// pitch value. Results are kept until the sound scripts change. Server main
// thread only.
SoundAliasTime_t SoundAlias_GetPlayTime(const char* pszAlias, float& flSeconds);

// The next sound the server's sound interface emits starts 'flSeconds' late on
// every client that hears it; 0 clears. Set it right before a
// CBaseEntity::EmitSound and clear it right after. Server main thread only.
void SoundAlias_SetEmitDelay(float flSeconds);


#endif // ENGINE_AUDIO_SOUND_MAIN_SERVER_H
