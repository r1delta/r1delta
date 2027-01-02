//===========================================================================//
//
// Purpose: Discovers a mounted R5Reloaded / Apex Legends installation and
//          enumerates its convertible maps (rBSP v47 + RPak v8).
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/r5reloaded_install.h"
#include "vpklib/packedstore.h"
#include <algorithm>
#include <fstream>
#include <unordered_set>

constexpr char R5INSTALL_ENV_PATH[] = "R1DELTA_R5_PATH";
constexpr std::string_view R5INSTALL_VPK_PREFIX = "englishclient_";
constexpr std::string_view R5INSTALL_VPK_SUFFIX = ".bsp.pak000_dir.vpk";
constexpr unsigned int R5INSTALL_DRIVE_COUNT = 26;
constexpr uint32 RPAK_MAGIC_LE = 0x6B615052u; // 'RPak'

struct R5InstallState_t
{
	std::filesystem::path m_Root;
	std::string m_svFoundVia;
	std::string m_svProblem;
	std::vector<std::string> m_vecMaps;
	std::unordered_set<std::string> m_MapSet;
};

static std::once_flag s_R5InstallOnce;
static R5InstallState_t s_R5Install;

static std::string R5Install_Lower(std::string svValue)
{
	for (char& c : svValue)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return svValue;
}

std::string R5Install_NormalizeMapName(std::string_view svMapName)
{
	if (svMapName.size() >= 5 && (_strnicmp(svMapName.data(), "maps/", 5) == 0 || _strnicmp(svMapName.data(), "maps\\", 5) == 0))
		svMapName.remove_prefix(5);
	if (svMapName.size() >= 4 && _stricmp(svMapName.data() + svMapName.size() - 4, ".bsp") == 0)
		svMapName.remove_suffix(4);
	return R5Install_Lower(std::string(svMapName));
}

static bool R5Install_IsFile(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::is_regular_file(path, error) && !error;
}

bool R5Install_IsCompleteRpakFile(const std::filesystem::path& path)
{
	std::ifstream f(path, std::ios::binary);
	if (!f)
		return false;
	uint8 header[0x54] = {};
	if (!f.read(reinterpret_cast<char*>(header), sizeof(header)))
		return false;
	uint32 nMagic = 0;
	uint16 nVersion = 0;
	uint16 nPatchIndex = 0;
	memcpy(&nMagic, header + 0x00, sizeof(nMagic));
	memcpy(&nVersion, header + 0x04, sizeof(nVersion));
	memcpy(&nPatchIndex, header + 0x50, sizeof(nPatchIndex));
	return nMagic == RPAK_MAGIC_LE && nVersion == 8 && nPatchIndex == 0;
}

static bool R5Install_HasCompleteMapRpak(const std::filesystem::path& pakDir, const std::string& svMapLower)
{
	std::error_code error;
	for (std::filesystem::directory_iterator it(pakDir, error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = R5Install_Lower(it->path().filename().string());
		if (svName.size() < svMapLower.size() + 5 || svName.compare(0, svMapLower.size(), svMapLower) != 0)
			continue;
		if (svName.compare(svName.size() - 5, 5, ".rpak") != 0)
			continue;
		const char chAfter = svName[svMapLower.size()];
		if (chAfter != '.' && chAfter != '(')
			continue;
		if (R5Install_IsCompleteRpakFile(it->path()))
			return true;
	}
	return false;
}

static bool R5Install_HasCompleteLevelSettingsRpak(const std::filesystem::path& root, const std::filesystem::path& pakDir, const std::string& svMapLower)
{
	const std::filesystem::path kvCands[] = {
		root / "platform" / "scripts" / "levels" / "settings" / (svMapLower + ".kv"),
		root / "scripts" / "levels" / "settings" / (svMapLower + ".kv"),
	};
	for (const auto& kvPath : kvCands)
	{
		std::ifstream f(kvPath);
		if (!f)
			continue;
		std::string svText((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		// Strip // line comments
		for (size_t pos = 0; (pos = svText.find("//", pos)) != std::string::npos; )
		{
			const size_t eol = svText.find('\n', pos);
			svText.erase(pos, eol == std::string::npos ? svText.size() - pos : eol - pos);
		}
		const std::string svLower = R5Install_Lower(svText);
		const size_t pakListPos = svLower.find("\"paklist\"");
		if (pakListPos == std::string::npos)
			continue;
		const size_t openBrace = svLower.find('{', pakListPos);
		const size_t closeBrace = openBrace != std::string::npos ? svLower.find('}', openBrace) : std::string::npos;
		if (openBrace == std::string::npos || closeBrace == std::string::npos)
			continue;

		size_t cur = openBrace + 1;
		while (cur < closeBrace)
		{
			const size_t q1 = svLower.find('"', cur);
			if (q1 == std::string::npos || q1 >= closeBrace)
				break;
			const size_t q2 = svLower.find('"', q1 + 1);
			if (q2 == std::string::npos || q2 >= closeBrace)
				break;
			const size_t q3 = svLower.find('"', q2 + 1);
			if (q3 == std::string::npos || q3 >= closeBrace)
				break;
			const size_t q4 = svLower.find('"', q3 + 1);
			if (q4 == std::string::npos || q4 >= closeBrace)
				break;
			const std::string svPak = svLower.substr(q1 + 1, q2 - q1 - 1);
			const std::string svMode = svLower.substr(q3 + 1, q4 - q3 - 1);
			cur = q4 + 1;
			if (svMode == "0" || svPak.size() <= 5 || svPak.compare(svPak.size() - 5, 5, ".rpak") != 0)
				continue;
			const std::string svStem = svPak.substr(0, svPak.size() - 5);
			if (R5Install_HasCompleteMapRpak(pakDir, svStem))
				return true;
		}
	}
	return false;
}

bool R5Install_IsValidRoot(const std::filesystem::path& root)
{
	if (root.empty() || R5Install_IsFile(root / "r1" / "gameinfo.txt"))
		return false;
	const std::filesystem::path pakDir = root / "paks" / "Win64";
	const std::filesystem::path vpkDir = root / "vpk";
	std::error_code error;
	if (!std::filesystem::is_directory(pakDir, error) || !std::filesystem::is_directory(vpkDir, error))
		return false;
	if (!R5Install_IsFile(pakDir / "common.rpak") && !R5Install_IsFile(pakDir / "common_mp.rpak"))
		return false;
	for (std::filesystem::directory_iterator it(vpkDir, error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = R5Install_Lower(it->path().filename().string());
		if (svName.size() > R5INSTALL_VPK_PREFIX.size() + R5INSTALL_VPK_SUFFIX.size()
			&& svName.compare(0, R5INSTALL_VPK_PREFIX.size(), R5INSTALL_VPK_PREFIX) == 0
			&& svName.compare(svName.size() - R5INSTALL_VPK_SUFFIX.size(), R5INSTALL_VPK_SUFFIX.size(), R5INSTALL_VPK_SUFFIX) == 0)
		{
			return true;
		}
	}
	return false;
}

static std::string R5Install_ReadRegPath()
{
	HKEY hKey = nullptr;
	if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\R1Delta", 0, KEY_READ, &hKey) != ERROR_SUCCESS)
		return {};
	DWORD nType = 0;
	DWORD nBytes = 0;
	LONG nStatus = RegQueryValueExA(hKey, "R5ReloadedPath", nullptr, &nType, nullptr, &nBytes);
	if (nStatus != ERROR_SUCCESS || nType != REG_SZ || nBytes < 2)
	{
		RegCloseKey(hKey);
		return {};
	}
	std::vector<char> buf(nBytes + 1, '\0');
	nStatus = RegQueryValueExA(hKey, "R5ReloadedPath", nullptr, &nType, reinterpret_cast<BYTE*>(buf.data()), &nBytes);
	RegCloseKey(hKey);
	return nStatus == ERROR_SUCCESS ? std::string(buf.data()) : std::string();
}

std::vector<std::string> R5Install_DiscoverMapsInRoot(const std::filesystem::path& root)
{
	std::vector<std::string> vecMaps;
	std::unordered_set<std::string> seen;
	const std::filesystem::path vpkDir = root / "vpk";
	const std::filesystem::path pakDir = root / "paks" / "Win64";
	std::error_code error;
	for (std::filesystem::directory_iterator it(vpkDir, error), end; !error && it != end; it.increment(error))
	{
		if (!it->is_regular_file(error))
			continue;
		const std::string svName = R5Install_Lower(it->path().filename().string());
		if (svName.size() <= R5INSTALL_VPK_PREFIX.size() + R5INSTALL_VPK_SUFFIX.size())
			continue;
		if (svName.compare(0, R5INSTALL_VPK_PREFIX.size(), R5INSTALL_VPK_PREFIX) != 0)
			continue;
		if (svName.compare(svName.size() - R5INSTALL_VPK_SUFFIX.size(), R5INSTALL_VPK_SUFFIX.size(), R5INSTALL_VPK_SUFFIX) != 0)
			continue;

		const std::string svMap = svName.substr(R5INSTALL_VPK_PREFIX.size(),
			svName.size() - R5INSTALL_VPK_PREFIX.size() - R5INSTALL_VPK_SUFFIX.size());
		if (svMap == "mp_common" || svMap == "frontend" || svMap == "mp_lobby")
			continue;
		if (!R5Install_HasCompleteMapRpak(pakDir, svMap)
			&& !R5Install_HasCompleteLevelSettingsRpak(root, pakDir, svMap))
			continue;

		if (seen.insert(svMap).second)
			vecMaps.push_back(svMap);
	}
	std::sort(vecMaps.begin(), vecMaps.end());
	return vecMaps;
}

static void R5Install_ScanMaps(R5InstallState_t& state)
{
	state.m_vecMaps = R5Install_DiscoverMapsInRoot(state.m_Root);
	state.m_MapSet.clear();
	state.m_MapSet.insert(state.m_vecMaps.begin(), state.m_vecMaps.end());
}

static void R5Install_Discover()
{
	std::call_once(s_R5InstallOnce, []()
	{
		auto tryCandidate = [](const std::filesystem::path& cand, const char* pszVia) -> bool
		{
			if (!R5Install_IsValidRoot(cand))
				return false;
			s_R5Install.m_Root = cand;
			s_R5Install.m_svFoundVia = pszVia;
			R5Install_ScanMaps(s_R5Install);
			Msg(eDLL_T::FS, "Mounted R5Reloaded install '%s' (%s): %zu convertible map(s)\n",
				VPK_PathToString(s_R5Install.m_Root).c_str(), pszVia, s_R5Install.m_vecMaps.size());
			return true;
		};

		wchar_t szEnv[MAX_PATH] = {};
		const DWORD nEnv = GetEnvironmentVariableW(L"R1DELTA_R5_PATH", szEnv, MAX_PATH);
		if (nEnv && nEnv < MAX_PATH)
		{
			if (tryCandidate(std::filesystem::path(szEnv), R5INSTALL_ENV_PATH))
				return;
			s_R5Install.m_svProblem = "R1DELTA_R5_PATH does not point to a valid R5Reloaded install (needs vpk\\englishclient_*.bsp.pak000_dir.vpk and paks\\Win64\\common*.rpak)";
			Warning(eDLL_T::FS, "%s\n", s_R5Install.m_svProblem.c_str());
			return;
		}

		const std::string svReg = R5Install_ReadRegPath();
		if (!svReg.empty() && tryCandidate(std::filesystem::path(svReg), "HKCU\\Software\\R1Delta\\R5ReloadedPath"))
			return;

		static const wchar_t* const s_wszSubdirs[] = {
			L"R5Reloaded",
			L"Games\\R5Reloaded",
			L"r5reloaded",
			L"Apex",
		};
		const DWORD nDrives = GetLogicalDrives();
		for (unsigned int i = 0; i < R5INSTALL_DRIVE_COUNT; ++i)
		{
			if (!(nDrives & (1u << i)))
				continue;
			wchar_t wszDrive[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
			if (GetDriveTypeW(wszDrive) != DRIVE_FIXED)
				continue;
			const std::filesystem::path driveRoot(wszDrive);
			for (const wchar_t* const wszSub : s_wszSubdirs)
			{
				if (tryCandidate(driveRoot / wszSub, "drive scan"))
					return;
			}
		}

		s_R5Install.m_svProblem = "No R5Reloaded install found (set R1DELTA_R5_PATH or HKCU\\Software\\R1Delta\\R5ReloadedPath)";
	});
}

const std::filesystem::path& R5Install_GetRoot()
{
	R5Install_Discover();
	return s_R5Install.m_Root;
}

const std::vector<std::string>& R5Install_GetMaps()
{
	R5Install_Discover();
	return s_R5Install.m_vecMaps;
}

bool R5Install_IsMapInstalled(const std::string_view svMapName)
{
	R5Install_Discover();
	if (s_R5Install.m_MapSet.empty())
		return false;
	return s_R5Install.m_MapSet.count(R5Install_NormalizeMapName(svMapName)) > 0;
}

bool R5Install_GetStatus(std::string& svRoot, std::string& svProblem)
{
	R5Install_Discover();
	svRoot = VPK_PathToString(s_R5Install.m_Root);
	svProblem = s_R5Install.m_svProblem;
	return !s_R5Install.m_Root.empty();
}
