//=============================================================================//
//
// Purpose: Helpers shared by the client/server parity checks (sound scripts,
//          script sync): names travel server -> client as client commands,
//          and the client explains a mismatch the way the engine's own
//          checks disconnect.
//
//=============================================================================//
#ifndef PARITY_COMMON_H
#define PARITY_COMMON_H
#include "tier0/platform.h"

// The engine formats the disconnect reason into 256 bytes.
constexpr size_t PARITY_MAX_REASON = 250;

// Percent-encodes everything but [A-Za-z0-9_./-] so a name list travels as
// one quoted, space separated command argument.
void Parity_AppendEncodedName(string& svOut, const char* const pszName);

// Decodes a space separated list of encoded names, keeping at most nMaxNames.
vector<string> Parity_DecodeNameList(const char* const pszList, const size_t nMaxNames);

// Server: sends '<prefix> "<encoded names>"' commands to one client, split so
// every command stays a single CCommand.
void Parity_SendEncodedNames(const int nSlot, const char* const pszCommandPrefix, const vector<const char*>& names);

// '"a", "b" and N more', cut at roughly nBudget bytes.
string Parity_QuotedList(const vector<string>& names, const size_t nBudget);

// Server: a parity convar is enforced unless it is 0 (or absent).
bool Parity_ServerConVarEnabled(const char* const pszName);

// Client: explains the disconnect and leaves the server.
void Parity_DisconnectWithReason(const char* const pszReason);

// Console line (Msg, or Warning when bWarning) mirrored to the debugger.
void Parity_Report(const bool bWarning, const char* const pszFormat, ...) FMTFUNCTION(2, 3);

#endif // PARITY_COMMON_H
