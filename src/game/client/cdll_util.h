//=============================================================================//
// Purpose: Native client screen projection utilities.
//=============================================================================//
#ifndef CLIENT_CDLL_UTIL_H
#define CLIENT_CDLL_UTIL_H

// Projects a world position to HUD pixels; false behind the view (-640, -640).
// The native vector-by-value argument is indirect in the Windows x64 ABI.
bool GetVectorInScreenSpace(const float* pvecPos, int& x, int& y);

#endif // CLIENT_CDLL_UTIL_H
