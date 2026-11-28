//===========================================================================//
//
// Purpose: Machine, process and module facts for the crash report.
//
//===========================================================================//
#include "tier0/crashhandler.h"
#include "tier0/crash_report_context.h"
#include "tier0/crashhandler_report.h"

#pragma comment(lib, "psapi.lib")

constexpr unsigned long long BYTES_PER_MB = 1024ull * 1024ull;
constexpr unsigned long long BYTES_PER_GB = 1024ull * 1024ull * 1024ull;

// Display adapter class key of the first adapter.
static const char* const s_pszPrimaryGpuKey =
	"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\0000";

// User mode graphics driver modules, in the order they are looked up.
static const char* const s_GraphicsDriverModules[] =
{
	"nvwgf2umx.dll", "nvldumdx.dll", "nvwgf2um.dll",
	"atidxx64.dll", "amdxc64.dll",
	"igd10iumd64.dll", "igdumdim64.dll", "igvk64.dll",
};

struct CrashGpuDescription_t
{
	string m_svModel;
	unsigned long long m_nVramBytes = 0;
};

//-----------------------------------------------------------------------------
// Purpose: reads the model and dedicated memory of the first display adapter
//-----------------------------------------------------------------------------
static bool CrashReport_QueryPrimaryGpu(CrashGpuDescription_t& gpu)
{
	HKEY hKey = NULL;

	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, s_pszPrimaryGpuKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS)
		return false;

	char szDescription[256] = {};
	DWORD nSize = sizeof(szDescription) - 1;

	if (RegQueryValueExA(hKey, "DriverDesc", NULL, NULL, reinterpret_cast<LPBYTE>(szDescription), &nSize) == ERROR_SUCCESS)
		gpu.m_svModel = szDescription;

	// The value is a REG_QWORD; reading it as a DWORD reports 0 for cards with
	// more than 4 GB of dedicated memory.
	unsigned long long nVramBytes = 0;
	nSize = sizeof(nVramBytes);

	if (RegQueryValueExA(hKey, "HardwareInformation.qwMemorySize", NULL, NULL, reinterpret_cast<LPBYTE>(&nVramBytes), &nSize) == ERROR_SUCCESS)
		gpu.m_nVramBytes = nVramBytes;

	RegCloseKey(hKey);
	return !gpu.m_svModel.empty();
}

//-----------------------------------------------------------------------------
// Purpose: describes the Windows version from RtlGetVersion and the registry
//-----------------------------------------------------------------------------
static string CrashReport_GetWindowsVersion()
{
	typedef LONG(WINAPI* RtlGetVersionFn)(PRTL_OSVERSIONINFOW);

	const HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
	const RtlGetVersionFn RtlGetVersion = hNtdll
		? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(hNtdll, "RtlGetVersion"))
		: nullptr;

	RTL_OSVERSIONINFOW versionInfo = {};
	versionInfo.dwOSVersionInfoSize = sizeof(versionInfo);

	if (!RtlGetVersion || RtlGetVersion(&versionInfo) != 0)
		return "Unknown Windows version";

	string svProductName = "Windows";
	string svDisplayVersion;
	string svUpdateBuildRevision;

	HKEY hKey;

	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
	{
		char szBuffer[256] = {};
		DWORD nSize = sizeof(szBuffer) - 1;

		if (RegQueryValueExA(hKey, "ProductName", NULL, NULL, reinterpret_cast<LPBYTE>(szBuffer), &nSize) == ERROR_SUCCESS)
			svProductName = szBuffer;

		memset(szBuffer, 0, sizeof(szBuffer));
		nSize = sizeof(szBuffer) - 1;

		if (RegQueryValueExA(hKey, "DisplayVersion", NULL, NULL, reinterpret_cast<LPBYTE>(szBuffer), &nSize) == ERROR_SUCCESS)
			svDisplayVersion = szBuffer;

		DWORD nRevision = 0;
		nSize = sizeof(nRevision);

		if (RegQueryValueExA(hKey, "UBR", NULL, NULL, reinterpret_cast<LPBYTE>(&nRevision), &nSize) == ERROR_SUCCESS)
			svUpdateBuildRevision = std::to_string(nRevision);

		RegCloseKey(hKey);
	}

	std::stringstream result;
	result << svProductName;

	if (!svDisplayVersion.empty())
	{
		result << " (Version " << svDisplayVersion << ", Build " << versionInfo.dwBuildNumber;

		if (!svUpdateBuildRevision.empty())
			result << "." << svUpdateBuildRevision;

		result << ")";
	}
	else
	{
		result << " (Version " << versionInfo.dwMajorVersion << "." << versionInfo.dwMinorVersion;
		result << ", Build " << versionInfo.dwBuildNumber << ")";
	}

	result << " 64-bit";
	return result.str();
}

//-----------------------------------------------------------------------------
// Purpose: gets the map name out of the engine's crash comment, a multi-line
//          block ("Map: x\nGame: y\nBuild: n\n..."): the value of the "Map:"
//          field, else the first non-empty line
//-----------------------------------------------------------------------------
string CrashReport_GetCurrentMap()
{
	if (!g_pszEngineCrashComment)
		return "-";

	char szText[256];

	if (!TryReadEngineString(reinterpret_cast<uintp>(g_pszEngineCrashComment), szText, sizeof(szText)))
		return "-";

	static const char s_szMapField[] = "Map:";
	constexpr size_t nMapFieldLen = sizeof(s_szMapField) - 1;

	const char* pszCursor = szText;

	while (*pszCursor != '\0')
	{
		const char* pszLineEnd = pszCursor;

		while (*pszLineEnd != '\0' && *pszLineEnd != '\n' && *pszLineEnd != '\r')
			++pszLineEnd;

		const size_t nLineLength = static_cast<size_t>(pszLineEnd - pszCursor);

		if (nLineLength != 0)
		{
			if (nLineLength > nMapFieldLen && _strnicmp(pszCursor, s_szMapField, nMapFieldLen) == 0)
			{
				const char* pszValue = pszCursor + nMapFieldLen;

				while (pszValue < pszLineEnd && (*pszValue == ' ' || *pszValue == '\t'))
					++pszValue;

				const string svMap(pszValue, static_cast<size_t>(pszLineEnd - pszValue));
				return svMap.empty() ? "-" : svMap;
			}

			return string(pszCursor, nLineLength);
		}

		if (*pszLineEnd == '\r' && *(pszLineEnd + 1) == '\n')
			++pszLineEnd;

		pszCursor = (*pszLineEnd == '\0') ? pszLineEnd : pszLineEnd + 1;
	}

	return "-";
}

//-----------------------------------------------------------------------------
// Purpose: names the mode the process runs in. 'unknown' is a client process
//          that crashed before its client module was mapped.
//-----------------------------------------------------------------------------
const char* CrashReport_GetRuntimeModeLabel(const bool bDedicated)
{
	if (bDedicated)
		return "r1o-dedi";

	return g_ClientDll.IsLoaded() ? "client" : "unknown";
}

//-----------------------------------------------------------------------------
// Purpose: names the loaded user mode graphics driver and its file version
//-----------------------------------------------------------------------------
string CrashReport_GetGraphicsDriver()
{
	for (const char* const pszModuleName : s_GraphicsDriverModules)
	{
		const HMODULE hModule = GetModuleHandleA(pszModuleName);

		if (!hModule)
			continue;

		wchar_t wszPath[MAX_PATH];

		if (!GetModuleFileNameW(hModule, wszPath, MAX_PATH))
			continue;

		const string svVersion = CrashReport_GetModuleFileVersion(wszPath);
		return string(pszModuleName) + (svVersion.empty() ? " (no version resource)" : " " + svVersion);
	}

	return "-";
}

//-----------------------------------------------------------------------------
// Purpose: process-side resource counters. The system section reports machine
//          totals; these are what the crashing process itself held.
//-----------------------------------------------------------------------------
string CrashReport_GetProcessCountersText()
{
	std::stringstream ss;

	PROCESS_MEMORY_COUNTERS_EX memory = {};
	memory.cb = sizeof(memory);

	if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
	{
		ss << "Working Set: " << (memory.WorkingSetSize / BYTES_PER_MB) << " MB"
			<< " (peak " << (memory.PeakWorkingSetSize / BYTES_PER_MB) << " MB)"
			<< ", Private: " << (memory.PrivateUsage / BYTES_PER_MB) << " MB"
			<< ", Pagefile: " << (memory.PagefileUsage / BYTES_PER_MB) << " MB" << std::endl;
	}
	else
	{
		ss << "Working Set: [unavailable]" << std::endl;
	}

	DWORD nHandles = 0;

	if (GetProcessHandleCount(GetCurrentProcess(), &nHandles))
		ss << "Handle Count: " << nHandles << std::endl;

	const DWORD nGdiObjects = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
	const DWORD nUserObjects = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);

	if (nGdiObjects != 0 || nUserObjects != 0)
		ss << "GDI Objects: " << nGdiObjects << ", USER Objects: " << nUserObjects << std::endl;

	MEMORYSTATUSEX status = {};
	status.dwLength = sizeof(status);

	if (GlobalMemoryStatusEx(&status))
	{
		ss << "System Memory: " << status.dwMemoryLoad << "% used, "
			<< ((status.ullTotalPhys - status.ullAvailPhys) / BYTES_PER_MB) << " of "
			<< (status.ullTotalPhys / BYTES_PER_MB) << " MB physical, commit "
			<< ((status.ullTotalPageFile - status.ullAvailPageFile) / BYTES_PER_MB) << " of "
			<< (status.ullTotalPageFile / BYTES_PER_MB) << " MB" << std::endl;
	}

	return ss.str();
}

//-----------------------------------------------------------------------------
// Purpose: describes a Windows error code in words
//-----------------------------------------------------------------------------
string CrashReport_GetLastErrorString(const DWORD nErrorCode)
{
	if (nErrorCode == 0)
		return "No error";

	LPSTR pszMessage = nullptr;
	const DWORD nSize = FormatMessageA(
		FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
		NULL, nErrorCode, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
		reinterpret_cast<LPSTR>(&pszMessage), 0, NULL);

	if (!pszMessage)
		return "Unknown error";

	string svMessage(pszMessage, nSize);
	LocalFree(pszMessage);

	// Remove the trailing line break and period that FormatMessage adds.
	while (!svMessage.empty() && (svMessage.back() == '\n' || svMessage.back() == '\r' || svMessage.back() == '.'))
		svMessage.pop_back();

	return svMessage;
}

//-----------------------------------------------------------------------------
// Purpose: builds one grep-able line, so a corpus of reports can be bucketed
//          without parsing the sections
//-----------------------------------------------------------------------------
string CrashReport_BuildSummaryLine(const CrashReportInput_t& input)
{
	CrashGpuDescription_t gpu;
	CrashReport_QueryPrimaryGpu(gpu);

	const string svMap = CrashReport_GetCurrentMap();
	const string svDriver = CrashReport_GetGraphicsDriver();
	const string svFault = CrashReport_GetModuleRelativeAddress(
		reinterpret_cast<DWORD64>(input.m_pExceptionInfo->ExceptionRecord->ExceptionAddress));

	char szLine[1024];
	sprintf_s(szLine,
		"SUMMARY: version=%s commit=%s mode=%s map=%s uptime=%llus threads=%lu gpu=\"%s\" driver=\"%s\" fault=%s tid=%lu",
		R1D_VERSION,
		(R1D_COMMIT[0] != '\0' ? R1D_COMMIT : "unknown"),
		CrashReport_GetRuntimeModeLabel(input.m_bDedicated),
		svMap.c_str(),
		GetProcessUptimeSeconds(),
		static_cast<unsigned long>(CrashReport_GetProcessThreadCount()),
		(gpu.m_svModel.empty() ? "unknown" : gpu.m_svModel.c_str()),
		svDriver.c_str(),
		svFault.c_str(),
		static_cast<unsigned long>(GetCurrentThreadId()));

	return szLine;
}

//-----------------------------------------------------------------------------
// Purpose: writes the operating system, processor, memory, disk, display
//          adapter and executable facts
//-----------------------------------------------------------------------------
void CrashReport_WriteSystemInfo(std::stringstream& ss)
{
	ss << "Operating System: " << CrashReport_GetWindowsVersion() << std::endl;

	SYSTEM_INFO systemInfo;
	GetSystemInfo(&systemInfo);

	ss << "Processor Architecture: ";

	switch (systemInfo.wProcessorArchitecture)
	{
	case PROCESSOR_ARCHITECTURE_AMD64: ss << "x64 (AMD or Intel)"; break;
	case PROCESSOR_ARCHITECTURE_ARM:   ss << "ARM"; break;
	case PROCESSOR_ARCHITECTURE_ARM64: ss << "ARM64"; break;
	case PROCESSOR_ARCHITECTURE_INTEL: ss << "x86 (Intel)"; break;
	default:                           ss << "Unknown"; break;
	}

	ss << std::endl;
	ss << "Number of Processors: " << systemInfo.dwNumberOfProcessors << std::endl;

	HKEY hKey;

	if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
	{
		char szProcessorName[256] = {};
		DWORD nSize = sizeof(szProcessorName) - 1;

		if (RegQueryValueExA(hKey, "ProcessorNameString", NULL, NULL, reinterpret_cast<LPBYTE>(szProcessorName), &nSize) == ERROR_SUCCESS)
			ss << "CPU: " << szProcessorName << std::endl;

		DWORD nMhz;
		nSize = sizeof(nMhz);

		if (RegQueryValueExA(hKey, "~MHz", NULL, NULL, reinterpret_cast<LPBYTE>(&nMhz), &nSize) == ERROR_SUCCESS)
			ss << "CPU Speed: " << nMhz << " MHz" << std::endl;

		RegCloseKey(hKey);
	}

	MEMORYSTATUSEX memoryStatus = { sizeof(MEMORYSTATUSEX) };

	if (GlobalMemoryStatusEx(&memoryStatus))
	{
		ss << "Total RAM: " << memoryStatus.ullTotalPhys / BYTES_PER_MB << " MB" << std::endl;
		ss << "Available RAM: " << memoryStatus.ullAvailPhys / BYTES_PER_MB << " MB" << std::endl;
		ss << "Memory Load: " << memoryStatus.dwMemoryLoad << "%" << std::endl;
	}

	char szExePath[MAX_PATH] = {};
	GetModuleFileNameA(NULL, szExePath, MAX_PATH);

	// The drive that holds the executable ("C:\").
	constexpr size_t nDriveRootLen = 3;
	const string svDriveRoot = string(szExePath).substr(0, nDriveRootLen);

	ULARGE_INTEGER nFreeBytesAvailable, nTotalBytes, nTotalFreeBytes;

	if (GetDiskFreeSpaceExA(svDriveRoot.c_str(), &nFreeBytesAvailable, &nTotalBytes, &nTotalFreeBytes))
	{
		ss << "Disk Total Space (" << svDriveRoot << "): " << nTotalBytes.QuadPart / BYTES_PER_GB << " GB" << std::endl;
		ss << "Disk Free Space (" << svDriveRoot << "): " << nFreeBytesAvailable.QuadPart / BYTES_PER_GB << " GB" << std::endl;
	}

	CrashGpuDescription_t gpu;

	if (CrashReport_QueryPrimaryGpu(gpu))
	{
		ss << "GPU Model: " << gpu.m_svModel << std::endl;

		if (gpu.m_nVramBytes != 0)
			ss << "VRAM: " << (gpu.m_nVramBytes / BYTES_PER_MB) << " MB" << std::endl;
	}
	else
	{
		ss << "GPU Model: [Unable to retrieve GPU information]" << std::endl;
	}

	const HANDLE hExe = CreateFileA(szExePath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);

	if (hExe != INVALID_HANDLE_VALUE)
	{
		FILETIME creationTime, accessTime, writeTime;

		if (GetFileTime(hExe, &creationTime, &accessTime, &writeTime))
		{
			SYSTEMTIME utcTime, localTime;
			FileTimeToSystemTime(&writeTime, &utcTime);
			SystemTimeToTzSpecificLocalTime(NULL, &utcTime, &localTime);

			char szDate[64];
			sprintf_s(szDate, "%04d-%02d-%02d %02d:%02d:%02d",
				localTime.wYear, localTime.wMonth, localTime.wDay,
				localTime.wHour, localTime.wMinute, localTime.wSecond);

			ss << "Executable Path: " << szExePath << std::endl;
			ss << "Executable Last Modified: " << szDate << std::endl;
		}

		CloseHandle(hExe);
	}

	ss << "R1Delta Compatibility Version: " << R1D_VERSION
		<< " (commit " << (R1D_COMMIT[0] != '\0' ? R1D_COMMIT : "unknown") << ")" << std::endl;
	ss << "Process Command Line: " << GetCommandLineA() << std::endl;
}
