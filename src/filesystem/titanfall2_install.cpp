//===========================================================================//
//
// Purpose: Finds the player's Titanfall 2 install and reads its VPK archives
//          (survey unit U2).
//
// Search order (the launcher's TitanfallLocator.FindTitanfall2 uses the same):
//   1. env R1DELTA_TITANFALL2_PATH. On a dedicated server an invalid path
//      ends the search; on a client it is skipped with a warning.
//   2. HKLM\SOFTWARE\Respawn\Titanfall2 "Install Dir"
//   3. uninstall entries: the EA product GUID, "Steam App 1237970", or a
//      display name that reads Titanfall 2
//   4. Steam libraries (libraryfolders.vdf, appmanifest_1237970.acf)
//   5. Titanfall2 / "Titanfall 2" below well-known folders of each fixed drive
// A candidate needs bin\x64_retail\rtech_game.dll, a *client_mp_common
// directory VPK and its first archive, at least one .rpak in r2\paks\Win64
// and no r1\gameinfo.txt; a client also needs per-map texture packs.
//
// Origin: R1Delta engine/filesystem/r2_map_provider.cpp DiscoverR2Install.
//
//===========================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/titanfall2_install.h"
#include "engine/modelloader.h"
#include <algorithm>
#include <fstream>
#include <unordered_set>

constexpr char R2INSTALL_ENV_PATH[] = "R1DELTA_TITANFALL2_PATH";
constexpr std::string_view R2INSTALL_COMMON_VPK_SUFFIX = "client_mp_common.bsp.pak000_dir.vpk";
constexpr std::string_view R2INSTALL_EA_PRODUCT_GUID = "{4bd80373-fee7-45b6-8249-6e8e98717405}";
constexpr std::string_view R2INSTALL_STEAM_KEY = "steam app 1237970";
constexpr size_t R2INSTALL_MAX_ENV_PATH = 32768;
constexpr unsigned int R2INSTALL_DRIVE_COUNT = 26;

struct R2InstallStatus_t
{
	std::filesystem::path m_Root;
	std::string m_svFoundVia;
	std::string m_svProblem;
};

static std::once_flag s_InstallOnce;
static R2InstallStatus_t s_Install;

static std::mutex s_VpkMutex;
static std::unordered_map<std::wstring, std::shared_ptr<const CPackedStore>> s_Vpks;

static std::string R2Install_Lower(std::string svValue)
{
	for (char& c : svValue)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return svValue;
}

static bool R2Install_IsFile(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::is_regular_file(path, error) && !error;
}

static std::string R2Install_ReadRegistryString(HKEY hRoot, const char* pszKey, const char* pszValue, const REGSAM view)
{
	HKEY hKey = nullptr;
	if (RegOpenKeyExA(hRoot, pszKey, 0, KEY_READ | view, &hKey) != ERROR_SUCCESS)
		return {};

	DWORD nType = 0;
	DWORD nBytes = 0;
	LONG nStatus = RegQueryValueExA(hKey, pszValue, nullptr, &nType, nullptr, &nBytes);
	if (nStatus != ERROR_SUCCESS || (nType != REG_SZ && nType != REG_EXPAND_SZ) || nBytes < 2)
	{
		RegCloseKey(hKey);
		return {};
	}

	std::vector<char> value(nBytes + 1, '\0');
	nStatus = RegQueryValueExA(hKey, pszValue, nullptr, &nType, reinterpret_cast<BYTE*>(value.data()), &nBytes);
	RegCloseKey(hKey);
	if (nStatus != ERROR_SUCCESS)
		return {};

	std::string svResult(value.data());
	if (nType == REG_EXPAND_SZ)
	{
		std::vector<char> expanded(R2INSTALL_MAX_ENV_PATH, '\0');
		const DWORD nWritten = ExpandEnvironmentStringsA(svResult.c_str(), expanded.data(), static_cast<DWORD>(expanded.size()));
		if (!nWritten || nWritten >= expanded.size())
			return {};
		svResult.assign(expanded.data());
	}
	return svResult;
}

// Quoted tokens of a Valve KeyValues text file (libraryfolders.vdf, *.acf).
static std::vector<std::string> R2Install_ReadVdfTokens(const std::filesystem::path& path)
{
	std::ifstream input(path, std::ios::binary);
	if (!input)
		return {};

	const std::string svText((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	std::vector<std::string> vecTokens;
	for (size_t i = 0; i < svText.size();)
	{
		if (svText[i] != '"')
		{
			++i;
			continue;
		}
		++i;
		std::string svToken;
		while (i < svText.size() && svText[i] != '"')
		{
			if (svText[i] == '\\' && i + 1 < svText.size() && (svText[i + 1] == '\\' || svText[i + 1] == '"'))
			{
				svToken.push_back(svText[i + 1]);
				i += 2;
				continue;
			}
			svToken.push_back(svText[i++]);
		}
		if (i < svText.size())
			++i;
		vecTokens.push_back(std::move(svToken));
	}
	return vecTokens;
}

static bool R2Install_HasCommonVpk(const std::filesystem::path& vpkDir)
{
	std::error_code error;
	for (std::filesystem::directory_iterator it(vpkDir, error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = R2Install_Lower(it->path().filename().string());
		if (svName.size() >= R2INSTALL_COMMON_VPK_SUFFIX.size()
			&& svName.compare(svName.size() - R2INSTALL_COMMON_VPK_SUFFIX.size(), R2INSTALL_COMMON_VPK_SUFFIX.size(), R2INSTALL_COMMON_VPK_SUFFIX) == 0
			&& R2Install_IsFile(it->path()))
		{
			return true;
		}
	}
	return false;
}

static bool R2Install_IsValid(const std::filesystem::path& root)
{
	if (root.empty()
		|| !R2Install_IsFile(root / "bin" / "x64_retail" / "rtech_game.dll")
		|| !R2Install_HasCommonVpk(root / "vpk")
		|| !R2Install_IsFile(root / "vpk" / "client_mp_common.bsp.pak000_000.vpk")
		|| R2Install_IsFile(root / "r1" / "gameinfo.txt"))
	{
		return false;
	}

	std::error_code error;
	for (std::filesystem::directory_iterator it(root / "r2" / "paks" / "Win64", error), end; !error && it != end; it.increment(error))
	{
		if (R2Install_Lower(it->path().extension().string()) == ".rpak")
			return true;
	}
	return false;
}

// '<map>.rpak' or '<map>(NN).rpak': the map's world and prop textures.
static bool R2Install_HasMapRpak(const std::filesystem::path& root, const std::string_view svMap)
{
	const std::string svLowerMap = R2Install_Lower(std::string(svMap));
	std::error_code error;
	for (std::filesystem::directory_iterator it(root / "r2" / "paks" / "Win64", error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = R2Install_Lower(it->path().filename().string());
		if (svName.size() >= svLowerMap.size() + 5 && svName.compare(0, svLowerMap.size(), svLowerMap) == 0
			&& (svName[svLowerMap.size()] == '(' || svName.compare(svLowerMap.size(), std::string::npos, ".rpak") == 0)
			&& svName.compare(svName.size() - 5, 5, ".rpak") == 0)
		{
			return true;
		}
	}
	return false;
}

// Empty when the install can texture the maps. A dedicated-server file set
// (every VPK, no per-map rpak) passes R2Install_IsValid but draws magenta.
static std::string R2Install_ClientProblem(const std::filesystem::path& root)
{
	const char* const* ppszMaps = nullptr;
	const size_t nMaps = CModelLoader::GetTitanfall2Maps(ppszMaps);
	for (size_t i = 0; i < nMaps; ++i)
	{
		if (R2Install_HasMapRpak(root, ppszMaps[i]))
			return {};
	}
	return "it has no map texture packs (r2/paks/Win64/mp_*.rpak): this is a dedicated-server file set, not the full game";
}

static std::string R2Install_Trim(std::string svValue)
{
	const auto isTrim = [](const unsigned char c) { return isspace(c) != 0 || c == '"'; };
	while (!svValue.empty() && isTrim(static_cast<unsigned char>(svValue.back())))
		svValue.pop_back();
	size_t nFirst = 0;
	while (nFirst < svValue.size() && isTrim(static_cast<unsigned char>(svValue[nFirst])))
		++nFirst;
	return svValue.substr(nFirst);
}

// A directory, or a file inside the install, as a trimmed absolute directory.
static std::filesystem::path R2Install_NormalizeRoot(const std::string& svText)
{
	const std::string svTrimmed = R2Install_Trim(svText);
	if (svTrimmed.empty())
		return {};

	std::error_code error;
	std::filesystem::path full = std::filesystem::absolute(svTrimmed, error).lexically_normal();
	if (error)
		return {};
	if (R2Install_IsFile(full))
		full = full.parent_path();
	while (full.has_relative_path() && (full.native().back() == L'\\' || full.native().back() == L'/'))
		full = full.native().substr(0, full.native().size() - 1);
	return full;
}

// The launcher's ^Titanfall\S{0,3}\s*2\b (case-insensitive): the EA installer
// writes a mangled trademark sign, so the name can be "TitanfallT 2".
static bool R2Install_IsTitanfall2Name(const std::string& svName)
{
	constexpr std::string_view svPrefix = "titanfall";
	if (svName.size() < svPrefix.size() + 1 || R2Install_Lower(svName.substr(0, svPrefix.size())) != svPrefix)
		return false;

	const auto isSpace = [](const char c) { return isspace(static_cast<unsigned char>(c)) != 0; };
	for (size_t nSkipped = 0; nSkipped <= 3; ++nSkipped)
	{
		size_t nAt = svPrefix.size();
		bool bOk = true;
		for (size_t i = 0; i < nSkipped; ++i, ++nAt)
		{
			if (nAt >= svName.size() || isSpace(svName[nAt]))
			{
				bOk = false;
				break;
			}
		}
		if (!bOk)
			continue;
		while (nAt < svName.size() && isSpace(svName[nAt]))
			++nAt;
		if (nAt >= svName.size() || svName[nAt] != '2')
			continue;
		++nAt;
		if (nAt == svName.size() || !(isalnum(static_cast<unsigned char>(svName[nAt])) || svName[nAt] == '_'))
			return true;
	}
	return false;
}

static std::vector<std::string> R2Install_RespawnRegistryCandidates()
{
	std::vector<std::string> vecInstalls;
	for (const REGSAM view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
	{
		std::string svInstall = R2Install_ReadRegistryString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Respawn\\Titanfall2", "Install Dir", view);
		if (!R2Install_Trim(svInstall).empty())
			vecInstalls.push_back(std::move(svInstall));
	}
	return vecInstalls;
}

static std::vector<std::string> R2Install_UninstallCandidates()
{
	constexpr char szUninstall[] = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
	std::vector<std::string> vecLocations;

	for (const REGSAM view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
	{
		HKEY hUninstall = nullptr;
		if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, szUninstall, 0, KEY_READ | view, &hUninstall) != ERROR_SUCCESS)
			continue;

		for (DWORD nIndex = 0;; ++nIndex)
		{
			char szName[512] = {};
			DWORD nNameLength = static_cast<DWORD>(sizeof(szName));
			const LONG nStatus = RegEnumKeyExA(hUninstall, nIndex, szName, &nNameLength, nullptr, nullptr, nullptr, nullptr);
			if (nStatus == ERROR_NO_MORE_ITEMS)
				break;
			if (nStatus != ERROR_SUCCESS)
				continue;

			const std::string svSubKey = std::string(szUninstall) + "\\" + szName;
			const std::string svLowerName = R2Install_Lower(szName);
			const bool bKnown = svLowerName == R2INSTALL_EA_PRODUCT_GUID || svLowerName == R2INSTALL_STEAM_KEY;
			if (!bKnown && !R2Install_IsTitanfall2Name(R2Install_ReadRegistryString(HKEY_LOCAL_MACHINE, svSubKey.c_str(), "DisplayName", view)))
				continue;

			std::string svLocation = R2Install_ReadRegistryString(HKEY_LOCAL_MACHINE, svSubKey.c_str(), "InstallLocation", view);
			if (!R2Install_Trim(svLocation).empty())
				vecLocations.push_back(std::move(svLocation));
		}
		RegCloseKey(hUninstall);
	}
	return vecLocations;
}

static std::vector<std::string> R2Install_SteamCandidates()
{
	struct RegistryLocation_t { HKEY m_hRoot; const char* m_pszKey; };
	const RegistryLocation_t locations[] =
	{
		{ HKEY_LOCAL_MACHINE, "SOFTWARE\\Valve\\Steam" },
		{ HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Valve\\Steam" },
		{ HKEY_CURRENT_USER, "Software\\Valve\\Steam" },
	};

	std::vector<std::filesystem::path> vecLibraries;
	for (const RegistryLocation_t& location : locations)
	{
		for (const char* pszValue : { "InstallPath", "SteamPath" })
		{
			for (const REGSAM view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
			{
				const std::string svSteam = R2Install_ReadRegistryString(location.m_hRoot, location.m_pszKey, pszValue, view);
				if (R2Install_Trim(svSteam).empty())
					continue;

				const std::filesystem::path steamRoot(svSteam);
				vecLibraries.push_back(steamRoot);

				// Both libraryfolders.vdf layouts: "path" "D:\\Lib" and the older "1" "D:\\Lib".
				const std::vector<std::string> vecTokens = R2Install_ReadVdfTokens(steamRoot / "steamapps" / "libraryfolders.vdf");
				for (size_t i = 0; i + 1 < vecTokens.size(); ++i)
				{
					const bool bNumbered = !vecTokens[i].empty()
						&& std::all_of(vecTokens[i].begin(), vecTokens[i].end(), [](const unsigned char c) { return isdigit(c) != 0; })
						&& vecTokens[i + 1].size() > 2 && vecTokens[i + 1][1] == ':';
					if (vecTokens[i] == "path" || bNumbered)
					{
						vecLibraries.emplace_back(vecTokens[i + 1]);
						++i;
					}
				}
			}
		}
	}

	std::vector<std::string> vecCandidates;
	for (const std::filesystem::path& library : vecLibraries)
	{
		const std::filesystem::path steamApps = library / "steamapps";
		const std::filesystem::path common = steamApps / "common";

		// The manifest names the real folder; the default names cover a deleted manifest.
		const std::vector<std::string> vecManifest = R2Install_ReadVdfTokens(steamApps / "appmanifest_1237970.acf");
		for (size_t i = 0; i + 1 < vecManifest.size(); ++i)
		{
			if (vecManifest[i] == "installdir")
			{
				vecCandidates.push_back((common / vecManifest[i + 1]).string());
				break;
			}
		}
		vecCandidates.push_back((common / "Titanfall2").string());
		vecCandidates.push_back((common / "Titanfall 2").string());
	}
	return vecCandidates;
}

static std::vector<std::string> R2Install_KnownFolderCandidates()
{
	static const char* const s_pszParents[] =
	{
		"", "Games", "Games\\EA", "EA Games", "Program Files\\EA Games", "Program Files (x86)\\Origin Games",
		"Program Files (x86)\\Steam\\steamapps\\common", "SteamLibrary\\steamapps\\common",
	};

	std::vector<std::string> vecCandidates;
	const DWORD nDrives = GetLogicalDrives();
	for (unsigned int i = 0; i < R2INSTALL_DRIVE_COUNT; ++i)
	{
		if (!(nDrives & (1u << i)))
			continue;

		const char szDrive[] = { static_cast<char>('A' + i), ':', '\\', '\0' };
		// Network and optical drives could stall the search.
		const UINT nType = GetDriveTypeA(szDrive);
		if ((nType != DRIVE_FIXED && nType != DRIVE_REMOVABLE) || GetFileAttributesA(szDrive) == INVALID_FILE_ATTRIBUTES)
			continue;

		for (const char* pszParent : s_pszParents)
		{
			for (const char* pszFolder : { "Titanfall2", "Titanfall 2" })
				vecCandidates.push_back((std::filesystem::path(szDrive) / pszParent / pszFolder).string());
		}
	}
	return vecCandidates;
}

static R2InstallStatus_t R2Install_Discover()
{
	R2InstallStatus_t status;
	std::vector<std::string> vecRejected;
	const bool bDrawsMaps = !IsDedicated();

	const auto usable = [&](const std::filesystem::path& root, const char* pszSource)
	{
		if (!R2Install_IsValid(root))
			return false;
		if (bDrawsMaps)
		{
			const std::string svProblem = R2Install_ClientProblem(root);
			if (!svProblem.empty())
			{
				vecRejected.push_back(root.string() + " (" + pszSource + "): " + svProblem);
				return false;
			}
		}
		return true;
	};

	std::vector<char> envPath(R2INSTALL_MAX_ENV_PATH, '\0');
	const DWORD nEnvLength = GetEnvironmentVariableA(R2INSTALL_ENV_PATH, envPath.data(), static_cast<DWORD>(envPath.size()));
	if (nEnvLength)
	{
		const bool bTooLong = nEnvLength >= envPath.size();
		const std::filesystem::path root = bTooLong ? std::filesystem::path() : R2Install_NormalizeRoot(envPath.data());
		if (!root.empty() && usable(root, R2INSTALL_ENV_PATH))
		{
			status.m_Root = root;
			status.m_svFoundVia = R2INSTALL_ENV_PATH;
			return status;
		}

		const std::string svShown = bTooLong ? std::string("<too long>") : std::string(envPath.data());
		if (!bDrawsMaps)
		{
			status.m_svProblem = std::string(R2INSTALL_ENV_PATH) + " (" + svShown + ") is not a valid Titanfall 2 install";
			return status;
		}
		if (vecRejected.empty())
			vecRejected.push_back(svShown + " (" + R2INSTALL_ENV_PATH + "): not a Titanfall 2 install (needs bin/x64_retail/rtech_game.dll, vpk/client_mp_common and r2/paks/Win64/*.rpak)");
		Warning(eDLL_T::FS, "%s is set but cannot be used, searching for the player's own Titanfall 2 install instead: %s\n",
			R2INSTALL_ENV_PATH, vecRejected.back().c_str());
	}

	struct Source_t
	{
		const char* m_pszName;
		std::vector<std::string>(*m_pfnCandidates)();
	};
	static const Source_t s_Sources[] =
	{
		{ "HKLM Respawn\\Titanfall2", R2Install_RespawnRegistryCandidates },
		{ "Uninstall entries", R2Install_UninstallCandidates },
		{ "Steam libraries", R2Install_SteamCandidates },
		{ "known folders", R2Install_KnownFolderCandidates },
	};

	std::unordered_set<std::string> tested;
	for (const Source_t& source : s_Sources)
	{
		for (const std::string& svCandidate : source.m_pfnCandidates())
		{
			const std::filesystem::path root = R2Install_NormalizeRoot(svCandidate);
			if (root.empty() || !tested.insert(R2Install_Lower(root.string())).second)
				continue;
			if (usable(root, source.m_pszName))
			{
				status.m_Root = root;
				status.m_svFoundVia = source.m_pszName;
				return status;
			}
		}
	}

	if (vecRejected.empty())
	{
		status.m_svProblem = "No Titanfall 2 install was found. Install Titanfall 2 (Steam or the EA app) and restart the game; "
			"if it is in a custom folder, set the environment variable R1DELTA_TITANFALL2_PATH to that folder.";
	}
	else
	{
		status.m_svProblem = "The Titanfall 2 install cannot be used: " + vecRejected.front();
		for (size_t i = 1; i < vecRejected.size(); ++i)
			status.m_svProblem += "; " + vecRejected[i];
		status.m_svProblem += ". Install the full game (Steam or the EA app) and restart the game.";
	}
	return status;
}

const std::filesystem::path& R2Install_GetRoot()
{
	std::call_once(s_InstallOnce, []()
	{
		s_Install = R2Install_Discover();
		if (!s_Install.m_Root.empty())
		{
			Msg(eDLL_T::FS, "R2 install mounted for the converted maps: %s (found via %s)\n",
				VPK_PathToString(s_Install.m_Root).c_str(), s_Install.m_svFoundVia.c_str());
		}
		else
		{
			Warning(eDLL_T::FS, "R2 install unavailable for the converted maps. %s\n", s_Install.m_svProblem.c_str());
		}
	});
	return s_Install.m_Root;
}

std::filesystem::path R2Install_GetCommonVpk(const char* pszPackName)
{
	const std::filesystem::path& root = R2Install_GetRoot();
	if (root.empty())
		return {};

	std::filesystem::path pack = root / "vpk" / pszPackName;
	return R2Install_IsFile(pack) ? pack : std::filesystem::path();
}

std::filesystem::path R2Install_GetMapVpk(const std::string_view svMapName)
{
	return R2Install_GetCommonVpk(("englishclient_" + std::string(svMapName) + ".bsp.pak000_dir.vpk").c_str());
}

std::shared_ptr<const CPackedStore> R2Install_OpenVpk(const std::filesystem::path& dirFile)
{
	if (dirFile.empty())
		return nullptr;

	std::lock_guard<std::mutex> lock(s_VpkMutex);
	const auto found = s_Vpks.find(dirFile.native());
	if (found != s_Vpks.end())
		return found->second;

	std::shared_ptr<const CPackedStore> pStore = CPackedStore::CreateFromArchive(dirFile);
	if (!pStore)
		Warning(eDLL_T::FS, "R2 install: '%s' is not a readable VPK directory file\n", VPK_PathToString(dirFile).c_str());

	s_Vpks.emplace(dirFile.native(), pStore);
	return pStore;
}

bool R2Install_GetStatus(std::string& svRoot, std::string& svProblem)
{
	const std::filesystem::path& root = R2Install_GetRoot();

	svRoot = root.empty() ? std::string() : VPK_PathToString(root);
	svProblem = root.empty() ? s_Install.m_svProblem : std::string();
	return !root.empty();
}

//-----------------------------------------------------------------------------
// Purpose: whether the files one converted map cannot be served without are in
//          the install. Every host: the map's BSP package (directory VPK and
//          content chunk, it holds the BSP, entity files and models the
//          converter reads). A client also needs one of the map's own rpaks
//          (materials, models, loading screen); starpaks are never needed
//          (textures fall back to their permanent mips). A dedicated server
//          renders nothing and never opens an rpak, so the dedicated-server
//          file set (no per-map rpak) is complete for it.
//-----------------------------------------------------------------------------
bool R2Install_IsMapInstalled(const std::string_view svMapName, std::string& svMissing)
{
	svMissing.clear();
	const std::filesystem::path& root = R2Install_GetRoot();

	if (root.empty())
	{
		svMissing = "no Titanfall 2 install";
		return false;
	}

	const auto nonEmpty = [](const std::filesystem::path& file)
	{
		std::error_code error;
		return std::filesystem::is_regular_file(file, error) && !error && std::filesystem::file_size(file, error) > 0 && !error;
	};

	const std::string svMap(svMapName);
	const std::string svDirectory = "vpk/englishclient_" + svMap + ".bsp.pak000_dir.vpk";
	const std::string svChunk = "vpk/client_" + svMap + ".bsp.pak000_000.vpk";

	if (!nonEmpty(root / svDirectory))
		svMissing = svDirectory;
	else if (!nonEmpty(root / svChunk))
		svMissing = svChunk;

	if (!svMissing.empty())
		return false;

	if (IsDedicated() || R2Install_HasMapRpak(root, svMap))
		return true;

	svMissing = "r2/paks/Win64/" + svMap + "*.rpak";
	return false;
}
