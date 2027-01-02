//===========================================================================//
//
// Purpose: Engine-free path normalization, cache validation, map listing,
//          and converter argument construction for the R5 map provider.
//
//===========================================================================//
#ifndef R5PROVIDER_CORE_H
#define R5PROVIDER_CORE_H

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

struct R5ProviderConvertArgs_t
{
	std::filesystem::path m_ConverterExe;
	std::filesystem::path m_InstallRoot;
	std::string m_svMapName;
	std::filesystem::path m_CacheRoot;
	std::filesystem::path m_WorkDir;
	std::filesystem::path m_RpakCacheDir;
	std::filesystem::path m_StockVpkDir;
};

// Strips optional 'maps/' prefix and '.bsp' suffix, returning lowercase map name.
std::string R5Provider_NormalizeMapName(std::string_view svMapName);

// True if svNormalizedPath falls under an R5-managed content prefix.
bool R5Provider_IsManagedPrefix(std::string_view svNormalizedPath);

// Extracts the map stem from 'maps/<map>.bsp', 'maps/<map>.wprops', or
// 'maps/<map>_{env,fx,script,snd,spawn}.ent'. Sets bIsBsp for '.bsp' only.
bool R5Provider_ExtractMapFromPath(std::string_view svNormalizedPath, std::string& svMapOut, bool& bIsBsp);

// Case-insensitive glob matching supporting '*' and '?'.
bool R5Provider_WildcardMatch(std::string_view svPattern, std::string_view svName);

// Quotes a single Win32 CommandLineToArgvW argument safely (including trailing backslashes).
std::wstring R5Provider_QuoteArg(std::wstring_view wsArg);

// Builds the full r5conv_native.exe command line for CreateProcessW.
// Appends '--stock-vpk <dir>' only when m_StockVpkDir exists as a directory.
std::wstring R5Provider_BuildConvertCommand(const R5ProviderConvertArgs_t& args);

// Resolves r5conv_native.exe from an explicit override or standard exe/mod-relative locations.
std::filesystem::path R5Provider_FindConverterExe(
	const std::filesystem::path& envOverride,
	const std::filesystem::path& exeDir,
	const std::filesystem::path& modDir);

// Scans <cacheRoot>/maps/*.bsp and returns lowercase map stems.
std::unordered_set<std::string> R5Provider_ScanCachedMaps(const std::filesystem::path& cacheRoot);

// Resolves a normalized R5-managed relative path to an existing regular file under cacheRoot.
bool R5Provider_ResolveCachedFile(
	const std::filesystem::path& cacheRoot,
	std::string_view svNormalizedPath,
	char* pszOutFullPath,
	size_t nOutSize);

// Appends deduplicated '<map>.bsp' entries matching svPattern from installed and cached maps.
void R5Provider_ListMaps(
	std::string_view svDirectory,
	std::string_view svPattern,
	const std::vector<std::string>& installedMaps,
	const std::unordered_set<std::string>& cachedMaps,
	std::vector<std::string>& vecOut);

#endif // R5PROVIDER_CORE_H
