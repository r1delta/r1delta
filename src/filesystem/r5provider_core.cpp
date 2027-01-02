//===========================================================================//
//
// Purpose: Engine-free path normalization, cache validation, map listing,
//          and converter argument construction for the R5 map provider.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/r5provider_core.h"
#include "vpklib/packedstore.h"

#include <cctype>
#include <cstring>

static std::string R5ProviderCore_Lower(const std::string_view sv)
{
	std::string out(sv);
	for (char& c : out)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return out;
}

static bool R5ProviderCore_IsFile(const std::filesystem::path& p)
{
	std::error_code ec;
	return std::filesystem::is_regular_file(p, ec) && !ec;
}

static bool R5ProviderCore_HasParentTraversal(const std::string_view svNorm)
{
	size_t pos = 0;
	while (pos <= svNorm.size())
	{
		const size_t sep = svNorm.find_first_of("/\\", pos);
		const std::string_view part = (sep == std::string_view::npos)
			? svNorm.substr(pos)
			: svNorm.substr(pos, sep - pos);
		if (part == "..")
			return true;
		if (sep == std::string_view::npos)
			break;
		pos = sep + 1;
	}
	return false;
}

std::string R5Provider_NormalizeMapName(std::string_view svMapName)
{
	if (svMapName.size() >= 5 && (_strnicmp(svMapName.data(), "maps/", 5) == 0 || _strnicmp(svMapName.data(), "maps\\", 5) == 0))
		svMapName.remove_prefix(5);
	if (svMapName.size() >= 4 && _stricmp(svMapName.data() + svMapName.size() - 4, ".bsp") == 0)
		svMapName.remove_suffix(4);
	return R5ProviderCore_Lower(svMapName);
}

bool R5Provider_IsManagedPrefix(const std::string_view svNormalizedPath)
{
	return svNormalizedPath.starts_with("maps/")
		|| svNormalizedPath.starts_with("materials/r5w/")
		|| svNormalizedPath.starts_with("materials/r5m/")
		|| svNormalizedPath.starts_with("materials/r5t/")
		|| svNormalizedPath.starts_with("materials/correction/")
		|| svNormalizedPath.starts_with("materials/world/")
		|| svNormalizedPath.starts_with("models/r5/");
}

bool R5Provider_ExtractMapFromPath(const std::string_view svNormalizedPath, std::string& svMapOut, bool& bIsBsp)
{
	bIsBsp = false;
	svMapOut.clear();
	if (!svNormalizedPath.starts_with("maps/"))
		return false;
	const std::string_view svFile = svNormalizedPath.substr(5);
	if (svFile.find('/') != std::string_view::npos || svFile.find('\\') != std::string_view::npos)
		return false;

	if (svFile.ends_with(".bsp"))
	{
		svMapOut.assign(svFile.substr(0, svFile.size() - 4));
		bIsBsp = true;
		return !svMapOut.empty();
	}
	if (svFile.ends_with(".wprops"))
	{
		svMapOut.assign(svFile.substr(0, svFile.size() - 7));
		return !svMapOut.empty();
	}
	if (svFile.ends_with(".ent"))
	{
		static const std::string_view s_Suffixes[] = { "_env.ent", "_fx.ent", "_script.ent", "_snd.ent", "_spawn.ent" };
		for (const std::string_view suf : s_Suffixes)
		{
			if (svFile.size() > suf.size() && svFile.ends_with(suf))
			{
				svMapOut.assign(svFile.substr(0, svFile.size() - suf.size()));
				return true;
			}
		}
	}
	return false;
}

bool R5Provider_WildcardMatch(const std::string_view svPattern, const std::string_view svName)
{
	size_t pi = 0;
	size_t ni = 0;
	size_t starP = std::string_view::npos;
	size_t starN = 0;
	while (ni < svName.size())
	{
		if (pi < svPattern.size() && (svPattern[pi] == '?' || tolower(static_cast<unsigned char>(svPattern[pi])) == tolower(static_cast<unsigned char>(svName[ni]))))
		{
			++pi;
			++ni;
		}
		else if (pi < svPattern.size() && svPattern[pi] == '*')
		{
			starP = pi++;
			starN = ni;
		}
		else if (starP != std::string_view::npos)
		{
			pi = starP + 1;
			ni = ++starN;
		}
		else
		{
			return false;
		}
	}
	while (pi < svPattern.size() && svPattern[pi] == '*')
		++pi;
	return pi == svPattern.size();
}

std::wstring R5Provider_QuoteArg(const std::wstring_view wsArg)
{
	std::wstring out = L"\"";
	size_t nBackslashes = 0;
	for (const wchar_t c : wsArg)
	{
		if (c == L'\\')
		{
			++nBackslashes;
			continue;
		}
		if (c == L'"')
		{
			out.append(nBackslashes * 2 + 1, L'\\');
			out.push_back(L'"');
			nBackslashes = 0;
			continue;
		}
		if (nBackslashes > 0)
		{
			out.append(nBackslashes, L'\\');
			nBackslashes = 0;
		}
		out.push_back(c);
	}
	if (nBackslashes > 0)
		out.append(nBackslashes * 2, L'\\');
	out.push_back(L'"');
	return out;
}

std::wstring R5Provider_BuildConvertCommand(const R5ProviderConvertArgs_t& args)
{
	const std::wstring wsMap(args.m_svMapName.begin(), args.m_svMapName.end());
	std::wstring wsCmd = R5Provider_QuoteArg(args.m_ConverterExe.wstring())
		+ L" " + R5Provider_QuoteArg(args.m_InstallRoot.wstring())
		+ L" " + wsMap
		+ L" " + R5Provider_QuoteArg(args.m_CacheRoot.wstring())
		+ L" --work " + R5Provider_QuoteArg(args.m_WorkDir.wstring())
		+ L" --cache " + R5Provider_QuoteArg(args.m_RpakCacheDir.wstring())
		+ L" --wide-props --cloud-mask --color-correction --reuse-existing --no-prune --skip-validate";

	std::error_code ec;
	if (!args.m_StockVpkDir.empty() && std::filesystem::is_directory(args.m_StockVpkDir, ec) && !ec)
		wsCmd += L" --stock-vpk " + R5Provider_QuoteArg(args.m_StockVpkDir.wstring());
	return wsCmd;
}

std::filesystem::path R5Provider_FindConverterExe(
	const std::filesystem::path& envOverride,
	const std::filesystem::path& exeDir,
	const std::filesystem::path& modDir)
{
	if (!envOverride.empty() && R5ProviderCore_IsFile(envOverride))
		return envOverride;

	const std::filesystem::path cands[] = {
		exeDir.empty() ? std::filesystem::path() : exeDir / "r5conv_native.exe",
		exeDir.empty() ? std::filesystem::path() : exeDir / "tools" / "r5conv" / "native" / "r5conv_native.exe",
		modDir.empty() ? std::filesystem::path() : modDir / "r5conv_native.exe",
		modDir.empty() ? std::filesystem::path() : modDir / "tools" / "r5conv" / "native" / "r5conv_native.exe",
		modDir.empty() ? std::filesystem::path() : modDir.parent_path() / "tools" / "r5conv" / "native" / "r5conv_native.exe",
	};
	for (const auto& c : cands)
	{
		if (!c.empty() && R5ProviderCore_IsFile(c))
			return c;
	}
	return {};
}

std::unordered_set<std::string> R5Provider_ScanCachedMaps(const std::filesystem::path& cacheRoot)
{
	std::unordered_set<std::string> out;
	if (cacheRoot.empty())
		return out;

	std::error_code ec;
	const std::filesystem::path mapsDir = cacheRoot / "maps";
	if (!std::filesystem::is_directory(mapsDir, ec) || ec)
		return out;

	for (std::filesystem::directory_iterator it(mapsDir, ec), end; !ec && it != end; it.increment(ec))
	{
		if (!it->is_regular_file(ec))
			continue;
		const std::string svExt = R5ProviderCore_Lower(it->path().extension().string());
		if (svExt == ".bsp")
			out.insert(R5ProviderCore_Lower(it->path().stem().string()));
	}
	return out;
}

bool R5Provider_ResolveCachedFile(
	const std::filesystem::path& cacheRoot,
	const std::string_view svNormalizedPath,
	char* const pszOutFullPath,
	const size_t nOutSize)
{
	if (cacheRoot.empty() || !pszOutFullPath || !nOutSize || !R5Provider_IsManagedPrefix(svNormalizedPath))
		return false;
	if (R5ProviderCore_HasParentTraversal(svNormalizedPath))
		return false;

	std::filesystem::path fullPath = cacheRoot;
	fullPath /= std::filesystem::path(svNormalizedPath);
	const std::string svFull = VPK_PathToString(fullPath);
	if (svFull.empty() || svFull.size() >= nOutSize)
		return false;

	const DWORD attrs = GetFileAttributesA(svFull.c_str());
	if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
		return false;

	memcpy(pszOutFullPath, svFull.c_str(), svFull.size() + 1);
	return true;
}

void R5Provider_ListMaps(
	const std::string_view svDirectory,
	const std::string_view svPattern,
	const std::vector<std::string>& installedMaps,
	const std::unordered_set<std::string>& cachedMaps,
	std::vector<std::string>& vecOut)
{
	if (svDirectory != "maps")
		return;

	std::unordered_set<std::string> seen;
	for (const std::string& svMap : installedMaps)
	{
		const std::string svBsp = svMap + ".bsp";
		if (R5Provider_WildcardMatch(svPattern, svBsp) && seen.insert(svMap).second)
			vecOut.push_back(svBsp);
	}
	for (const std::string& svMap : cachedMaps)
	{
		const std::string svBsp = svMap + ".bsp";
		if (R5Provider_WildcardMatch(svPattern, svBsp) && seen.insert(svMap).second)
			vecOut.push_back(svBsp);
	}
}
