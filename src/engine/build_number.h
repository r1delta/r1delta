//=============================================================================//
//
// Purpose: The engine's build number string (R1Delta's "GetBuildNo").
//
// The TFO engine has one getter for the label of its build: 'build.txt' next
// to the executable, else "Change #<n>", else "R1". The engine shows it in
// the cl_showfps overlay (client.dll through IVEngineClient), the server
// build query of server_local.dll, and writes it into the header of every
// demo it records. R1Delta replaced it with a label that carries the day
// count since 2023-12-01 ("R1DMP_PC_BUILD_<days>") so players and demo files
// show an R1Delta build. docs/re/build_number.md.
//
//=============================================================================//
#ifndef BUILD_NUMBER_H
#define BUILD_NUMBER_H

// Returns the process-lifetime R1Delta build label.
const char* GetEngineBuildLabel(void);

#endif // BUILD_NUMBER_H
