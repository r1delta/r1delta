//===========================================================================//
//
// Purpose: The current thread's call stack as text, one "module+0xRVA" line
//          per frame, for logging who called a function.
//
//===========================================================================//
#ifndef TIER0_CALLSTACK_TEXT_H
#define TIER0_CALLSTACK_TEXT_H

// Frames of the caller of this function and up; nSkipFrames drops that many
// more (1 leaves out the function calling this one).
string CallStack_Text(const unsigned int nSkipFrames);

#endif // TIER0_CALLSTACK_TEXT_H
