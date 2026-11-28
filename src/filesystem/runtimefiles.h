//===========================================================================//
//
// Purpose: Files the SDK makes at run time and the filesystem serves from
//          memory (basefilesystem.cpp, step 5 of its lookup order): the
//          textures and materials of custom Titan insignias. Nothing is
//          written to disk. The caller registers a file under its path
//          relative to the game root ('materials/models/r1delta/insignia/
//          <id>.vtf'), after which the engine's open, size and exists
//          queries for it succeed.
//
//===========================================================================//
#ifndef RUNTIMEFILES_H
#define RUNTIMEFILES_H

#include "tier0/platform.h"

#include "filesystem/ifilehandle.h"
#include "filesystem/memoryfilehandle.h"

#include <string_view>

// Serves 'pData' under 'svPath' ('/' or '\' separators, any case). Replaces a
// file registered under the same path. Safe to call from any thread.
void RuntimeFiles_Set(const std::string_view svPath, FileBytes_t pData);

// The three queries the filesystem answers. 'pszRelative' has '\' or '/'
// separators. A path nothing registered returns false or null at once.
IFileHandle* RuntimeFiles_OpenFile(const char* pszRelative, const char* pszOptions);
bool RuntimeFiles_GetFileSize(const char* pszRelative, uint64& nSize);
bool RuntimeFiles_FileExists(const char* pszRelative);

#endif // RUNTIMEFILES_H
