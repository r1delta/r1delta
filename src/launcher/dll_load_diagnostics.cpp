//=============================================================================//
//
// Purpose: Explains why one of the DLLs the launcher maps could not be loaded.
//
// -----------------------------------------------------------------------------
// See dll_load_diagnostics.h.
//=============================================================================//
#include "launcher/dll_load_diagnostics.h"

#include <algorithm>
#include <cwchar>

// A module is read whole to find its imports; no game module is anywhere near this.
constexpr LONGLONG DLLLOAD_MAX_IMAGE_BYTES = 256LL << 20;

// Returned by the RVA mapping when the address is outside the file.
constexpr size_t DLLLOAD_NO_OFFSET = static_cast<size_t>(-1);

// Files of the Microsoft runtimes that R1Delta ships next to the game's own
// modules (docs/SDKLAUNCHER.md, 'bin_tfo'): a missing copy is a missing game
// file, not a missing redistributable.
static const wchar_t* const s_BundledRuntimeFiles[] =
{
	L"msvcr100.dll",
	L"msvcp100.dll",
};

//-----------------------------------------------------------------------------
// Purpose: lower-cases the ASCII letters of a string
//-----------------------------------------------------------------------------
static std::wstring DllLoad_ToLower(std::wstring svString)
{
	for (wchar_t& c : svString)
	{
		if (c >= L'A' && c <= L'Z')
			c = static_cast<wchar_t>(c - L'A' + L'a');
	}

	return svString;
}

static bool DllLoad_PathExists(const std::wstring& svPath)
{
	return GetFileAttributesW(svPath.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring DllLoad_JoinPath(const std::wstring& svDir, const std::wstring& svName)
{
	if (svDir.empty() || svDir.back() == L'\\' || svDir.back() == L'/')
		return svDir + svName;

	return svDir + L"\\" + svName;
}

static std::wstring DllLoad_ParentDir(const std::wstring& svPath)
{
	const size_t nSlash = svPath.find_last_of(L"\\/");
	return nSlash == std::wstring::npos ? std::wstring() : svPath.substr(0, nSlash);
}

static std::wstring DllLoad_FileName(const std::wstring& svPath)
{
	const size_t nSlash = svPath.find_last_of(L"\\/");
	return nSlash == std::wstring::npos ? svPath : svPath.substr(nSlash + 1);
}

static bool DllLoad_StartsWith(const std::wstring& svString, const wchar_t* const pwszPrefix)
{
	return svString.compare(0, wcslen(pwszPrefix), pwszPrefix) == 0;
}

bool DllLoad_IsApplicationControlBlock(const DWORD nErrorCode)
{
	return nErrorCode == DLLLOAD_ERROR_INTEGRITY_POLICY_VIOLATION || nErrorCode == DLLLOAD_ERROR_ACCESS_DISABLED_BY_POLICY;
}

DllLoadImportKind_t DllLoad_ClassifyImport(const std::wstring& svName)
{
	const std::wstring svLower = DllLoad_ToLower(svName);

	for (const wchar_t* const pwszBundled : s_BundledRuntimeFiles)
	{
		if (svLower == pwszBundled)
			return DllLoadImportKind_t::GameFile;
	}

	if (DllLoad_StartsWith(svLower, L"vcruntime") || DllLoad_StartsWith(svLower, L"msvcp") ||
		DllLoad_StartsWith(svLower, L"msvcr") || DllLoad_StartsWith(svLower, L"concrt") ||
		DllLoad_StartsWith(svLower, L"vcomp") || DllLoad_StartsWith(svLower, L"vccorlib") ||
		DllLoad_StartsWith(svLower, L"ucrtbase"))
	{
		return DllLoadImportKind_t::VcRuntime;
	}

	return DllLoadImportKind_t::GameFile;
}

//-----------------------------------------------------------------------------
// Purpose: reads a whole file; false when it cannot be read or is too large
//-----------------------------------------------------------------------------
static bool DllLoad_ReadFile(const std::wstring& svPath, std::vector<byte>& data)
{
	const HANDLE hFile = CreateFileW(svPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (hFile == INVALID_HANDLE_VALUE)
		return false;

	LARGE_INTEGER size = {};
	if (!GetFileSizeEx(hFile, &size) || size.QuadPart < static_cast<LONGLONG>(sizeof(IMAGE_DOS_HEADER)) ||
		size.QuadPart > DLLLOAD_MAX_IMAGE_BYTES)
	{
		CloseHandle(hFile);
		return false;
	}

	data.resize(static_cast<size_t>(size.QuadPart));

	DWORD nRead = 0;
	const BOOL bRead = ReadFile(hFile, data.data(), static_cast<DWORD>(data.size()), &nRead, nullptr);
	CloseHandle(hFile);

	return bRead && nRead == data.size();
}

bool DllLoad_ReadImportNames(const std::wstring& svPath, std::vector<std::wstring>& names)
{
	std::vector<byte> data;
	if (!DllLoad_ReadFile(svPath, data))
		return false;

	const size_t nFileSize = data.size();
	const IMAGE_DOS_HEADER* const pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(data.data());

	if (pDos->e_magic != IMAGE_DOS_SIGNATURE || pDos->e_lfanew <= 0 ||
		static_cast<size_t>(pDos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > nFileSize)
	{
		return false;
	}

	const IMAGE_NT_HEADERS64* const pNt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(data.data() + pDos->e_lfanew);
	if (pNt->Signature != IMAGE_NT_SIGNATURE || pNt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
		return false;

	const IMAGE_DATA_DIRECTORY& importDir = pNt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (importDir.VirtualAddress == 0)
		return true;

	const IMAGE_SECTION_HEADER* const pSections = IMAGE_FIRST_SECTION(pNt);
	const WORD nSectionCount = pNt->FileHeader.NumberOfSections;

	if (reinterpret_cast<const byte*>(pSections + nSectionCount) > data.data() + nFileSize)
		return false;

	const auto RvaToOffset = [&](const DWORD nRva) -> size_t
	{
		for (WORD i = 0; i < nSectionCount; ++i)
		{
			const DWORD nSpan = (std::max)(pSections[i].Misc.VirtualSize, pSections[i].SizeOfRawData);

			if (nRva >= pSections[i].VirtualAddress && nRva < pSections[i].VirtualAddress + nSpan)
			{
				const size_t nOffset = static_cast<size_t>(pSections[i].PointerToRawData) + (nRva - pSections[i].VirtualAddress);
				return nOffset < nFileSize ? nOffset : DLLLOAD_NO_OFFSET;
			}
		}

		// Header RVAs map to themselves.
		return nRva < nFileSize ? static_cast<size_t>(nRva) : DLLLOAD_NO_OFFSET;
	};

	size_t nOffset = RvaToOffset(importDir.VirtualAddress);
	if (nOffset == DLLLOAD_NO_OFFSET)
		return false;

	for (;; nOffset += sizeof(IMAGE_IMPORT_DESCRIPTOR))
	{
		if (nOffset + sizeof(IMAGE_IMPORT_DESCRIPTOR) > nFileSize)
			return false;

		const IMAGE_IMPORT_DESCRIPTOR* const pDesc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(data.data() + nOffset);
		if (pDesc->Name == 0)
			break;

		const size_t nNameOffset = RvaToOffset(pDesc->Name);
		if (nNameOffset == DLLLOAD_NO_OFFSET)
			return false;

		const size_t nMaxLen = nFileSize - nNameOffset;
		size_t nLen = 0;
		while (nLen < nMaxLen && data[nNameOffset + nLen] != 0)
			++nLen;

		if (nLen == nMaxLen || nLen == 0)
			return false;

		// Import names are ASCII.
		names.emplace_back(data.begin() + nNameOffset, data.begin() + nNameOffset + nLen);
	}

	return true;
}

std::vector<std::wstring> DllLoad_GetSearchDirs()
{
	std::vector<std::wstring> dirs;
	wchar_t wszBuffer[MAX_PATH];

	if (GetModuleFileNameW(nullptr, wszBuffer, MAX_PATH) > 0)
	{
		const std::wstring svAppDir = DllLoad_ParentDir(wszBuffer);

		if (!svAppDir.empty())
			dirs.push_back(svAppDir);
	}

	if (GetSystemDirectoryW(wszBuffer, MAX_PATH) > 0)
		dirs.push_back(wszBuffer);

	if (GetWindowsDirectoryW(wszBuffer, MAX_PATH) > 0)
		dirs.push_back(wszBuffer);

	if (GetCurrentDirectoryW(MAX_PATH, wszBuffer) > 0)
		dirs.push_back(wszBuffer);

	const DWORD nPathLen = GetEnvironmentVariableW(L"PATH", nullptr, 0);

	if (nPathLen > 0)
	{
		std::wstring svPath(nPathLen, L'\0');
		svPath.resize(GetEnvironmentVariableW(L"PATH", svPath.data(), nPathLen));

		size_t nStart = 0;
		while (nStart <= svPath.size())
		{
			size_t nEnd = svPath.find(L';', nStart);

			if (nEnd == std::wstring::npos)
				nEnd = svPath.size();

			if (nEnd > nStart)
				dirs.push_back(svPath.substr(nStart, nEnd - nStart));

			nStart = nEnd + 1;
		}
	}

	return dirs;
}

static std::wstring DllLoad_FindInDirs(const std::vector<std::wstring>& dirs, const std::wstring& svName)
{
	for (const std::wstring& svDir : dirs)
	{
		const std::wstring svCandidate = DllLoad_JoinPath(svDir, svName);

		if (DllLoad_PathExists(svCandidate))
			return svCandidate;
	}

	return std::wstring();
}

//-----------------------------------------------------------------------------
// Purpose: depth-first walk of the static imports of a module; reports the
//          first import that is neither loaded in this process nor found next
//          to its importer or in 'dirs'
// Input  : &svModulePath -
//          &dirs - directories searched after the importer's own
//          &visited - lower-cased names already looked at
//          &svChain - in: importers so far; out: chain to the missing import
//          &svMissingName - out: the missing import
// Output : true when a missing import was found
//-----------------------------------------------------------------------------
static bool DllLoad_FindFirstMissingImport(const std::wstring& svModulePath, const std::vector<std::wstring>& dirs,
	std::vector<std::wstring>& visited, std::wstring& svChain, std::wstring& svMissingName)
{
	std::vector<std::wstring> imports;
	if (!DllLoad_ReadImportNames(svModulePath, imports))
		return false;

	const std::wstring svSelf = DllLoad_ToLower(DllLoad_FileName(svModulePath));
	const std::wstring svChainHere = svChain.empty() ? svSelf : svChain + L" -> " + svSelf;

	std::vector<std::wstring> searchDirs{ DllLoad_ParentDir(svModulePath) };
	searchDirs.insert(searchDirs.end(), dirs.begin(), dirs.end());

	// Every direct import is checked before descending, so the shallowest
	// missing DLL is the one reported.
	std::vector<std::wstring> toDescend;

	for (const std::wstring& svImport : imports)
	{
		const std::wstring svLower = DllLoad_ToLower(svImport);

		// API set contracts are resolved by the loader, not by file name.
		if (DllLoad_StartsWith(svLower, L"api-") || DllLoad_StartsWith(svLower, L"ext-"))
			continue;

		if (std::find(visited.begin(), visited.end(), svLower) != visited.end())
			continue;

		visited.push_back(svLower);

		const std::wstring svFound = DllLoad_FindInDirs(searchDirs, svImport);

		if (svFound.empty())
		{
			// Already mapped (a known DLL or loaded earlier).
			if (GetModuleHandleW(svImport.c_str()) != nullptr)
				continue;

			svChain = svChainHere;
			svMissingName = svImport;
			return true;
		}

		toDescend.push_back(svFound);
	}

	for (const std::wstring& svNext : toDescend)
	{
		svChain = svChainHere;

		if (DllLoad_FindFirstMissingImport(svNext, dirs, visited, svChain, svMissingName))
			return true;
	}

	return false;
}

DllLoadDiagnosis_t DllLoad_Diagnose(const DWORD nErrorCode, const std::wstring& svLocation,
	const std::wstring& svExpectedDir, const bool bExpectedDirFromEnvironment)
{
	DllLoadDiagnosis_t diagnosis;
	diagnosis.m_nErrorCode = nErrorCode;
	diagnosis.m_svLibName = DllLoad_FileName(svLocation);
	diagnosis.m_svLocation = svLocation;
	diagnosis.m_svSystemMessage = DllLoad_FormatSystemMessage(nErrorCode);
	diagnosis.m_bLibraryExists = DllLoad_PathExists(svLocation);
	diagnosis.m_svExpectedDir = svExpectedDir;
	diagnosis.m_bExpectedDirExists = DllLoad_PathExists(svExpectedDir);
	diagnosis.m_bExpectedDirFromEnvironment = bExpectedDirFromEnvironment;
	diagnosis.m_SearchDirs = DllLoad_GetSearchDirs();

	wchar_t wszBuffer[MAX_PATH];
	if (GetModuleFileNameW(nullptr, wszBuffer, MAX_PATH) > 0)
		diagnosis.m_svExePath = wszBuffer;

	if (GetCurrentDirectoryW(MAX_PATH, wszBuffer) > 0)
		diagnosis.m_svWorkingDir = wszBuffer;

	if (nErrorCode == DLLLOAD_ERROR_MOD_NOT_FOUND && diagnosis.m_bLibraryExists)
	{
		std::vector<std::wstring> visited;

		DllLoad_FindFirstMissingImport(svLocation, diagnosis.m_SearchDirs, visited,
			diagnosis.m_svImportChain, diagnosis.m_svMissingImport);
	}

	return diagnosis;
}

//-----------------------------------------------------------------------------
// Purpose: appends where the process runs and where Windows looked
//-----------------------------------------------------------------------------
static void DllLoad_AppendContext(std::wstring& svText, const DllLoadDiagnosis_t& diagnosis)
{
	svText += L"\n\nExecutable: " + diagnosis.m_svExePath;
	svText += L"\nWorking directory: " + diagnosis.m_svWorkingDir;
	svText += L"\nSearched after the file's own folder:";

	// The directory list can be long; the first ones are the ones that matter.
	constexpr size_t MAX_LISTED_DIRS = 6;
	size_t nListed = 0;

	for (const std::wstring& svDir : diagnosis.m_SearchDirs)
	{
		if (nListed++ == MAX_LISTED_DIRS)
		{
			svText += L"\n  ... and " + std::to_wstring(diagnosis.m_SearchDirs.size() - MAX_LISTED_DIRS) + L" more (PATH)";
			break;
		}

		svText += L"\n  " + svDir;
	}
}

std::wstring DllLoad_FormatMessage(const DllLoadDiagnosis_t& d)
{
	std::wstring svText = L"Failed to load " + d.m_svLibName + L" (error " + std::to_wstring(d.m_nErrorCode) + L").\n\n";
	svText += L"Windows reported: " + d.m_svSystemMessage + L"\n\n";
	svText += L"File: " + d.m_svLocation;

	if (DllLoad_IsApplicationControlBlock(d.m_nErrorCode))
	{
		svText += L"\n\nWindows blocked this file (or a file it depends on) from loading. An application control policy refused it: "
			L"Smart App Control, Windows Defender Application Control (WDAC), AppLocker, or a policy set by your organization. "
			L"Those allow or block programs by signature and reputation, so the file is present but not allowed to run.\n\n"
			L"To play, allow the file in your policy, or on a personal PC turn Smart App Control off (Windows Security > "
			L"App & browser control > Smart App Control settings; read Microsoft's note there first), then start R1Delta again.";
		return svText;
	}

	if (d.m_nErrorCode == DLLLOAD_ERROR_MOD_NOT_FOUND && !d.m_bLibraryExists)
	{
		svText += L"\n\n" + d.m_svLibName + L" was not found at that path.\n\n";
		svText += d.m_bExpectedDirExists
			? L"The folder exists, but the file is not in it.\n\n"
			: L"The folder " + d.m_svExpectedDir + L" does not exist.\n\n";

		if (d.m_bExpectedDirFromEnvironment)
			svText += L"The folder comes from the environment variable R1DELTA_TFO_BIN; it must name a folder with all of the "
				L"Titanfall Online files R1Delta needs. Clear the variable to use the folder shipped with R1Delta.";
		else
			svText += L"Reinstall R1Delta (or update it from the launcher): its package carries this file. Starting r1delta.exe "
				L"checks the installed files and lists the ones that are missing.";

		DllLoad_AppendContext(svText, d);
		return svText;
	}

	if (d.m_nErrorCode == DLLLOAD_ERROR_MOD_NOT_FOUND)
	{
		svText += L"\n\n" + d.m_svLibName + L" is there, but it could not load a file it depends on.\n\n";

		if (d.m_svMissingImport.empty())
		{
			svText += L"Every file " + d.m_svLibName + L" imports directly was found, so one of those files failed to load because "
				L"of a file it needs, or is not a valid 64-bit library. Reinstall R1Delta and install the latest x64 Microsoft "
				L"Visual C++ Redistributable (https://aka.ms/vs/17/release/vc_redist.x64.exe).";
			DllLoad_AppendContext(svText, d);
			return svText;
		}

		svText += L"Missing file: " + d.m_svMissingImport + L" (needed by " + d.m_svImportChain + L").\n\n";

		if (DllLoad_ClassifyImport(d.m_svMissingImport) == DllLoadImportKind_t::VcRuntime)
		{
			svText += d.m_svMissingImport + L" belongs to the Microsoft Visual C++ Redistributable. Install the latest x64 version: "
				L"https://aka.ms/vs/17/release/vc_redist.x64.exe";
			return svText;
		}

		svText += d.m_svMissingImport + L" is a game file. It should be here:\n" +
			DllLoad_JoinPath(d.m_svExpectedDir, d.m_svMissingImport) + L"\n\n";
		svText += d.m_bExpectedDirExists
			? L"That folder exists, but the file is gone from it.\n\n"
			: L"The whole folder is missing.\n\n";

		if (d.m_bExpectedDirFromEnvironment)
			svText += L"The folder comes from the environment variable R1DELTA_TFO_BIN; it must name a folder with all of the "
				L"Titanfall Online files R1Delta needs. Clear the variable to use the folder shipped with R1Delta.";
		else
			svText += L"Reinstall R1Delta (or update it from the launcher): its package carries this file. Starting r1delta.exe "
				L"checks the installed files and lists the ones that are missing. Installing the Visual C++ runtime will not fix this.";

		DllLoad_AppendContext(svText, d);
		return svText;
	}

	if (d.m_nErrorCode == DLLLOAD_ERROR_BAD_EXE_FORMAT)
	{
		svText += L"\n\nThe file is not a valid 64-bit library: it is damaged or built for another architecture. "
			L"Reinstall R1Delta to replace it.";
		DllLoad_AppendContext(svText, d);
		return svText;
	}

	svText += L"\n\nMake sure R1Delta is installed completely: reinstall it if files are missing.";
	DllLoad_AppendContext(svText, d);
	return svText;
}

std::wstring DllLoad_FormatSystemMessage(const DWORD nErrorCode)
{
	wchar_t* pwszBuffer = nullptr;
	const DWORD nLength = FormatMessageW(
		FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
		nullptr, nErrorCode, 0, reinterpret_cast<LPWSTR>(&pwszBuffer), 0, nullptr);

	std::wstring svText = nLength > 0 && pwszBuffer ? std::wstring(pwszBuffer, nLength) : L"(no system message)";

	if (pwszBuffer)
		LocalFree(pwszBuffer);

	while (!svText.empty() && (svText.back() == L'\r' || svText.back() == L'\n' || svText.back() == L' '))
		svText.pop_back();

	return svText;
}
