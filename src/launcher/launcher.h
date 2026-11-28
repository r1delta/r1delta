#ifndef LAUNCHER_H
#define LAUNCHER_H

// Directory of the running executable: holds the SDK and its mod directory.
const wstring& Launcher_GetRootDir();

// Directory holding the game content ('vpk', 'r1'). The first of these that
// contains 'r1\GameInfo.txt': the working directory the process started in,
// the executable's directory, the folder the GUI launcher recorded in the
// registry. Fatal when none does. Becomes the working directory once tier0
// is configured.
const wstring& Launcher_GetContentDir();

// The game (mod) directory: '<root>\r1delta'.
const wstring& Launcher_GetModDir();

// Directory holding the game's modules: the 'R1DELTA_TFO_BIN' environment
// variable when set, else '<root>\r1delta\bin_tfo'.
const wstring& Launcher_GetGameBinDir();

// Maps the stub modules, the game's tier0 module and the game's launcher
// module, and configures tier0 for this installation in between. Every game
// module mapped from here on gets the SDK's hooks attached as it loads.
void Launcher_LoadGame();

// Thunk the script VM installs as its error hook while no script debugger is
// attached; it calls ConnectDebugger.
inline CMemory g_pConnectDebuggerOnError;

// Instruction in the static initializer of the single-instance object that
// stores its 'checked' and 'multiple instances allowed' flags.
inline CMemory g_pSingleInstanceFlagsInit;

// Start of the Steam environment block inside FileSystem_SetupSteamEnvironment
// (launcher.dll+0x3DB0), immediately after putenv("VProject=...").
inline CMemory g_pSteamEnvSetupAfterVProject;


#endif // LAUNCHER_H
