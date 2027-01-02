//===========================================================================//
//
// Purpose: The VPK archives the game reads content from: the base archives
//          of the 'vpk' directory and the archives of enabled addons.
//          Independent of the game.
//
//===========================================================================//
#ifndef VPKMOUNT_H
#define VPKMOUNT_H

#include "tier0/platform.h"

#include "vpklib/packedstore.h"
#include "vpklib/packedstore_prefetch.h"

// Sets the base directory, target and startup language. The index is built
// by the first use of the base store.
void VPKMount_SetBase(const std::filesystem::path& vpkDir, EPackedStoreTargets target, const char* pszLanguage);

// The base store; builds its index on first use, on the calling thread, while
// other callers wait. Null when no base was set or its directory is missing.
std::shared_ptr<const CPackedStore> VPKMount_GetBase();

// Brackets a level load: chunk decodes across the base and mounted addon
// stores are recorded, and the list of the previous load of 'pszLevel' is
// decoded ahead on 'nThreads' workers within 'nBudgetBytes'
// (vpklib/packedstore_prefetch.h; 'bVerify' is its check mode). End stores the
// new list when 'bStore'; false when no load was bracketed.
void VPKMount_BeginLevelLoad(const char* pszLevel, size_t nThreads, size_t nBudgetBytes, bool bVerify);
bool VPKMount_EndLevelLoad(bool bStore, VPKPrefetchStats_t& stats);

// Mounts an addon archive behind the ones already mounted; earlier mounts win
// on duplicate paths. False when the file is not a VPK directory file.
bool VPKMount_AddAddon(const std::filesystem::path& dirFile);

// Unmounts every addon archive. Files that are open keep reading.
void VPKMount_RemoveAllAddons();

// Paths of the mounted addon archives, in mount order.
void VPKMount_GetAddonPaths(std::vector<std::filesystem::path>& vecPaths);

// Returns the already-mounted store for 'dirFile', or null if not mounted.
std::shared_ptr<const CPackedStore> VPKMount_FindAddonStore(const std::filesystem::path& dirFile);

std::unique_ptr<CPackedStoreFile> VPKMount_OpenAddonFile(const char* pszPath);
std::unique_ptr<CPackedStoreFile> VPKMount_OpenBaseFile(const char* pszPath);

bool VPKMount_GetAddonFileSize(const char* pszPath, uint64& nSize);
bool VPKMount_GetBaseFileSize(const char* pszPath, uint64& nSize);

// Appends the matching files and subdirectories of a directory from the
// addon archives and then the base archives; names may repeat.
void VPKMount_FindFiles(const char* pszDirectory, const char* pszPattern,
	std::vector<std::string>& vecFiles, std::vector<std::string>* pvecDirs);

#endif // VPKMOUNT_H
