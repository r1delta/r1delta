//===========================================================================//
//
// Purpose: The engine's addon search path update, which reads
//          '<MOD>\addonlist.txt' and mounts each enabled addon directory as a
//          search path and each enabled addon archive through
//          IFileSystem::AddVPKFile. The SDK keeps its addon list, loose file
//          index and VPK mounts in step with it.
//
//===========================================================================//
#ifndef FILESYSTEM_ENGINE_H
#define FILESYSTEM_ENGINE_H

// The filesystem object, as the engine passes it ('VFileSystem017').
class CBaseFileSystem;

// Removes the engine's addon search paths and archives, reconciles
// 'addonlist.txt' and mounts the enabled addons again. Run when the engine
// loads its search paths and by 'update_addon_paths'.
inline void(*v_FileSystem_UpdateAddonSearchPaths)(CBaseFileSystem* pFileSystem);

// Registers a function that runs on the main thread after every addon search
// path update (engine startup and 'update_addon_paths'), once the SDK's loose
// file index and addon archives reflect the new selection.
void FileSystem_AddAddonsChangedCallback(void (*const pfnCallback)(void));


#endif // FILESYSTEM_ENGINE_H
