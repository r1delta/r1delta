//===========================================================================//
//
// Purpose: Window, focus, cursor and input API hooks of the background test
//          mode: the game's window never takes focus, topmost state or the
//          mouse and is parked off-screen.
//
//===========================================================================//
#ifndef BACKGROUND_WINDOW_H
#define BACKGROUND_WINDOW_H

// 'offscreen' or 'minimized'.
const char* BackgroundWindow_GetModeName();

#endif // BACKGROUND_WINDOW_H
