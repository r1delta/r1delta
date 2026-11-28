//=============================================================================//
//
// Purpose: Follows the Windows default playback device.
//
// The engine's XAudio2 2.4 mastering voice opens the default device of the
// moment S_Init runs (device index 0) and stays on it. When the default
// render device for multimedia changes, the console shows
// "Default device changed to <id>" and 'sound_reboot_xaudio' runs on the
// main thread, which restarts the sound system on the new device. A start
// without a usable device (the engine sets its 'unavailable' flag and never
// clears it) is recovered the same way, and by 'sound_reboot'.
//
//=============================================================================//
#ifndef SOUND_DEVICE_H
#define SOUND_DEVICE_H

// Client only: registers 'sound_reboot_xaudio' and the device notification
// once the engine is initialized; unregisters at host shutdown.
void SoundDevice_Init();

// Clears the engine's 'unavailable' state left by a failed S_Init (not the
// one '-nosound' sets) so the next S_Init opens the device again.
void SoundDevice_ResetUnavailable();

#endif // SOUND_DEVICE_H
