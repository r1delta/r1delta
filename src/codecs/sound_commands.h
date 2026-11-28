//=============================================================================//
//
// Purpose: Sound rebuild and diagnostics: 'r1delta_audio_rebuild',
//          'r1delta_audio_cache_info', 'r1delta_audio_probe', and the
//          automatic rebuild when the addon set changes.
//
//=============================================================================//
#ifndef SOUND_COMMANDS_H
#define SOUND_COMMANDS_H

// Client only: registers the commands once the engine is initialized and
// the rebuild with the addon search path update.
void SoundCommands_Init();

#endif // SOUND_COMMANDS_H
