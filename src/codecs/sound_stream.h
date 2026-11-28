//=============================================================================//
//
// Purpose: Streams the PCM of the sounds whose metadata the SDK generated
//          (sound_cache.h). The engine reads the rest of a sound after its
//          prefetch with filesystem async reads that name the sound's cache
//          record as the file; reads of the SDK's records are decoded here
//          instead of by the filesystem's own Vorbis path.
// docs/re/rendering_audio.md, section "Sound sources".
//
//=============================================================================//
#ifndef SOUND_STREAM_H
#define SOUND_STREAM_H

#include "filesystem.h"

class CBaseFileSystem;

// Returns false for streams not owned by the SDK. Accepted reads always
// complete, including decode failures and unavailable thread-pool workers.
bool SoundStream_Read(CBaseFileSystem* pFileSystem, const FileAsyncRequest_t& request);


#endif // SOUND_STREAM_H
