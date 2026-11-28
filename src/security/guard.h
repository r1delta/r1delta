//=============================================================================//
//
// Purpose: SDK guard diagnostics, testing switches and refusal reporting.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"

//
// Purpose: Shared helpers of the input hardening guards (docs/HARDENING.md):
//          the test-only switch that turns a guard off, and the refusal
//          counter and rate-limited log every guard reports through.
//
// '-sec_disable <name>[,<name>...]' (or 'all') on the command line turns the
// named guards off so a regression test can record the stock behaviour; it is
// read once, on first use. 'sec_stats' prints the refusal count per guard.
//

// True when '-sec_disable' names this guard (or 'all'). Any thread.
bool Sec_GuardDisabled(const char* pszGuard);

// Counts a refusal of this guard and logs the reason, at most once per second
// per guard (a flood must not turn into a log flood). Any thread.
void Sec_Refused(const char* pszGuard, const char* pszFormat, ...) FMTFUNCTION(2, 3);

// Counts an event a guard let through on purpose (an exemption), shown by
// 'sec_stats' like a refusal count, without a log line. Any thread.
void Sec_Count(const char* pszCounter);

// Refusals counted for this guard so far.
uint64 Sec_RefusalCount(const char* pszGuard);

