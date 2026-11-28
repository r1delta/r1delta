//===========================================================================//
//
// Purpose: Persistent cache of converted Titanfall 2 files. The container,
//          cache keys and R2PORT_* configuration are SDK policy, not RTech.
//
//===========================================================================//
#ifndef R2CACHE_H
#define R2CACHE_H

#include "tier0/platform.h"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

typedef std::array<uint8, 32> R2Sha256_t;

// Env R2PORT_CACHE_DIR, else '<r1delta>\r2port\cache'. Empty when
// R2PORT_CACHE=0 (memory only).
const std::filesystem::path& R2Cache_GetRoot();

// Env R2PORT_PATCH_DIR, else '<r1delta>\r2port\patches'.
const std::filesystem::path& R2Cache_GetPatchDir();

// Unpacks a checksummed cache container. Missing or damaged files fail;
// damaged files are deleted.
bool R2Cache_Load(const std::filesystem::path& file, std::vector<uint8>& vecOut);

// Stores a checksummed zstd container through a temporary name. False when
// caching is off, its size cap is exceeded or free disk space is insufficient.
bool R2Cache_Store(const std::filesystem::path& file, const uint8* pData, size_t nSize);

// PE timestamp and image size of this SDK build, part of every cache key.
const std::string& R2Cache_GetBuildKey();

// '<file name>|<size>|<write time>', or empty when the file is missing.
std::string R2Cache_FileSignature(const std::filesystem::path& file);
R2Sha256_t R2Cache_Sha256(const void* pData, size_t nSize);
std::string R2Cache_HexDigest(const R2Sha256_t& digest);

// Background removal of entries not starting with the current build/revision.
void R2Cache_RemoveStale(const std::filesystem::path& dir, const std::string& svKeepPrefix);
void R2Cache_GetUsage(uint64& nTotalBytes, uint64& nWrittenBytes);
void R2Cache_Clear();

#endif // R2CACHE_H
