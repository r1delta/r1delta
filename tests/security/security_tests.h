//===========================================================================//
//
// Purpose: Standalone tests of the SDK's own parsers of untrusted input and
//          of the decision functions of the input hardening guards
//          (docs/HARDENING.md). Each area adds one '<area>_tests.cpp' with a
//          run function declared here and called from security_tests.cpp.
//
//===========================================================================//
#ifndef SECURITY_TESTS_H
#define SECURITY_TESTS_H

#include "tier0/platform.h"

// Records a failed check by name; the executable exits nonzero at the end.
void Check(bool bCondition, const char* pszName);

// Reads a file of captured bytes from tests/security/data; empty when missing
// (the check that uses it then fails by name).
std::vector<uint8> Test_ReadData(const char* pszFileName);

void NetFraming_RunTests();     // datagram framing filter, split packets
void Lzss_RunTests();           // bounded LZSS decoder
void Connectionless_RunTests(); // connectionless packet guards (C2S_CONNECT, client OOB)
void Commands_RunTests();       // command, convar, RCON, connect-vector, UPnP and script-native guards
void NetMsg_RunTests();         // net message guards: string tables, playlists, delta decoding
void AccountHold_RunTests();    // account-hold recovery episode rules
void VerifyGuards_RunTests();   // TFO crash guards: weaponinfo, worldlight, shaderrecord, texturealias, materialload

#endif // SECURITY_TESTS_H
