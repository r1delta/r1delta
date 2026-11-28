//===========================================================================//
//
// Purpose: Module, thread and hook facts for the crash report.
//
//===========================================================================//
#include "tier0/crashhandler.h"
#include "tier0/crashhandler_report.h"
#include "tier0/hooks.h"

#include <tlhelp32.h>
#include <iomanip>

#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "version.lib")

// Version resources larger than this are not read: version blocks are small,
// and anything large is not worth stalling the crash handler for.
constexpr DWORD CRASH_MAX_VERSION_RESOURCE_SIZE = 512u * 1024u;

// Version resources are read from disk per module; on a slow or unavailable
// path that can stall the handler, so the lookups stop once this budget is
// spent and the rest of the module list still gets written.
constexpr ULONGLONG CRASH_MODULE_VERSION_BUDGET_MS = 750ull;

// VS_FIXEDFILEINFO::dwSignature
constexpr DWORD VERSION_INFO_SIGNATURE = 0xFEEF04BD;

//-----------------------------------------------------------------------------
// Purpose: reads the file version of a module from its version resource.
//          Empty when the file is unreadable or carries no version resource.
//-----------------------------------------------------------------------------
string CrashReport_GetModuleFileVersion(const wchar_t* const pwszPath)
{
	if (!pwszPath || !*pwszPath)
		return {};

	DWORD nIgnored = 0;
	const DWORD nSize = GetFileVersionInfoSizeW(pwszPath, &nIgnored);

	if (nSize == 0 || nSize > CRASH_MAX_VERSION_RESOURCE_SIZE)
		return {};

	vector<char> buffer(nSize);

	if (!GetFileVersionInfoW(pwszPath, 0, nSize, buffer.data()))
		return {};

	VS_FIXEDFILEINFO* pInfo = nullptr;
	UINT nLength = 0;

	if (!VerQueryValueW(buffer.data(), L"\\", reinterpret_cast<LPVOID*>(&pInfo), &nLength)
		|| !pInfo || nLength < sizeof(VS_FIXEDFILEINFO) || pInfo->dwSignature != VERSION_INFO_SIGNATURE)
	{
		return {};
	}

	char szText[64];
	sprintf_s(szText, "%u.%u.%u.%u",
		HIWORD(pInfo->dwFileVersionMS), LOWORD(pInfo->dwFileVersionMS),
		HIWORD(pInfo->dwFileVersionLS), LOWORD(pInfo->dwFileVersionLS));

	return szText;
}

//-----------------------------------------------------------------------------
// Purpose: formats an address as "module.dll+0x1A2B3F", the form triage greps
//          for and can look up in a symbol file. Built from a Toolhelp
//          snapshot rather than the symbol handler's module table, because
//          the summary line is written before that is initialized.
//-----------------------------------------------------------------------------
string CrashReport_GetModuleRelativeAddress(const DWORD64 nAddress)
{
	const HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());

	if (hSnapshot != INVALID_HANDLE_VALUE)
	{
		MODULEENTRY32W moduleEntry = {};
		moduleEntry.dwSize = sizeof(moduleEntry);

		if (Module32FirstW(hSnapshot, &moduleEntry))
		{
			do
			{
				const DWORD64 nBase = reinterpret_cast<DWORD64>(moduleEntry.modBaseAddr);

				if (nAddress >= nBase && nAddress < nBase + moduleEntry.modBaseSize)
				{
					char szResult[MAX_MODULE_NAME32 + 32];
					sprintf_s(szResult, "%ls+0x%llX", moduleEntry.szModule, static_cast<unsigned long long>(nAddress - nBase));

					CloseHandle(hSnapshot);
					return szResult;
				}
			} while (Module32NextW(hSnapshot, &moduleEntry));
		}

		CloseHandle(hSnapshot);
	}

	char szRaw[32];
	sprintf_s(szRaw, "0x%llX", nAddress);
	return szRaw;
}

DWORD CrashReport_GetProcessThreadCount()
{
	const HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

	if (hSnapshot == INVALID_HANDLE_VALUE)
		return 0;

	DWORD nCount = 0;
	const DWORD nProcessId = GetCurrentProcessId();

	THREADENTRY32 threadEntry = {};
	threadEntry.dwSize = sizeof(threadEntry);

	if (Thread32First(hSnapshot, &threadEntry))
	{
		do
		{
			if (threadEntry.th32OwnerProcessID == nProcessId)
				++nCount;
		} while (Thread32Next(hSnapshot, &threadEntry));
	}

	CloseHandle(hSnapshot);
	return nCount;
}

//-----------------------------------------------------------------------------
// Purpose: writes the loaded modules with base, size and file version
//-----------------------------------------------------------------------------
void CrashReport_WriteLoadedModules(std::stringstream& ss)
{
	const HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());

	if (hSnapshot == INVALID_HANDLE_VALUE)
	{
		ss << "Failed to get loaded modules" << std::endl;
		return;
	}

	MODULEENTRY32W moduleEntry;
	moduleEntry.dwSize = sizeof(moduleEntry);

	if (!Module32FirstW(hSnapshot, &moduleEntry))
	{
		CloseHandle(hSnapshot);
		ss << "Failed to get first module" << std::endl;
		return;
	}

	const HANDLE hProcess = GetCurrentProcess();
	const ULONGLONG nVersionDeadline = GetTickCount64() + CRASH_MODULE_VERSION_BUDGET_MS;
	int nModuleCount = 0;

	do
	{
		const string svFileVersion = GetTickCount64() < nVersionDeadline
			? CrashReport_GetModuleFileVersion(moduleEntry.szExePath)
			: string();

		const ULONG_PTR nBase = reinterpret_cast<ULONG_PTR>(moduleEntry.hModule);
		MODULEINFO moduleInfo;

		// Module names are plain ASCII.
		char szModuleName[MAX_MODULE_NAME32 + 1];
		sprintf_s(szModuleName, "%ls", moduleEntry.szModule);

		ss << "[" << std::setw(2) << nModuleCount++ << "] " << szModuleName << " (Base: 0x" << std::hex << nBase;

		if (GetModuleInformation(hProcess, moduleEntry.hModule, &moduleInfo, sizeof(moduleInfo)))
		{
			ss << ", Size: 0x" << moduleInfo.SizeOfImage
				<< ", Region: 0x" << nBase << " - 0x" << nBase + moduleInfo.SizeOfImage << ")";
		}
		else
		{
			ss << ", Size: Unknown)";
		}

		ss << ", Version: " << (svFileVersion.empty() ? "-" : svFileVersion) << std::dec << std::endl;
	} while (Module32NextW(hSnapshot, &moduleEntry));

	CloseHandle(hSnapshot);
}


//-----------------------------------------------------------------------------
// Purpose: reports committed declarative hook state, not inferred module state.
//-----------------------------------------------------------------------------
void CrashReport_WriteHooks(std::stringstream& ss)
{
	size_t registered = 0;
	size_t attached = 0;
	for (const HookSys::HookRegistration* hook = HookSys::FirstHook(); hook; hook = hook->next)
	{
		++registered;
		const bool active = hook->attached.load();
		if (active) ++attached;
		ss << hook->name << " [" << hook->module << "]: "
			<< (active ? "attached" : "not attached") << ", base 0x"
			<< std::hex << hook->moduleBase.load() << std::dec << std::endl;
	}
	ss << "R1Delta hooks: " << registered << " registered, " << attached << " attached" << std::endl;
}
