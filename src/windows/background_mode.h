//===========================================================================//
//
// Purpose: Opt-in background test mode for automated game windows.
//
// -----------------------------------------------------------------------------
// The mode is on only when the environment variable R1DELTA_BACKGROUND is set
// to something other than "0", the command line contains -r1delta_background,
// or an empty file r1delta_background.flag lies next to the game executable.
// Normal players and hand launched games are untouched.
//
// In this mode the process must not disturb the person using the machine: the
// game window never takes focus, topmost state or the mouse and is parked
// off-screen at (-32000,-32000) (R1DELTA_BACKGROUND_WINDOW=minimized keeps it
// minimized instead); real keyboard and mouse input is ignored; the engine
// does not slow down for an unfocused window; the frame rate is held at 60
// (R1DELTA_BACKGROUND_FPS names another cap, 0 is uncapped); sound is off
// (R1DELTA_BACKGROUND_SOUND=1 keeps it); the crash log is written without
// opening notepad or playing the crash sounds; and no modal message box is
// ever shown. '-nomessagebox' suppresses message boxes in every mode.
// See docs/re/background_mode.md.
//
//===========================================================================//
#ifndef BACKGROUND_MODE_H
#define BACKGROUND_MODE_H

// True when the background mode is on. Cached after the first call; cheap and
// safe from any thread.
bool BackgroundMode_IsEnabled();

// True in background mode or with '-nomessagebox', including early startup.
bool BackgroundMode_SuppressesMessageBoxes();

// Applies SDK dialog suppression, dispatches the already-loaded Windows DLLs,
// registers 'r1d_background_selftest' and logs one line when enabled. Call
// after Logger_Init and before Systems_Init; game module callbacks apply
// their own patches and hooks as each DLL is mapped.
void BackgroundMode_Init();

// True when R1DELTA_BACKGROUND_SOUND is set to something other than "0".
bool BackgroundMode_SoundEnabled();

// Frame cap of a background window: 60 unless R1DELTA_BACKGROUND_FPS names
// another value (0 is uncapped).
float BackgroundMode_GetFpsCap();

#endif // BACKGROUND_MODE_H
