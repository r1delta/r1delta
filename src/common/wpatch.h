#ifndef WPATCH_H
#define WPATCH_H
#include "tier0/platform.h"

// Applies the entries of '<root>\r1delta\r1delta.wpatch' that name the given
// module. Call it when the Windows loader reports that a module got mapped,
// before the module's entry point runs. The file is parsed on the first call.
//
// File format, one patch per line:
//   module,section,0xRVA,original,replacement
// 'original' and 'replacement' are hex bytes separated by spaces (74 0B) or a
// quoted string in which \xNN is a byte ("r1\x00"). A line that starts with
// ';' is a comment. A patch is applied only over its original bytes.
void WPatch_ApplyToModule(const wchar_t* const pwszBaseName, const size_t nNameLen, const uint64 pModuleBase);

#endif // WPATCH_H
