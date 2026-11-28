//===========================================================================//
//
// Purpose: The per-user data directory (Saved Games) and its redirect.
//
// -----------------------------------------------------------------------------
// Players' settings, video config, screenshots and persistent data all live
// under %USERPROFILE%\Saved Games\Respawn\R1Delta (FEATURES BOOT-20): the TFO
// engine's own files in 'Respawn\R1Delta\{local,profile,Screenshots}' and the
// SDK's persistent data store in 'Respawn\R1Delta\profile'. The TFO engine asks
// shell32 for the Documents folder (CSIDL_PERSONAL) and appends
// '/TitanfallOnline'; on the client CSIDL_PERSONAL is redirected to the user
// directory and the engine/client '/TitanfallOnline' string literals are
// patched to '/Respawn/R1Delta', matching stock R1Delta's profile layout.
//
// '-r1delta_userdir <dir>' replaces Saved Games with another directory for
// everything above (created when missing), so automated runs never touch the
// player's real profile.
//
//===========================================================================//
#ifndef USERDIR_H
#define USERDIR_H

#include <filesystem>

// Resolves the user directory and, on the client, installs the Documents
// redirect. Call from SDK_Init after 'Logger_Init(...)' and before any game
// module is loaded.
void UserDir_Init(const bool bDedicated);

// The user directory: Saved Games or the '-r1delta_userdir' directory. Empty
// when Saved Games could not be resolved.
const std::filesystem::path& UserDir_GetRoot();

#endif // USERDIR_H
