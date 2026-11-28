//=============================================================================//
//
// Purpose: Tests of the launcher's load failure diagnosis. Synthetic PE images
//          stand in for the game's modules, so no game install is needed.
//
// -----------------------------------------------------------------------------
// Ported from the original R1Delta (tests/dll_load_diagnostics_tests.cpp) for
// the Titanfall Online module layout ('r1delta\bin_tfo').
//=============================================================================//
#include "launcher/dll_load_diagnostics.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace
{

int g_failures = 0;

void Check(bool condition, const char* what)
{
	if (!condition)
	{
		std::printf("FAIL: %s\n", what);
		++g_failures;
	}
}

bool Contains(const std::wstring& haystack, const std::wstring& needle)
{
	return haystack.find(needle) != std::wstring::npos;
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name)
{
	return dir + L"\\" + name;
}

// Writes a minimal 64-bit PE image whose only content is an import table naming 'imports'.
void WriteImportingImage(const std::wstring& path, const std::vector<std::string>& imports)
{
	constexpr DWORD kSectionRva = 0x1000;
	constexpr DWORD kSectionFileOffset = 0x200;

	std::vector<byte> section;
	const size_t descriptorBytes = (imports.size() + 1) * sizeof(IMAGE_IMPORT_DESCRIPTOR);
	section.resize(descriptorBytes, 0);
	std::vector<DWORD> nameRvas;
	for (const std::string& name : imports)
	{
		nameRvas.push_back(kSectionRva + static_cast<DWORD>(section.size()));
		section.insert(section.end(), name.begin(), name.end());
		section.push_back(0);
	}
	for (size_t i = 0; i < imports.size(); ++i)
	{
		IMAGE_IMPORT_DESCRIPTOR desc{};
		desc.Name = nameRvas[i];
		std::memcpy(section.data() + i * sizeof(desc), &desc, sizeof(desc));
	}

	IMAGE_DOS_HEADER dos{};
	dos.e_magic = IMAGE_DOS_SIGNATURE;
	dos.e_lfanew = sizeof(IMAGE_DOS_HEADER);

	IMAGE_NT_HEADERS64 nt{};
	nt.Signature = IMAGE_NT_SIGNATURE;
	nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
	nt.FileHeader.NumberOfSections = 1;
	nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
	nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
	nt.OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
	nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = kSectionRva;
	nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = static_cast<DWORD>(descriptorBytes);

	IMAGE_SECTION_HEADER sec{};
	std::memcpy(sec.Name, ".idata", 6);
	sec.VirtualAddress = kSectionRva;
	sec.Misc.VirtualSize = static_cast<DWORD>(section.size());
	sec.SizeOfRawData = static_cast<DWORD>(section.size());
	sec.PointerToRawData = kSectionFileOffset;

	std::vector<byte> image(kSectionFileOffset + section.size(), 0);
	std::memcpy(image.data(), &dos, sizeof(dos));
	std::memcpy(image.data() + dos.e_lfanew, &nt, sizeof(nt));
	std::memcpy(image.data() + dos.e_lfanew + sizeof(nt), &sec, sizeof(sec));
	std::memcpy(image.data() + kSectionFileOffset, section.data(), section.size());

	std::ofstream out(path, std::ios::binary);
	out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
}

std::wstring MakeScratchDirectory()
{
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	std::wstring dir = JoinPath(temp, L"r1d_dllload_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

void RemoveTree(const std::wstring& dir)
{
	WIN32_FIND_DATAW find;
	HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &find);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring name = find.cFileName;
			if (name == L"." || name == L"..")
				continue;
			const std::wstring child = JoinPath(dir, name);
			if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				RemoveTree(child);
			else
				DeleteFileW(child.c_str());
		} while (FindNextFileW(h, &find));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

void TestIsApplicationControlBlock()
{
	Check(DllLoad_IsApplicationControlBlock(4551), "4551 (system integrity policy violation) is an application control block");
	Check(DllLoad_IsApplicationControlBlock(1260), "1260 (disabled by policy) is an application control block");
	Check(!DllLoad_IsApplicationControlBlock(126), "126 is not an application control block");
	Check(!DllLoad_IsApplicationControlBlock(193), "193 is not an application control block");
}

void TestClassifyImport()
{
	Check(DllLoad_ClassifyImport(L"vstdlib.dll") == DllLoadImportKind_t::GameFile, "vstdlib.dll is a game file");
	Check(DllLoad_ClassifyImport(L"tier0.dll") == DllLoadImportKind_t::GameFile, "tier0.dll is a game file");
	Check(DllLoad_ClassifyImport(L"VCRUNTIME140.dll") == DllLoadImportKind_t::VcRuntime, "VCRUNTIME140.dll is a Visual C++ runtime file");
	Check(DllLoad_ClassifyImport(L"MSVCP140.dll") == DllLoadImportKind_t::VcRuntime, "MSVCP140.dll is a Visual C++ runtime file");
	// R1Delta ships these two with the game's modules.
	Check(DllLoad_ClassifyImport(L"MSVCR100.dll") == DllLoadImportKind_t::GameFile, "msvcr100.dll is shipped with the game, not a redistributable");
	Check(DllLoad_ClassifyImport(L"msvcp100.dll") == DllLoadImportKind_t::GameFile, "msvcp100.dll is shipped with the game, not a redistributable");
}

void TestReadPeImportNames()
{
	const std::wstring dir = MakeScratchDirectory();
	const std::wstring image = JoinPath(dir, L"launcher.dll");
	WriteImportingImage(image, { "vstdlib.dll", "KERNEL32.dll" });
	std::vector<std::wstring> names;
	Check(DllLoad_ReadImportNames(image, names), "a well-formed image is read");
	Check(names.size() == 2 && names[0] == L"vstdlib.dll" && names[1] == L"KERNEL32.dll", "import names are returned in table order");

	const std::wstring notPe = JoinPath(dir, L"notpe.dll");
	{
		std::ofstream out(notPe, std::ios::binary);
		out << "this is not a portable executable image, only text that is long enough to pass the size check....";
	}
	std::vector<std::wstring> none;
	Check(!DllLoad_ReadImportNames(notPe, none), "a file that is not a PE image is rejected");
	Check(!DllLoad_ReadImportNames(JoinPath(dir, L"absent.dll"), none), "a file that does not exist is rejected");
	RemoveTree(dir);
}

// A game folder that lost 'vstdlib.dll': launcher.dll is there and imports it, so LoadLibrary fails with 126 and
// the message has to name the file instead of blaming the Visual C++ runtime.
void TestMissingGameModuleNamesTheFile()
{
	const std::wstring root = MakeScratchDirectory();
	const std::wstring binDir = JoinPath(JoinPath(root, L"r1delta"), L"bin_tfo");
	CreateDirectoryW(JoinPath(root, L"r1delta").c_str(), nullptr);
	CreateDirectoryW(binDir.c_str(), nullptr);
	const std::wstring launcherDll = JoinPath(binDir, L"launcher.dll");
	WriteImportingImage(launcherDll, { "KERNEL32.dll", "tier0.dll", "vstdlib.dll" });
	WriteImportingImage(JoinPath(binDir, L"tier0.dll"), { "KERNEL32.dll" });

	DllLoadDiagnosis_t d = DllLoad_Diagnose(DLLLOAD_ERROR_MOD_NOT_FOUND, launcherDll, binDir, false);
	d.m_svSystemMessage = L"The specified module could not be found.";
	Check(d.m_bLibraryExists, "the launcher module is detected as present");
	Check(d.m_svMissingImport == L"vstdlib.dll", "the missing import is vstdlib.dll");
	Check(d.m_svImportChain == L"launcher.dll", "the importer chain names launcher.dll");
	Check(d.m_bExpectedDirExists, "the game module folder is detected");

	std::wstring text = DllLoad_FormatMessage(d);
	Check(Contains(text, L"Missing file: vstdlib.dll"), "the message names the missing file");
	Check(Contains(text, JoinPath(binDir, L"vstdlib.dll")), "the message gives the exact path the file should have");
	Check(Contains(text, L"the file is gone from it"), "the message says the folder exists but the file is gone");
	Check(Contains(text, L"Reinstall R1Delta"), "the message tells the user to reinstall");
	Check(Contains(text, L"Searched after the file's own folder"), "the message lists the searched folders");
	Check(Contains(text, L"Working directory:"), "the message names the working directory");
	Check(!Contains(text, L"vc_redist"), "the message does not send the user to the Visual C++ download for a game file");
	Check(Contains(text, L"error 126") || Contains(text, L"(error 126)"), "the message carries the error code");

	// The module folder itself is gone: the library does not exist.
	const std::wstring missingDir = JoinPath(root, L"nowhere");
	d = DllLoad_Diagnose(DLLLOAD_ERROR_MOD_NOT_FOUND, JoinPath(missingDir, L"launcher.dll"), missingDir, false);
	d.m_svSystemMessage = L"The specified module could not be found.";
	text = DllLoad_FormatMessage(d);
	Check(!d.m_bLibraryExists && !d.m_bExpectedDirExists, "a missing folder is detected");
	Check(Contains(text, L"launcher.dll was not found at that path"), "an absent launcher module is reported as not found");
	Check(Contains(text, L"does not exist"), "the message says the folder does not exist");
	Check(Contains(text, JoinPath(missingDir, L"launcher.dll")), "the message names the full expected path");

	// The folder comes from R1DELTA_TFO_BIN.
	d = DllLoad_Diagnose(DLLLOAD_ERROR_MOD_NOT_FOUND, launcherDll, binDir, true);
	d.m_svSystemMessage = L"The specified module could not be found.";
	text = DllLoad_FormatMessage(d);
	Check(Contains(text, L"R1DELTA_TFO_BIN"), "a folder from the environment is named as such");

	RemoveTree(root);
}

// The real msvcr100.dll is usually installed in the system directory, so the walk would find it: the wording of a
// diagnosis that names it is checked directly.
void TestMissingShippedRuntimeIsAGameFile()
{
	DllLoadDiagnosis_t d;
	d.m_nErrorCode = DLLLOAD_ERROR_MOD_NOT_FOUND;
	d.m_svLibName = L"launcher.dll";
	d.m_svLocation = L"C:\\g\\r1delta\\bin_tfo\\launcher.dll";
	d.m_svSystemMessage = L"The specified module could not be found.";
	d.m_bLibraryExists = true;
	d.m_bExpectedDirExists = true;
	d.m_svExpectedDir = L"C:\\g\\r1delta\\bin_tfo";
	d.m_svMissingImport = L"msvcr100.dll";
	d.m_svImportChain = L"launcher.dll -> gbclient.dll";
	const std::wstring text = DllLoad_FormatMessage(d);
	Check(Contains(text, L"is a game file") && !Contains(text, L"vc_redist"), "msvcr100.dll is reported as a missing game file");
	Check(Contains(text, L"C:\\g\\r1delta\\bin_tfo\\msvcr100.dll"), "msvcr100.dll gets the game module folder as its expected path");
}

void TestMissingVcRuntimeStillGetsRuntimeAdvice()
{
	const std::wstring root = MakeScratchDirectory();
	const std::wstring dll = JoinPath(root, L"launcher.dll");
	WriteImportingImage(dll, { "msvcp140_r1d_test_absent.dll" });

	DllLoadDiagnosis_t d = DllLoad_Diagnose(DLLLOAD_ERROR_MOD_NOT_FOUND, dll, root, false);
	d.m_svSystemMessage = L"The specified module could not be found.";
	Check(d.m_svMissingImport == L"msvcp140_r1d_test_absent.dll", "the missing runtime import is found");
	const std::wstring text = DllLoad_FormatMessage(d);
	Check(Contains(text, L"Microsoft Visual C++ Redistributable"), "a missing runtime library gets the Visual C++ advice");
	Check(!Contains(text, L"is a game file"), "a missing runtime library is not blamed on the game files");
	RemoveTree(root);
}

void TestNestedImportReportsTheChain()
{
	const std::wstring root = MakeScratchDirectory();
	WriteImportingImage(JoinPath(root, L"launcher.dll"), { "engine.dll" });
	WriteImportingImage(JoinPath(root, L"engine.dll"), { "filesystem_stdio.dll" });

	DllLoadDiagnosis_t d = DllLoad_Diagnose(DLLLOAD_ERROR_MOD_NOT_FOUND, JoinPath(root, L"launcher.dll"), root, false);
	Check(d.m_svMissingImport == L"filesystem_stdio.dll", "a missing import two levels down is found");
	Check(d.m_svImportChain == L"launcher.dll -> engine.dll", "the chain names every importer");
	RemoveTree(root);
}

void TestPolicyBlockNamesTheFile()
{
	DllLoadDiagnosis_t d;
	d.m_nErrorCode = DLLLOAD_ERROR_INTEGRITY_POLICY_VIOLATION;
	d.m_svLibName = L"launcher.dll";
	d.m_svLocation = L"C:\\Users\\pilot\\AppData\\Local\\R1Delta\\app-3.0.5\\r1delta\\bin_tfo\\launcher.dll";
	d.m_svSystemMessage = L"An Application Control policy has blocked this file.";
	d.m_bLibraryExists = true;
	const std::wstring text = DllLoad_FormatMessage(d);
	Check(Contains(text, d.m_svLocation), "the policy block message names the blocked file");
	Check(Contains(text, L"An Application Control policy has blocked this file."), "the policy block message carries Windows' own text");
	Check(Contains(text, L"Smart App Control"), "the policy block message names Smart App Control");
	Check(Contains(text, L"error 4551"), "the policy block message carries the error code");
	Check(!Contains(text, L"Visual C++"), "a policy block is not blamed on the runtime");
}

void TestBadImageAndOtherErrors()
{
	DllLoadDiagnosis_t d;
	d.m_nErrorCode = DLLLOAD_ERROR_BAD_EXE_FORMAT;
	d.m_svLibName = L"tier0.dll";
	d.m_svLocation = L"C:\\x\\tier0.dll";
	d.m_svSystemMessage = L"is not a valid Win32 application.";
	Check(Contains(DllLoad_FormatMessage(d), L"not a valid 64-bit library"), "error 193 says the file is not a valid 64-bit library");

	d.m_nErrorCode = 5;
	Check(Contains(DllLoad_FormatMessage(d), L"installed completely"), "an unrelated error still gets the reinstall hint");
}

} // namespace

int main()
{
	TestIsApplicationControlBlock();
	TestClassifyImport();
	TestReadPeImportNames();
	TestMissingGameModuleNamesTheFile();
	TestMissingShippedRuntimeIsAGameFile();
	TestMissingVcRuntimeStillGetsRuntimeAdvice();
	TestNestedImportReportsTheChain();
	TestPolicyBlockNamesTheFile();
	TestBadImageAndOtherErrors();

	if (g_failures != 0)
	{
		std::printf("%d check(s) failed\n", g_failures);
		return 1;
	}

	std::printf("dll_load_diagnostics_tests: all checks passed\n");
	return 0;
}
