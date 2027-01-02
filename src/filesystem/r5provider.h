//===========================================================================//
//
// Purpose: Fast online conversion and filesystem provider for a mounted
//          R5Reloaded / Apex Legends install. Serves cached converted maps,
//          wide static props, models, materials, and textures directly from
//          the shared R5 cache tree, converting on demand on first load.
//
//===========================================================================//
#ifndef R5PROVIDER_H
#define R5PROVIDER_H

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Env R5PORT_CACHE_DIR, else '<r1delta>\r2port\r5cache'.
const std::filesystem::path& R5Provider_GetCacheRoot();

// Ensures a mounted R5 map is converted into the shared cache tree.
// Returns immediately (<1ms) if maps/<map>.bsp is already cached.
bool R5Provider_EnsureMapConverted(std::string_view svMapName, bool bForceRetry = false);

// Resolves a normalized lowercase relative path ('maps/...', 'materials/r5...',
// 'models/r5/...', etc.) into an absolute disk path inside the R5 cache tree.
// When bAllowConvert is true and the path is 'maps/<r5map>.bsp', converts the
// map on demand if it is installed in the mounted R5Reloaded tree.
bool R5Provider_ResolveFile(std::string_view svNormalizedPath, char* pszOutFullPath, size_t nOutSize, bool bAllowConvert);

// True if the file exists in the R5 cache tree OR is a map file belonging to a
// discovered R5Reloaded map that will be converted on first open.
bool R5Provider_FileExists(std::string_view svNormalizedPath);

// Appends '<map>.bsp' for discovered R5Reloaded maps (and any cached maps) when
// listing 'maps/'.
void R5Provider_FindMaps(std::string_view svDirectory, std::string_view svPattern, std::vector<std::string>& vecOut);

// True if svMapName is either an installed R5Reloaded map or cached in the R5
// tree (or uses the Apex mp_rr_ map prefix).
bool R5Provider_IsApexMap(std::string_view svMapName);

#endif // R5PROVIDER_H
