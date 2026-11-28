//===========================================================================//
//
// Purpose: On-disk cache of a packed store's index, so later launches skip
//          parsing every directory file.
//
//===========================================================================//
#ifndef PACKEDSTORE_CACHE_H
#define PACKEDSTORE_CACHE_H

#include "vpklib/packedstore.h"

// Environment variable that relocates the cache directory. The default is
// '%LOCALAPPDATA%\R1Delta\cache', then '<temp>\R1Delta\cache'.
constexpr wchar_t VPK_CACHE_DIR_ENV[] = L"R1DELTA_VPK_CACHE_DIR";

// Size and write time of a directory file. False when it cannot be read.
bool VPKCache_GetArchiveStamp(const std::filesystem::path& dirFile, VPKArchiveStamp_t& stamp);

// Lowercase canonical form of a 'vpk' directory, the identity of its cache.
std::string VPKCache_GetRootKey(const std::filesystem::path& vpkDir);

// File the index of 'svRootKey' is cached in.
std::filesystem::path VPKCache_GetPath(const std::string& svRootKey);

// File the level-load chunk list of 'pszLevel' is kept in, next to the index
// cache (vpklib/packedstore_prefetch.h).
std::filesystem::path VPKCache_GetLoadListPath(const std::string& svRootKey, const char* pszLevel);

// Loads the index when the cache file is intact and was written for exactly
// these archives, in this order. 'entries' is untouched on failure.
bool VPKCache_Load(const std::filesystem::path& cachePath, const std::string& svRootKey,
	const std::vector<VPKArchiveStamp_t>& vecArchives, VPKEntryMap_t& entries);

// Replaces the cache file atomically.
bool VPKCache_Store(const std::filesystem::path& cachePath, const std::string& svRootKey,
	const std::vector<VPKArchiveStamp_t>& vecArchives, const VPKEntryMap_t& entries);

#endif // PACKEDSTORE_CACHE_H
