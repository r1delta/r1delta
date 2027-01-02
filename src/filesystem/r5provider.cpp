//===========================================================================//
//
// Purpose: Fast online conversion and filesystem provider for a mounted
//          R5Reloaded / Apex Legends install.
//
// Environment / configuration:
//   R1DELTA_R5_PATH        Mounted R5Reloaded install directory
//   R5PORT_CACHE_DIR       Shared converted map/model/material tree
//                          (default '<r1delta>\r2port\r5cache\tree')
//   R1DELTA_R5_CONVERTER   Path to r5conv_native.exe (auto-probed)
//
//===========================================================================//
#include "core/stdafx.h"
#include "launcher/launcher.h"
#include "filesystem/r5provider.h"
#include "filesystem/r5provider_core.h"
#include "filesystem/r5reloaded_install.h"
#include "filesystem/negative_path_cache.h"
#include "tier1/cmd.h"
#include "vpklib/packedstore.h"
#include <algorithm>
#include <fstream>
#include <mutex>
#include <unordered_set>

static std::once_flag s_R5CacheOnce;
static std::filesystem::path s_R5CacheRoot;
static std::filesystem::path s_R5ConverterExe;

static std::mutex s_R5ConvertMutex;
static std::unordered_set<std::string> s_R5CachedMaps;
static std::unordered_set<std::string> s_R5FailedMaps;

static std::filesystem::path R5Provider_EnvPath(const wchar_t* wszName)
{
	wchar_t wszValue[MAX_PATH] = {};
	const DWORD nLen = GetEnvironmentVariableW(wszName, wszValue, MAX_PATH);
	return (nLen && nLen < MAX_PATH) ? std::filesystem::path(wszValue) : std::filesystem::path();
}

static bool R5Provider_IsFile(const std::filesystem::path& p)
{
	std::error_code ec;
	return std::filesystem::is_regular_file(p, ec) && !ec;
}


static void R5Provider_Init()
{
	std::call_once(s_R5CacheOnce, []()
	{
		s_R5CacheRoot = R5Provider_EnvPath(L"R5PORT_CACHE_DIR");
		if (s_R5CacheRoot.empty())
		{
			const std::filesystem::path modDir(Launcher_GetModDir());
			if (!modDir.empty())
				s_R5CacheRoot = modDir / "r2port" / "r5cache" / "tree";
		}

		// Locate r5conv_native.exe (env override -> alongside exe/mod -> sibling source tools)
		const std::filesystem::path envConverter = R5Provider_EnvPath(L"R1DELTA_R5_CONVERTER");
		const std::filesystem::path modDir(Launcher_GetModDir());
		wchar_t wszExe[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, wszExe, MAX_PATH);
		const std::filesystem::path exeDir = std::filesystem::path(wszExe).parent_path();
		s_R5ConverterExe = R5Provider_FindConverterExe(envConverter, exeDir, modDir);

		if (!s_R5CacheRoot.empty())
			s_R5CachedMaps = R5Provider_ScanCachedMaps(s_R5CacheRoot);
	});
}

const std::filesystem::path& R5Provider_GetCacheRoot()
{
	R5Provider_Init();
	return s_R5CacheRoot;
}


bool R5Provider_EnsureMapConverted(const std::string_view svMapName, const bool bForceRetry)
{
	R5Provider_Init();
	const std::string svMap = R5Provider_NormalizeMapName(svMapName);
	if (svMap.empty() || s_R5CacheRoot.empty())
		return false;

	std::lock_guard<std::mutex> lock(s_R5ConvertMutex);

	const std::filesystem::path bspPath = s_R5CacheRoot / "maps" / (svMap + ".bsp");
	if (!bForceRetry && R5Provider_IsFile(bspPath))
	{
		s_R5CachedMaps.insert(svMap);
		return true;
	}

	if (!bForceRetry && s_R5FailedMaps.count(svMap) > 0)
		return false;

	if (!R5Install_IsMapInstalled(svMap))
		return false;

	if (s_R5ConverterExe.empty() || !R5Provider_IsFile(s_R5ConverterExe))
	{
		Warning(eDLL_T::FS, "[R5Port] Cannot convert '%s': r5conv_native.exe not found (set R1DELTA_R5_CONVERTER)\n", svMap.c_str());
		s_R5FailedMaps.insert(svMap);
		return false;
	}

	std::error_code ec;
	const std::filesystem::path cacheParent = s_R5CacheRoot.parent_path();
	const std::filesystem::path workDir = cacheParent / "work" / svMap;
	const std::filesystem::path rpakCache = cacheParent / "rpak_dec";
	std::filesystem::create_directories(s_R5CacheRoot, ec);
	std::filesystem::create_directories(workDir, ec);
	std::filesystem::create_directories(rpakCache, ec);

	wchar_t wszExe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, wszExe, MAX_PATH);
	const std::filesystem::path stockVpkDir = std::filesystem::path(wszExe).parent_path() / "vpk";

	R5ProviderConvertArgs_t convArgs;
	convArgs.m_ConverterExe = s_R5ConverterExe;
	convArgs.m_InstallRoot = R5Install_GetRoot();
	convArgs.m_svMapName = svMap;
	convArgs.m_CacheRoot = s_R5CacheRoot;
	convArgs.m_WorkDir = workDir;
	convArgs.m_RpakCacheDir = rpakCache;
	convArgs.m_StockVpkDir = stockVpkDir;
	const std::wstring wsMap(svMap.begin(), svMap.end());
	const std::wstring wsCmd = R5Provider_BuildConvertCommand(convArgs);

	Msg(eDLL_T::FS, "[R5Port] Converting mounted R5Reloaded map '%s' on demand into '%s'...\n",
		svMap.c_str(), VPK_PathToString(s_R5CacheRoot).c_str());

	SECURITY_ATTRIBUTES sa = {};
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	HANDLE hReadPipe = nullptr;
	HANDLE hWritePipe = nullptr;
	if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0))
	{
		Warning(eDLL_T::FS, "[R5Port] CreatePipe failed (%lu)\n", GetLastError());
		s_R5FailedMaps.insert(svMap);
		return false;
	}
	SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

	STARTUPINFOW si = {};
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdOutput = hWritePipe;
	si.hStdError = hWritePipe;
	si.hStdInput = nullptr;

	PROCESS_INFORMATION pi = {};
	std::vector<wchar_t> cmdBuf(wsCmd.begin(), wsCmd.end());
	cmdBuf.push_back(L'\0');

	const BOOL bCreated = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE,
		CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
	CloseHandle(hWritePipe);

	if (!bCreated)
	{
		const DWORD err = GetLastError();
		CloseHandle(hReadPipe);
		Warning(eDLL_T::FS, "[R5Port] Failed to launch converter for '%s' (error %lu). If running in AppContainer, pre-convert with r5port_convert outside sandbox.\n",
			svMap.c_str(), err);
		s_R5FailedMaps.insert(svMap);
		return false;
	}

	// Capture the current thread's main visible window (if any) so we can show live conversion
	// stage/elapsed progress in the title bar and keep Windows's hung-app watchdog satisfied.
	struct R5ProgressWindow_t
	{
		HWND m_hWnd = nullptr;
		std::wstring m_wsOrigTitle;
	} progWin;
	EnumThreadWindows(GetCurrentThreadId(), [](HWND hWnd, LPARAM lParam) -> BOOL
	{
		if (!IsWindowVisible(hWnd) || GetWindow(hWnd, GW_OWNER) != nullptr)
			return TRUE;
		auto* p = reinterpret_cast<R5ProgressWindow_t*>(lParam);
		wchar_t wszTitle[256] = {};
		const int nLen = GetWindowTextW(hWnd, wszTitle, static_cast<int>(std::size(wszTitle)));
		p->m_hWnd = hWnd;
		p->m_wsOrigTitle.assign(wszTitle, nLen > 0 ? static_cast<size_t>(nLen) : 0);
		return FALSE;
	}, reinterpret_cast<LPARAM>(&progWin));

	const ULONGLONG nStartTick = GetTickCount64();
	ULONGLONG nLastTitleTick = 0;
	std::string svStage = "starting";
	std::string svLastTitleStage;

	auto updateWindowTitle = [&](const bool bForce)
	{
		if (!progWin.m_hWnd)
			return;
		const ULONGLONG nNow = GetTickCount64();
		if (!bForce && svStage == svLastTitleStage && (nNow - nLastTitleTick) < 500)
			return;
		nLastTitleTick = nNow;
		svLastTitleStage = svStage;
		const unsigned long long nSec = (nNow - nStartTick) / 1000ULL;
		std::wstring wsStage(svStage.begin(), svStage.end());
		std::wstring wsTitle = progWin.m_wsOrigTitle.empty() ? L"Titanfall" : progWin.m_wsOrigTitle;
		wsTitle += L" - [R5Port converting " + wsMap + L": " + wsStage + L" (" + std::to_wstring(nSec) + L"s)]";
		SetWindowTextW(progWin.m_hWnd, wsTitle.c_str());
	};
	updateWindowTitle(true);

	// Drain converter output non-blockingly while pumping Win32 hung-app heartbeat so Windows
	// never marks the window "Not Responding" during large 64k map conversions.
	std::string svLineBuf;
	char szRead[1024];
	auto drainPipe = [&]() -> bool
	{
		bool bPipeOk = true;
		for (;;)
		{
			DWORD nAvail = 0;
			if (!PeekNamedPipe(hReadPipe, nullptr, 0, nullptr, &nAvail, nullptr))
			{
				bPipeOk = false;
				break;
			}
			if (nAvail == 0)
				break;
			DWORD nRead = 0;
			const DWORD nWant = nAvail < sizeof(szRead) ? nAvail : static_cast<DWORD>(sizeof(szRead));
			if (!ReadFile(hReadPipe, szRead, nWant, &nRead, nullptr) || nRead == 0)
			{
				bPipeOk = false;
				break;
			}
			svLineBuf.append(szRead, nRead);
			size_t nl = 0;
			while ((nl = svLineBuf.find('\n')) != std::string::npos)
			{
				std::string line = svLineBuf.substr(0, nl);
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				if (!line.empty())
				{
					Msg(eDLL_T::FS, "[R5Port] %s\n", line.c_str());
					if (line.size() > 3 && line.compare(0, 3, "== ") == 0)
					{
						svStage = line.substr(3);
						updateWindowTitle(true);
					}
				}
				svLineBuf.erase(0, nl + 1);
			}
		}
		return bPipeOk;
	};

	for (;;)
	{
		const bool bPipeOk = drainPipe();
		updateWindowTitle(false);

		// PeekMessageW with PM_NOREMOVE delivers incoming sent messages and resets Windows's
		// IsHungAppWindow timer without dequeuing or re-entering posted game input/close messages.
		MSG msg;
		PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);

		const DWORD nWait = WaitForSingleObject(pi.hProcess, 50);
		if (nWait == WAIT_OBJECT_0)
		{
			drainPipe();
			break;
		}
		if (!bPipeOk && nWait != WAIT_TIMEOUT)
			break;
	}
	if (!svLineBuf.empty())
		Msg(eDLL_T::FS, "[R5Port] %s\n", svLineBuf.c_str());

	if (progWin.m_hWnd)
		SetWindowTextW(progWin.m_hWnd, progWin.m_wsOrigTitle.c_str());

	CloseHandle(hReadPipe);
	DWORD dwExit = 1;
	GetExitCodeProcess(pi.hProcess, &dwExit);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);

	if (dwExit == 0 && R5Provider_IsFile(bspPath))
	{
		s_R5CachedMaps.insert(svMap);
		s_R5FailedMaps.erase(svMap);
		FileSystem_InvalidateNegativePathCache();
		Msg(eDLL_T::FS, "[R5Port] Map '%s' ready.\n", svMap.c_str());
		return true;
	}

	Warning(eDLL_T::FS, "[R5Port] Conversion of '%s' failed (exit code %lu)\n", svMap.c_str(), dwExit);
	s_R5FailedMaps.insert(svMap);
	return false;
}

bool R5Provider_ResolveFile(const std::string_view svNormalizedPath, char* const pszOutFullPath, const size_t nOutSize, const bool bAllowConvert)
{
	if (!pszOutFullPath || !nOutSize || !R5Provider_IsManagedPrefix(svNormalizedPath))
		return false;

	R5Provider_Init();
	if (s_R5CacheRoot.empty())
		return false;

	if (bAllowConvert)
	{
		std::string svMap;
		bool bIsBsp = false;
		if (R5Provider_ExtractMapFromPath(svNormalizedPath, svMap, bIsBsp) && bIsBsp && R5Install_IsMapInstalled(svMap))
			R5Provider_EnsureMapConverted(svMap, false);
	}

	return R5Provider_ResolveCachedFile(s_R5CacheRoot, svNormalizedPath, pszOutFullPath, nOutSize);
}

bool R5Provider_FileExists(const std::string_view svNormalizedPath)
{
	if (!R5Provider_IsManagedPrefix(svNormalizedPath))
		return false;

	char szPath[MAX_PATH];
	if (R5Provider_ResolveFile(svNormalizedPath, szPath, sizeof(szPath), false))
		return true;

	std::string svMap;
	bool bIsBsp = false;
	if (R5Provider_ExtractMapFromPath(svNormalizedPath, svMap, bIsBsp) && R5Install_IsMapInstalled(svMap))
		return true;

	return false;
}


void R5Provider_FindMaps(const std::string_view svDirectory, const std::string_view svPattern, std::vector<std::string>& vecOut)
{
	if (svDirectory != "maps")
		return;

	R5Provider_Init();
	std::lock_guard<std::mutex> lock(s_R5ConvertMutex);
	R5Provider_ListMaps(svDirectory, svPattern, R5Install_GetMaps(), s_R5CachedMaps, vecOut);
}

bool R5Provider_IsApexMap(const std::string_view svMapName)
{
	const std::string svShort = R5Provider_NormalizeMapName(svMapName);
	if (svShort.empty())
		return false;
	if (svShort.starts_with("mp_rr_"))
		return true;
	if (R5Install_IsMapInstalled(svShort))
		return true;
	R5Provider_Init();
	std::lock_guard<std::mutex> lock(s_R5ConvertMutex);
	return s_R5CachedMaps.count(svShort) > 0;
}

static void R5Port_Status_f(const CCommand&)
{
	R5Provider_Init();
	std::string svRoot, svProblem;
	const bool bMounted = R5Install_GetStatus(svRoot, svProblem);
	Msg(eDLL_T::FS, "R5Reloaded mount: %s (root='%s', cache='%s', converter='%s')\n",
		bMounted ? "MOUNTED" : "NOT FOUND",
		svRoot.c_str(),
		VPK_PathToString(s_R5CacheRoot).c_str(),
		VPK_PathToString(s_R5ConverterExe).c_str());
	if (!bMounted && !svProblem.empty())
		Msg(eDLL_T::FS, "  reason: %s\n", svProblem.c_str());

	const auto& maps = R5Install_GetMaps();
	Msg(eDLL_T::FS, "  convertible maps (%zu):\n", maps.size());
	std::lock_guard<std::mutex> lock(s_R5ConvertMutex);
	for (const std::string& m : maps)
	{
		const bool bCached = R5Provider_IsFile(s_R5CacheRoot / "maps" / (m + ".bsp"));
		Msg(eDLL_T::FS, "    %-32s [%s]\n", m.c_str(), bCached ? "cached" : "on-demand");
	}
}

static void R5Port_Convert_f(const CCommand& args)
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::FS, "Usage: r5port_convert <map_name>\n");
		return;
	}
	R5Provider_EnsureMapConverted(args.Arg(1), true);
}

static ConCommand r5port_status("r5port_status", R5Port_Status_f, "Prints mounted R5Reloaded install, cache status, and available Apex maps", FCVAR_NONE);
static ConCommand r5port_convert("r5port_convert", R5Port_Convert_f, "Converts a mounted R5Reloaded map into the shared R5 cache", FCVAR_NONE);
