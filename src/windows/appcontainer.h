//=============================================================================//
//
// Purpose: Opt-in Windows AppContainer sandbox for the game executable.
//
// -----------------------------------------------------------------------------
// A process cannot be moved into an AppContainer after it was created, so the
// bootstrap executable starts itself again with SECURITY_CAPABILITIES on
// PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES. The outer process stays
// unprivileged and exits with the child's code once the sandboxed game ends.
//
// Opt-in: '-appcontainer' on the command line of Titanfall.exe or
// R1Delta_DS.exe, or R1DELTA_APPCONTAINER=1 in the environment. The launch
// arguments of the GUI launcher (stored LaunchArguments or arguments passed to
// r1delta.exe) are forwarded to Titanfall.exe, so they enable the same path.
// Nothing changes when the flag/config is absent.
//
// Grants made by the outer process before starting the child:
//   - game root and content directory: read/execute (the installation stays
//     read-only to the game);
//   - mod directory '<root>\r1delta' (addons, addonlist.txt, logs, r2port
//     cache): modify;
//   - the user data directory: modify (Saved Games for the client, or the
//     directory given with -r1delta_userdir; LocalAppData for a dedicated
//     server without an override);
//   - '<LocalAppData>\R1Delta\AppContainer' (sandbox temp/fallback data):
//     modify;
//   - HKCU\Software\R1Delta: read (content directory lookup by the launcher);
//   - the AppContainer SID is also added to the loopback exemption list with
//     CheckNetIsolation when permitted, so a client can reach a dedicated
//     server on the same machine.
//
// The container has internetClient, internetClientServer and
// privateNetworkClientServer capabilities so both the client and a dedicated
// server can use the network.
//
// When -r1delta_userdir is absent the sandbox passes one explicitly: an
// AppContainer cannot resolve Saved Games through the shell known folders.
//
// Any setup error stops the launch with a readable message instead of starting
// an unsandboxed game.
//=============================================================================//
#ifndef APPCONTAINER_H
#define APPCONTAINER_H

#include <windows.h>
#include <aclapi.h>
#include <accctrl.h>
#include <sddl.h>
#include <shlobj.h>
#include <userenv.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "userenv.lib")
#endif

// Command line switch / environment variable that enables the sandbox.
#define APPCONTAINER_PARM_W L"-appcontainer"
#define APPCONTAINER_ENV   "R1DELTA_APPCONTAINER"
#define APPCONTAINER_CHILD_ENV "R1DELTA_APPCONTAINER_CHILD"
#define APPCONTAINER_USERDIR_PARM_W L"-r1delta_userdir"

namespace AppContainerDetail
{
	// Concrete file rights (FILE_GENERIC_* include generic bits; storing the
	// mapped bits lets repeated launches compare masks exactly).
	constexpr DWORD ACCESS_READ =
		FILE_READ_DATA | FILE_READ_ATTRIBUTES | FILE_READ_EA |
		FILE_EXECUTE | READ_CONTROL | SYNCHRONIZE;

	constexpr DWORD ACCESS_MODIFY = ACCESS_READ |
		FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES |
		FILE_WRITE_EA | DELETE | FILE_DELETE_CHILD;

	// Directory-level modify without FILE_DELETE_CHILD: lets the container
	// create/replace files in '<root>\r1delta' (such as addonlist.txt) without
	// being able to delete read-only child directories like bin_delta/bin_tfo.
	constexpr DWORD ACCESS_MODDIR_ROOT = ACCESS_READ |
		FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES |
		FILE_WRITE_EA | DELETE;

	inline void AppendWin32Error(std::wstring& svError, const wchar_t* const pszWhat, const DWORD dwError)
	{
		wchar_t wszCode[32];
		swprintf_s(wszCode, L"%lu", dwError);
		svError = std::wstring(pszWhat) + L" (error " + wszCode + L")";
	}

	inline void AppendHResultError(std::wstring& svError, const wchar_t* const pszWhat, const HRESULT hr)
	{
		wchar_t wszCode[32];
		swprintf_s(wszCode, L"0x%08lX", static_cast<unsigned long>(hr));
		svError = std::wstring(pszWhat) + L" (HRESULT " + wszCode + L")";
	}

	inline void StripTrailingSeparators(std::wstring& svPath)
	{
		while (svPath.size() > 3 && (svPath.back() == L'\\' || svPath.back() == L'/'))
			svPath.pop_back();
	}

	inline std::wstring NormalizePath(const std::wstring& svPath)
	{
		wchar_t wszFull[MAX_PATH * 4];
		const DWORD nLen = GetFullPathNameW(svPath.c_str(), _countof(wszFull), wszFull, nullptr);
		std::wstring svFull = (nLen && nLen < _countof(wszFull)) ? std::wstring(wszFull, nLen) : svPath;
		StripTrailingSeparators(svFull);
		return svFull;
	}

	inline std::wstring GetCurrentDir()
	{
		wchar_t wszDir[MAX_PATH * 4];
		const DWORD nLen = GetCurrentDirectoryW(_countof(wszDir), wszDir);
		std::wstring svDir = (nLen && nLen < _countof(wszDir)) ? std::wstring(wszDir, nLen) : std::wstring();
		StripTrailingSeparators(svDir);
		return svDir;
	}

	inline bool IsDirectory(const std::wstring& svPath)
	{
		const DWORD nAttr = GetFileAttributesW(svPath.c_str());
		return nAttr != INVALID_FILE_ATTRIBUTES && (nAttr & FILE_ATTRIBUTE_DIRECTORY) != 0;
	}

	inline bool IsFile(const std::wstring& svPath)
	{
		const DWORD nAttr = GetFileAttributesW(svPath.c_str());
		return nAttr != INVALID_FILE_ATTRIBUTES && (nAttr & FILE_ATTRIBUTE_DIRECTORY) == 0;
	}

	inline bool EnsureDirectory(const std::wstring& svPath, std::wstring& svError)
	{
		if (IsDirectory(svPath))
			return true;

		std::error_code ec;
		std::filesystem::create_directories(std::filesystem::path(svPath), ec);
		if (ec || !IsDirectory(svPath))
		{
			AppendWin32Error(svError, (L"Could not create the directory \"" + svPath + L"\"").c_str(), ec ? static_cast<DWORD>(ec.value()) : GetLastError());
			return false;
		}
		return true;
	}

	// Resolves a directory path through junctions/symlinks when possible.
	inline std::wstring GetFinalDirectoryPath(const std::wstring& svPath)
	{
		HANDLE hDir = CreateFileW(svPath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
		if (hDir == INVALID_HANDLE_VALUE)
			return svPath;

		wchar_t wszFinal[MAX_PATH * 4];
		const DWORD nLen = GetFinalPathNameByHandleW(hDir, wszFinal, _countof(wszFinal), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
		CloseHandle(hDir);

		if (!nLen || nLen >= _countof(wszFinal))
			return svPath;

		std::wstring svFinal(wszFinal, nLen);
		if (svFinal.compare(0, 4, L"\\\\?\\") == 0)
			svFinal.erase(0, 4);
		StripTrailingSeparators(svFinal);
		return svFinal;
	}

	inline bool GetKnownFolderPath(const KNOWNFOLDERID& id, std::wstring& svOut)
	{
		PWSTR pwszPath = nullptr;
		const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &pwszPath);
		if (FAILED(hr) || !pwszPath)
		{
			CoTaskMemFree(pwszPath);
			return false;
		}
		svOut.assign(pwszPath);
		CoTaskMemFree(pwszPath);
		StripTrailingSeparators(svOut);
		return !svOut.empty();
	}

	inline std::wstring GetLocalAppData()
	{
		wchar_t wszPath[MAX_PATH * 4];
		const DWORD nLen = GetEnvironmentVariableW(L"LOCALAPPDATA", wszPath, _countof(wszPath));
		if (nLen && nLen < _countof(wszPath))
		{
			std::wstring svPath(wszPath, nLen);
			StripTrailingSeparators(svPath);
			return svPath;
		}

		std::wstring svPath;
		if (GetKnownFolderPath(FOLDERID_LocalAppData, svPath))
			return svPath;
		return {};
	}

	inline std::wstring ProfileNameForRoot(const std::wstring& svRootDir)
	{
		// FNV-1a over the lowercased root: a stable AppContainer profile per
		// installation root, so grants made for one root are not visible to
		// a sandboxed process of another root.
		unsigned long long nHash = 1469598103934665603ull;
		for (wchar_t ch : svRootDir)
		{
			wchar_t lower = ch;
			if (lower >= L'A' && lower <= L'Z')
				lower = static_cast<wchar_t>(lower - L'A' + L'a');
			nHash ^= static_cast<unsigned short>(lower);
			nHash *= 1099511628211ull;
		}

		wchar_t wszName[64];
		swprintf_s(wszName, L"R1Delta.Sandbox.%016llX", nHash);
		return wszName;
	}

	inline PSID GetProfileSid(const std::wstring& svProfileName, std::wstring& svError)
	{
		PSID pSid = nullptr;
		HRESULT hr = CreateAppContainerProfile(svProfileName.c_str(), L"R1Delta Sandbox",
			L"Sandboxed R1Delta game process", nullptr, 0, &pSid);
		if (FAILED(hr))
		{
			const HRESULT hrExists = HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
			if (hr != hrExists)
			{
				AppendHResultError(svError, L"CreateAppContainerProfile failed", hr);
				return nullptr;
			}

			hr = DeriveAppContainerSidFromAppContainerName(svProfileName.c_str(), &pSid);
			if (FAILED(hr))
			{
				AppendHResultError(svError, L"DeriveAppContainerSidFromAppContainerName failed", hr);
				return nullptr;
			}
		}
		return pSid;
	}

	inline bool HasAccessAce(const std::wstring& svPath, PSID pSid, const DWORD dwAccess)
	{
		PACL pDacl = nullptr;
		PSECURITY_DESCRIPTOR pSd = nullptr;
		const DWORD dwError = GetNamedSecurityInfoW(svPath.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
			nullptr, nullptr, &pDacl, nullptr, &pSd);
		if (dwError != ERROR_SUCCESS)
			return false;

		bool bFound = false;
		if (pDacl)
		{
			for (DWORD i = 0; i < pDacl->AceCount && !bFound; i++)
			{
				LPVOID pAce = nullptr;
				if (!GetAce(pDacl, i, &pAce) || !pAce)
					continue;

				const auto* pHeader = static_cast<const ACE_HEADER*>(pAce);
				if (pHeader->AceType != ACCESS_ALLOWED_ACE_TYPE)
					continue;

				const auto* pAllowed = static_cast<const ACCESS_ALLOWED_ACE*>(pAce);
				const PSID pAceSid = reinterpret_cast<PSID>(const_cast<LPDWORD>(&pAllowed->SidStart));
				if (EqualSid(pAceSid, pSid) &&
					(pAllowed->Mask & dwAccess) == dwAccess)
				{
					bFound = true;
				}
			}
		}

		if (pSd)
			LocalFree(pSd);
		return bFound;
	}

	inline DWORD AddAccessAce(const std::wstring& svPath, PSID pSid, const DWORD dwAccess, const bool bRecursive)
	{
		PACL pOldDacl = nullptr;
		PSECURITY_DESCRIPTOR pSd = nullptr;
		DWORD dwError = GetNamedSecurityInfoW(svPath.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
			nullptr, nullptr, &pOldDacl, nullptr, &pSd);
		if (dwError != ERROR_SUCCESS)
			return dwError;

		SECURITY_DESCRIPTOR_CONTROL nControl = 0;
		DWORD dwRevision = 0;
		const bool bWasProtected = pSd && GetSecurityDescriptorControl(pSd, &nControl, &dwRevision)
			&& (nControl & SE_DACL_PROTECTED) != 0;

		EXPLICIT_ACCESS_W ea = {};
		ea.grfAccessPermissions = dwAccess;
		ea.grfAccessMode = GRANT_ACCESS;
		// A recursive grant carries an inheritable ACE (Windows automatically
		// propagates the new ACE to inheriting descendants without clobbering
		// custom per-child ACLs, unlike TreeSetNamedSecurityInfoW(TREE_SEC_INFO_SET)).
		// A single-object grant must not inherit.
		ea.grfInheritance = bRecursive ? SUB_CONTAINERS_AND_OBJECTS_INHERIT : NO_INHERITANCE;
		ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
		ea.Trustee.TrusteeType = TRUSTEE_IS_UNKNOWN;
		ea.Trustee.ptstrName = static_cast<LPWSTR>(pSid);

		PACL pNewDacl = nullptr;
		dwError = SetEntriesInAclW(1, &ea, pOldDacl, &pNewDacl);
		if (dwError == ERROR_SUCCESS)
		{
			SECURITY_INFORMATION nSecInfo = DACL_SECURITY_INFORMATION;
			if (bWasProtected)
				nSecInfo |= PROTECTED_DACL_SECURITY_INFORMATION;

			dwError = SetNamedSecurityInfoW(const_cast<LPWSTR>(svPath.c_str()), SE_FILE_OBJECT,
				nSecInfo, nullptr, nullptr, pNewDacl, nullptr);
		}

		if (pNewDacl)
			LocalFree(pNewDacl);
		if (pSd)
			LocalFree(pSd);
		return dwError;
	}

	inline bool GrantAccess(const std::wstring& svPath, PSID pSid, const DWORD dwAccess,
		const bool bRecursive, std::wstring& svError)
	{
		if (HasAccessAce(svPath, pSid, dwAccess))
			return true;

		const DWORD dwError = AddAccessAce(svPath, pSid, dwAccess, bRecursive);
		if (dwError != ERROR_SUCCESS)
		{
			AppendWin32Error(svError, (L"Cannot grant AppContainer access to \"" + svPath + L"\"").c_str(), dwError);
			return false;
		}
		return true;
	}

	inline bool GrantReadTree(const std::wstring& svPath, PSID pSid, std::wstring& svError, std::vector<std::wstring>& vVisited)
	{
		if (!IsDirectory(svPath))
			return true;

		const std::wstring svFinal = GetFinalDirectoryPath(svPath);
		std::wstring svKey = svFinal;
		for (wchar_t& ch : svKey)
		{
			if (ch >= L'A' && ch <= L'Z')
				ch = static_cast<wchar_t>(ch - L'A' + L'a');
		}
		for (const std::wstring& svSeen : vVisited)
		{
			if (svSeen == svKey)
				return true;
		}
		vVisited.push_back(svKey);

		if (!GrantAccess(svPath, pSid, ACCESS_READ, true, svError))
			return false;
		if (_wcsicmp(svFinal.c_str(), svPath.c_str()) != 0 &&
			!GrantAccess(svFinal, pSid, ACCESS_READ, true, svError))
		{
			return false;
		}

		// TreeSetNamedSecurityInfo does not recurse through junctions or
		// directory symlinks. A portable/development tree can link game
		// folders to shared content, so grant the link targets as well.
		std::vector<std::wstring> vStack;
		vStack.push_back(svPath);
		while (!vStack.empty())
		{
			const std::wstring svDir = vStack.back();
			vStack.pop_back();

			WIN32_FIND_DATAW findData = {};
			const std::wstring svPattern = svDir + L"\\*";
			HANDLE hFind = FindFirstFileW(svPattern.c_str(), &findData);
			if (hFind == INVALID_HANDLE_VALUE)
				continue;

			do
			{
				if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
					continue;
				if (wcscmp(findData.cFileName, L".") == 0 || wcscmp(findData.cFileName, L"..") == 0)
					continue;

				const std::wstring svChild = svDir + L"\\" + findData.cFileName;
				if (findData.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
				{
					const std::wstring svTarget = GetFinalDirectoryPath(svChild);
					if (!svTarget.empty() && _wcsicmp(svTarget.c_str(), svChild.c_str()) != 0)
					{
						if (!GrantReadTree(svTarget, pSid, svError, vVisited))
						{
							FindClose(hFind);
							return false;
						}
					}
				}
				else
				{
					vStack.push_back(svChild);
				}
			} while (FindNextFileW(hFind, &findData));

			FindClose(hFind);
		}

		return true;
	}

	inline bool GrantRegistryKey(HKEY hRoot, const wchar_t* const pszSubKey, PSID pSid, std::wstring& svError)
	{
		HKEY hKey = nullptr;
		const LSTATUS lOpen = RegOpenKeyExW(hRoot, pszSubKey, 0,
			KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | READ_CONTROL | WRITE_DAC, &hKey);
		if (lOpen == ERROR_FILE_NOT_FOUND)
			return true; // No launcher settings to read.

		if (lOpen != ERROR_SUCCESS)
		{
			AppendWin32Error(svError, (L"Cannot open registry key \"" + std::wstring(pszSubKey) + L"\" for the AppContainer grant").c_str(), static_cast<DWORD>(lOpen));
			return false;
		}

		PACL pOldDacl = nullptr;
		PSECURITY_DESCRIPTOR pSd = nullptr;
		DWORD dwError = GetSecurityInfo(hKey, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
			nullptr, nullptr, &pOldDacl, nullptr, &pSd);
		if (dwError == ERROR_SUCCESS)
		{
			EXPLICIT_ACCESS_W ea = {};
			ea.grfAccessPermissions = KEY_READ;
			ea.grfAccessMode = GRANT_ACCESS;
			ea.grfInheritance = NO_INHERITANCE;
			ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
			ea.Trustee.TrusteeType = TRUSTEE_IS_UNKNOWN;
			ea.Trustee.ptstrName = static_cast<LPWSTR>(pSid);

			PACL pNewDacl = nullptr;
			dwError = SetEntriesInAclW(1, &ea, pOldDacl, &pNewDacl);
			if (dwError == ERROR_SUCCESS)
			{
				dwError = SetSecurityInfo(hKey, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
					nullptr, nullptr, pNewDacl, nullptr);
				LocalFree(pNewDacl);
			}
		}
		if (pSd)
			LocalFree(pSd);
		RegCloseKey(hKey);

		if (dwError != ERROR_SUCCESS)
		{
			AppendWin32Error(svError, (L"Cannot grant AppContainer read access to registry key \"" + std::wstring(pszSubKey) + L"\"").c_str(), dwError);
			return false;
		}
		return true;
	}

	inline std::wstring GetRegistryInstallPath()
	{
		wchar_t wszDir[MAX_PATH * 4];
		DWORD nBytes = sizeof(wszDir);
		if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\R1Delta", L"InstallPath", RRF_RT_REG_SZ, nullptr, wszDir, &nBytes) != ERROR_SUCCESS)
			return {};
		std::wstring svDir(wszDir);
		StripTrailingSeparators(svDir);
		return svDir;
	}

	inline std::wstring FindContentDir(const std::wstring& svRootDir, const std::wstring& svCurrentDir)
	{
		const std::wstring candidates[] =
		{
			svCurrentDir,
			svRootDir,
			GetRegistryInstallPath(),
		};

		for (const std::wstring& svCandidate : candidates)
		{
			if (svCandidate.empty())
				continue;
			if (IsFile(svCandidate + L"\\r1\\GameInfo.txt"))
				return svCandidate;
		}
		return {};
	}

	inline std::wstring QuoteArg(const std::wstring& svArg)
	{
		if (svArg.empty())
			return L"\"\"";

		bool bNeedQuotes = false;
		for (const wchar_t ch : svArg)
		{
			if (ch == L' ' || ch == L'\t' || ch == L'"' || ch == L'\n' || ch == L'\v')
			{
				bNeedQuotes = true;
				break;
			}
		}
		if (!bNeedQuotes)
			return svArg;

		std::wstring svQuoted = L"\"";
		size_t nBackslashes = 0;
		for (const wchar_t ch : svArg)
		{
			if (ch == L'\\')
			{
				++nBackslashes;
			}
			else if (ch == L'"')
			{
				svQuoted.append(nBackslashes * 2 + 1, L'\\');
				svQuoted.push_back(L'"');
				nBackslashes = 0;
			}
			else
			{
				svQuoted.append(nBackslashes, L'\\');
				svQuoted.push_back(ch);
				nBackslashes = 0;
			}
		}
		svQuoted.append(nBackslashes * 2, L'\\');
		svQuoted.push_back(L'"');
		return svQuoted;
	}

	inline std::wstring BuildCommandLine(const std::wstring& svExePath, const std::vector<std::wstring>& vArgs)
	{
		std::wstring svCmd = QuoteArg(svExePath);
		for (const std::wstring& svArg : vArgs)
		{
			svCmd += L' ';
			svCmd += QuoteArg(svArg);
		}
		return svCmd;
	}

	inline std::wstring GetEnvironmentVariableString(const wchar_t* const pszName)
	{
		const DWORD nLen = GetEnvironmentVariableW(pszName, nullptr, 0);
		if (!nLen)
			return {};
		std::wstring svValue(nLen, L'\0');
		const DWORD nGot = GetEnvironmentVariableW(pszName, svValue.data(), nLen);
		if (!nGot || nGot >= nLen)
			return {};
		svValue.resize(nGot);
		return svValue;
	}

	// Copies the current environment block, replaces/adds entries and keeps
	// the case-insensitive name ordering CreateProcess expects.
	inline bool BuildEnvironmentBlock(std::vector<std::wstring>& vEntries,
		const std::vector<std::pair<std::wstring, std::wstring>>& vOverrides, std::wstring& svError)
	{
		vEntries.clear();

		LPWCH pEnv = GetEnvironmentStringsW();
		if (!pEnv)
		{
			AppendWin32Error(svError, L"GetEnvironmentStringsW failed", GetLastError());
			return false;
		}

		const auto IsOverridden = [&](const std::wstring& svName)
		{
			if (_wcsicmp(svName.c_str(), L"R1DELTA_APPCONTAINER_CHILD") == 0 ||
				_wcsicmp(svName.c_str(), L"R1DELTA_APPCONTAINER") == 0)
			{
				return true;
			}
			for (const auto& overrideEntry : vOverrides)
			{
				if (_wcsicmp(svName.c_str(), overrideEntry.first.c_str()) == 0)
					return true;
			}
			return false;
		};

		for (const wchar_t* p = pEnv; *p; p += wcslen(p) + 1)
		{
			std::wstring svEntry(p);
			const size_t nEq = svEntry.find(L'=');
			if (nEq == std::wstring::npos)
				continue;
			const std::wstring svName = svEntry.substr(0, nEq);
			if (IsOverridden(svName))
				continue;
			vEntries.push_back(std::move(svEntry));
		}
		FreeEnvironmentStringsW(pEnv);

		vEntries.push_back(std::wstring(L"R1DELTA_APPCONTAINER_CHILD=1"));
		for (const auto& overrideEntry : vOverrides)
			vEntries.push_back(overrideEntry.first + L"=" + overrideEntry.second);

		std::sort(vEntries.begin(), vEntries.end(), [](const std::wstring& a, const std::wstring& b)
		{
			// '=' sorts before everything: the special "=C:=" drive entries
			// go first, which is what Windows expects.
			const size_t nA = a.find(L'=');
			const size_t nB = b.find(L'=');
			const size_t nMin = (std::min)(nA, nB);
			const int nCmp = _wcsnicmp(a.c_str(), b.c_str(), nMin);
			if (nCmp != 0)
				return nCmp < 0;
			if (nA != nB)
				return nA < nB;
			return _wcsicmp(a.c_str(), b.c_str()) < 0;
		});
		return true;
	}

	inline std::wstring ReadRegistryString(const HKEY hRoot, const wchar_t* const pszKey,
		const wchar_t* const pszValue, const REGSAM nView)
	{
		HKEY hKey = nullptr;
		if (RegOpenKeyExW(hRoot, pszKey, 0, KEY_READ | nView, &hKey) != ERROR_SUCCESS)
			return {};

		wchar_t wszValue[MAX_PATH * 4];
		DWORD nBytes = sizeof(wszValue);
		DWORD nType = 0;
		const LSTATUS lStatus = RegQueryValueExW(hKey, pszValue, nullptr, &nType,
			reinterpret_cast<LPBYTE>(wszValue), &nBytes);
		RegCloseKey(hKey);
		if (lStatus != ERROR_SUCCESS || (nType != REG_SZ && nType != REG_EXPAND_SZ) || nBytes < sizeof(wchar_t))
			return {};

		std::wstring svValue(wszValue);
		if (nType == REG_EXPAND_SZ)
		{
			wchar_t wszExpanded[MAX_PATH * 4];
			const DWORD nExpanded = ExpandEnvironmentStringsW(svValue.c_str(), wszExpanded, _countof(wszExpanded));
			if (nExpanded && nExpanded <= _countof(wszExpanded))
				svValue.assign(wszExpanded);
		}
		StripTrailingSeparators(svValue);
		return svValue;
	}

	// Titanfall 2 (the R2 content source) is discovered through the registry
	// by the game; an AppContainer cannot read HKLM keys it was not granted.
	// The outer process resolves the same key (both registry views) and gives
	// the child the documented R1DELTA_TITANFALL2_PATH override instead.
	inline std::wstring FindTitanfall2Install()
	{
		const std::wstring svEnv = GetEnvironmentVariableString(L"R1DELTA_TITANFALL2_PATH");
		if (!svEnv.empty())
		{
			const std::wstring svRoot = NormalizePath(svEnv);
			if (IsDirectory(svRoot))
				return svRoot;
		}

		for (const REGSAM nView : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
		{
			std::wstring svInstall = ReadRegistryString(HKEY_LOCAL_MACHINE,
				L"SOFTWARE\\Respawn\\Titanfall2", L"Install Dir", nView);
			if (svInstall.empty())
				continue;
			svInstall = NormalizePath(svInstall);
			if (IsFile(svInstall + L"\\bin\\x64_retail\\rtech_game.dll"))
				return svInstall;
		}
		return {};
	}

	inline std::vector<wchar_t> MakeEnvironmentBlock(const std::vector<std::wstring>& vEntries)
	{
		std::vector<wchar_t> block;
		for (const std::wstring& svEntry : vEntries)
		{
			block.insert(block.end(), svEntry.begin(), svEntry.end());
			block.push_back(L'\0');
		}
		block.push_back(L'\0');
		return block;
	}

	inline bool TryAddLoopbackExemption(const std::wstring& svProfileName)
	{
		wchar_t wszSysDir[MAX_PATH];
		const UINT nLen = GetSystemDirectoryW(wszSysDir, _countof(wszSysDir));
		if (!nLen || nLen >= _countof(wszSysDir))
			return false;

		const std::wstring svTool = std::wstring(wszSysDir, nLen) + L"\\CheckNetIsolation.exe";
		if (!IsFile(svTool))
			return false;

		std::wstring svCmd = QuoteArg(svTool) + L" LoopbackExempt -a -n=" + svProfileName;
		STARTUPINFOW si = {};
		si.cb = sizeof(si);
		PROCESS_INFORMATION pi = {};
		if (!CreateProcessW(svTool.c_str(), svCmd.data(), nullptr, nullptr, FALSE,
			CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
		{
			return false;
		}

		const DWORD nWait = WaitForSingleObject(pi.hProcess, 15000);
		DWORD dwExitCode = 1;
		if (nWait == WAIT_OBJECT_0)
			GetExitCodeProcess(pi.hProcess, &dwExitCode);
		else
			TerminateProcess(pi.hProcess, 1);

		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		return nWait == WAIT_OBJECT_0 && dwExitCode == 0;
	}

	inline std::vector<std::wstring> ParseCommandLine(const wchar_t* const pwszCmdLine, std::wstring& svError)
	{
		std::vector<std::wstring> vArgs;
		int nArgc = 0;
		LPWSTR* ppwszArgs = CommandLineToArgvW(pwszCmdLine, &nArgc);
		if (!ppwszArgs)
		{
			AppendWin32Error(svError, L"CommandLineToArgvW failed", GetLastError());
			return vArgs;
		}

		vArgs.reserve(static_cast<size_t>(nArgc));
		for (int i = 0; i < nArgc; i++)
			vArgs.emplace_back(ppwszArgs[i]);
		LocalFree(ppwszArgs);
		return vArgs;
	}
}

//-----------------------------------------------------------------------------
// Purpose: true when the current process token is an AppContainer token
//-----------------------------------------------------------------------------
inline bool AppContainer_IsCurrentProcess()
{
	HANDLE hToken = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
		return false;

	DWORD dwIsAppContainer = 0;
	DWORD dwReturned = 0;
	const BOOL bOk = GetTokenInformation(hToken, TokenIsAppContainer,
		&dwIsAppContainer, sizeof(dwIsAppContainer), &dwReturned);
	CloseHandle(hToken);
	return bOk && dwIsAppContainer != 0;
}

//-----------------------------------------------------------------------------
// Purpose: true when the command line or environment asks for the sandbox
//-----------------------------------------------------------------------------
inline bool AppContainer_IsRequested(const wchar_t* const pwszCmdLine)
{
	// Only trust the child marker when the process token is genuinely an
	// AppContainer token; a spoofed R1DELTA_APPCONTAINER_CHILD=1 outside an
	// AppContainer must never bypass sandboxing.
	if (AppContainer_IsCurrentProcess())
		return false;

	if (pwszCmdLine)
	{
		int nArgc = 0;
		if (LPWSTR* ppwszArgs = CommandLineToArgvW(pwszCmdLine, &nArgc))
		{
			for (int i = 1; i < nArgc; i++)
			{
				if (_wcsicmp(ppwszArgs[i], APPCONTAINER_PARM_W) == 0)
				{
					LocalFree(ppwszArgs);
					return true;
				}
			}
			LocalFree(ppwszArgs);
		}
	}

	const std::wstring svEnv = AppContainerDetail::GetEnvironmentVariableString(L"R1DELTA_APPCONTAINER");
	return !svEnv.empty() && svEnv != L"0";
}

inline bool AppContainer_HasSpoofedChildMarker()
{
	return !AppContainer_IsCurrentProcess()
		&& AppContainerDetail::GetEnvironmentVariableString(L"R1DELTA_APPCONTAINER_CHILD") == L"1";
}

//-----------------------------------------------------------------------------
// Purpose: starts the current executable inside the AppContainer and waits
//          for it. The caller returns the child's exit code to its own caller.
// Input  : svExePath    - full path of the executable to start
//          svRootDir    - installation root (directory of the executable)
//          bDedicated   - console/dedicated server mode
//          pdwExitCode  - receives the child's exit code
//          svError      - receives a readable reason on failure
// Output : true when the sandboxed process ran; false on setup/launch failure
//-----------------------------------------------------------------------------
inline bool AppContainer_Relaunch(const std::wstring& svExePath, const std::wstring& svRootDir,
	const bool bDedicated, DWORD* const pdwExitCode, std::wstring& svError)
{
	using namespace AppContainerDetail;

	const std::wstring svNormalizedRoot = NormalizePath(svRootDir);
	const std::wstring svProfileName = ProfileNameForRoot(svNormalizedRoot);
	const std::wstring svCurrentDir = GetCurrentDir();

	PSID pProfileSid = GetProfileSid(svProfileName, svError);
	if (!pProfileSid)
		return false;

	PSID pCapabilitySids[4] = {};
	const wchar_t* const s_CapabilityStrings[4] =
	{
		L"S-1-15-3-1", // internetClient
		L"S-1-15-3-2", // internetClientServer
		L"S-1-15-3-3", // privateNetworkClientServer
		// microphone (derived well-known capability SID for client voice chat)
		L"S-1-15-3-1024-3996699186-3595629362-3480063212-3905085333-2276303035-3068169911-3004821721-4252886170",
	};
	const size_t nCapabilityCount = bDedicated ? 3 : 4;

	bool bSuccess = false;
	std::wstring svExePathForLaunch = NormalizePath(svExePath);
	std::vector<std::wstring> vArgs;

	do
	{
		bool bCapsOk = true;
		for (size_t i = 0; i < nCapabilityCount; i++)
		{
			if (!ConvertStringSidToSidW(s_CapabilityStrings[i], &pCapabilitySids[i]))
			{
				AppendWin32Error(svError, L"ConvertStringSidToSidW failed for a sandbox capability", GetLastError());
				bCapsOk = false;
				break;
			}
		}
		if (!bCapsOk)
			break;

		// Strip the request switch from the child's command line and find an
		// explicit user directory override.
		std::vector<std::wstring> vParsed = ParseCommandLine(GetCommandLineW(), svError);
		if (vParsed.empty())
			break;

		std::wstring svExplicitUserDir;
		for (size_t i = 1; i < vParsed.size(); i++)
		{
			if (_wcsicmp(vParsed[i].c_str(), APPCONTAINER_PARM_W) == 0)
				continue;
			if (_wcsicmp(vParsed[i].c_str(), APPCONTAINER_USERDIR_PARM_W) == 0 && i + 1 < vParsed.size())
			{
				svExplicitUserDir = vParsed[i + 1];
				vArgs.push_back(vParsed[i]);
				vArgs.push_back(vParsed[i + 1]);
				++i;
				continue;
			}
			vArgs.push_back(vParsed[i]);
		}

		// AppContainer processes cannot resolve Saved Games through the shell.
		// Pass the user directory explicitly: the same directory the unsandboxed
		// client uses, or an isolated LocalAppData directory for a dedicated
		// server without an override.
		std::wstring svUserDirRoot;
		if (!svExplicitUserDir.empty())
		{
			svUserDirRoot = svExplicitUserDir;
			if (svUserDirRoot.size() < 2 || svUserDirRoot[1] != L':')
			{
				if (svUserDirRoot.empty() || (svUserDirRoot[0] != L'\\' && svUserDirRoot[0] != L'/'))
					svUserDirRoot = svCurrentDir + L"\\" + svUserDirRoot;
			}
			svUserDirRoot = NormalizePath(svUserDirRoot);
		}
		else if (!bDedicated)
		{
			std::wstring svSavedGames;
			if (GetKnownFolderPath(FOLDERID_SavedGames, svSavedGames))
			{
				svUserDirRoot = svSavedGames;
			}
			else
			{
				const std::wstring svLocalAppData = GetLocalAppData();
				if (!svLocalAppData.empty())
					svUserDirRoot = svLocalAppData + L"\\R1Delta\\AppContainer\\userdata";
			}
			if (!svUserDirRoot.empty())
			{
				vArgs.push_back(APPCONTAINER_USERDIR_PARM_W);
				vArgs.push_back(svUserDirRoot);
			}
		}
		else
		{
			const std::wstring svLocalAppData = GetLocalAppData();
			if (!svLocalAppData.empty())
				svUserDirRoot = svLocalAppData + L"\\R1Delta\\AppContainer\\dedicated";
			if (!svUserDirRoot.empty())
			{
				vArgs.push_back(APPCONTAINER_USERDIR_PARM_W);
				vArgs.push_back(svUserDirRoot);
			}
		}

		if (svUserDirRoot.empty())
		{
			svError = L"Could not resolve a writable user data directory for the sandboxed game";
			break;
		}

		// --- Read-only game installation ---
		std::vector<std::wstring> vVisitedRoots;
		if (!GrantReadTree(svNormalizedRoot, pProfileSid, svError, vVisitedRoots))
			break;

		// The directory holding the game's modules can be overridden outside
		// the root by R1DELTA_TFO_BIN.
		const std::wstring svBinDir = GetEnvironmentVariableString(L"R1DELTA_TFO_BIN");
		if (!svBinDir.empty())
		{
			const std::wstring svFullBinDir = NormalizePath(svBinDir);
			if (!GrantReadTree(svFullBinDir, pProfileSid, svError, vVisitedRoots))
				break;
		}

		const std::wstring svContentDir = FindContentDir(svNormalizedRoot, svCurrentDir);
		if (!svContentDir.empty() && !GrantReadTree(svContentDir, pProfileSid, svError, vVisitedRoots))
			break;

		// --- Writable 'MOD' directory (<contentDir>\r1: addonlist.txt & addons) ---
		// r1delta/GameInfo.txt lists 'Game r1' first so the engine's 'MOD' path
		// resolves to <contentDir>\r1 (where addonlist.txt and addons\ live).
		// Grant non-inheriting root modify (without FILE_DELETE_CHILD) so
		// addonlist.txt.tmp can be created/renamed atomically, and recursive
		// modify only on addons\ so stock r1\ content stays read-only.
		const std::wstring svR1ModDir = (!svContentDir.empty() ? svContentDir : svNormalizedRoot) + L"\\r1";
		if (IsDirectory(svR1ModDir))
		{
			const std::wstring svFinalR1ModDir = GetFinalDirectoryPath(svR1ModDir);
			if (!GrantAccess(svR1ModDir, pProfileSid, ACCESS_MODDIR_ROOT, false, svError))
				break;
			if (_wcsicmp(svFinalR1ModDir.c_str(), svR1ModDir.c_str()) != 0 &&
				!GrantAccess(svFinalR1ModDir, pProfileSid, ACCESS_MODDIR_ROOT, false, svError))
			{
				break;
			}
			const std::wstring svR1AddonList = svR1ModDir + L"\\addonlist.txt";
			if (IsFile(svR1AddonList) && !GrantAccess(svR1AddonList, pProfileSid, ACCESS_MODIFY, false, svError))
				break;
			const std::wstring svR1AddonsDir = svR1ModDir + L"\\addons";
			if (!EnsureDirectory(svR1AddonsDir, svError))
				break;
			const std::wstring svFinalR1AddonsDir = GetFinalDirectoryPath(svR1AddonsDir);
			if (!GrantAccess(svR1AddonsDir, pProfileSid, ACCESS_MODIFY, true, svError))
				break;
			if (_wcsicmp(svFinalR1AddonsDir.c_str(), svR1AddonsDir.c_str()) != 0 && IsDirectory(svFinalR1AddonsDir) &&
				!GrantAccess(svFinalR1AddonsDir, pProfileSid, ACCESS_MODIFY, true, svError))
			{
				break;
			}
		}

		// --- Writable mod directory (addons, addonlist.txt, logs, cfg, r2port
		// cache, shadercache, config) ---
		const std::wstring svModDir = svNormalizedRoot + L"\\r1delta";
		if (!EnsureDirectory(svModDir, svError))
			break;
		if (!GrantReadTree(svModDir, pProfileSid, svError, vVisitedRoots))
			break;
		{
			// The mod directory root holds the addon list file and its atomic
			// temp sibling, so grant modify WITHOUT FILE_DELETE_CHILD and
			// without inheritance, so bin_delta/bin_tfo and base scripts stay
			// read-only and undeletable. Only the data folders below are
			// writable trees (created beforehand so clean installs work too).
			const std::wstring svFinalModDir = GetFinalDirectoryPath(svModDir);
			if (!GrantAccess(svModDir, pProfileSid, ACCESS_MODDIR_ROOT, false, svError))
				break;
			if (_wcsicmp(svFinalModDir.c_str(), svModDir.c_str()) != 0 &&
				!GrantAccess(svFinalModDir, pProfileSid, ACCESS_MODDIR_ROOT, false, svError))
			{
				break;
			}
			const std::wstring svAddonList = svModDir + L"\\addonlist.txt";
			if (IsFile(svAddonList) && !GrantAccess(svAddonList, pProfileSid, ACCESS_MODIFY, false, svError))
				break;
			for (const wchar_t* const pwszSubDir : { L"logs", L"addons", L"cfg", L"r2port", L"shadercache", L"config", L"crashes" })
			{
				const std::wstring svSubDir = svModDir + L"\\" + pwszSubDir;
				if (!EnsureDirectory(svSubDir, svError))
					break;
				const std::wstring svFinalSubDir = GetFinalDirectoryPath(svSubDir);
				if (!GrantAccess(svSubDir, pProfileSid, ACCESS_MODIFY, true, svError))
					break;
				if (_wcsicmp(svFinalSubDir.c_str(), svSubDir.c_str()) != 0 && IsDirectory(svFinalSubDir) &&
					!GrantAccess(svFinalSubDir, pProfileSid, ACCESS_MODIFY, true, svError))
				{
					break;
				}
			}
			if (!svError.empty())
				break;
			// Crash reports and crash stage trace live at <root>\crashes and <root>\crash.
			for (const wchar_t* const pwszCrashDir : { L"crashes", L"crash" })
			{
				const std::wstring svCrashDir = svNormalizedRoot + L"\\" + pwszCrashDir;
				if (!EnsureDirectory(svCrashDir, svError))
					break;
				if (!GrantAccess(svCrashDir, pProfileSid, ACCESS_MODIFY, true, svError))
					break;
			}
			if (!svError.empty())
				break;
		}

		// --- Sandbox data directory under LocalAppData (temp and fallback) ---
		std::wstring svSandboxTemp;
		const std::wstring svLocalAppData = GetLocalAppData();
		if (!svLocalAppData.empty())
		{
			const std::wstring svSandboxData = svLocalAppData + L"\\R1Delta\\AppContainer";
			svSandboxTemp = svSandboxData + L"\\temp";
			if (!EnsureDirectory(svSandboxData, svError))
				break;
			if (!EnsureDirectory(svSandboxTemp, svError))
				break;
			if (!GrantAccess(svSandboxData, pProfileSid, ACCESS_MODIFY, true, svError))
				break;
		}

		// --- User data directory ---
		// The SDK redirects SHGetFolderPathA(CSIDL_PERSONAL) to the override
		// root and the engine appends '/Respawn/R1Delta'. Keep the client's
		// Saved Games directory so settings carry over into and out of the
		// sandbox; a dedicated server without an override uses LocalAppData.
		// Only the profile directory is writable to the container.
		{
			const std::wstring svRespawn = svUserDirRoot + L"\\Respawn";
			const std::wstring svProfileRoot = svRespawn + L"\\R1Delta";
			if (!EnsureDirectory(svUserDirRoot, svError) || !EnsureDirectory(svRespawn, svError) || !EnsureDirectory(svProfileRoot, svError))
				break;
			if (!GrantAccess(svUserDirRoot, pProfileSid, ACCESS_READ, false, svError))
				break;
			if (!GrantAccess(svRespawn, pProfileSid, ACCESS_READ, false, svError))
				break;
			if (!GrantAccess(svProfileRoot, pProfileSid, ACCESS_MODIFY, true, svError))
				break;
		}

		// --- Launcher registry settings (install path lookup) ---
		if (!GrantRegistryKey(HKEY_CURRENT_USER, L"Software\\R1Delta", pProfileSid, svError))
			break;

		// --- Loopback exemption for same-machine client <-> server ---
		// Best effort: adding the exemption needs elevation on most systems;
		// remote networking works without it.
		if (!TryAddLoopbackExemption(svProfileName))
		{
			if (bDedicated && GetConsoleWindow())
				fwprintf(stderr, L"R1Delta: could not add the AppContainer loopback exemption; a client on this machine may not reach a local sandboxed server.\n");
		}

		// --- Process attributes: AppContainer SID + capabilities (+ explicit std handle list) ---
		SID_AND_ATTRIBUTES capabilityAttrs[4] = {};
		for (size_t i = 0; i < nCapabilityCount; i++)
		{
			capabilityAttrs[i].Sid = pCapabilitySids[i];
			capabilityAttrs[i].Attributes = SE_GROUP_ENABLED;
		}

		SECURITY_CAPABILITIES securityCapabilities = {};
		securityCapabilities.AppContainerSid = pProfileSid;
		securityCapabilities.Capabilities = capabilityAttrs;
		securityCapabilities.CapabilityCount = static_cast<DWORD>(nCapabilityCount);

		HANDLE inheritedHandles[3] = {};
		DWORD nInheritedHandles = 0;
		HANDLE hStdIn = nullptr;
		HANDLE hStdOut = nullptr;
		HANDLE hStdErr = nullptr;
		if (bDedicated)
		{
			const auto addStdHandle = [&](const DWORD dwStdId, HANDLE& hOut)
			{
				const HANDLE h = GetStdHandle(dwStdId);
				if (!h || h == INVALID_HANDLE_VALUE)
					return;
				const DWORD dwType = GetFileType(h);
				if (dwType == FILE_TYPE_UNKNOWN && GetLastError() != NO_ERROR)
					return;
				// Real kernel handles (pipes, files, NUL device) must be listed in
				// PROC_THREAD_ATTRIBUTE_HANDLE_LIST when STARTF_USESTDHANDLES is set.
				// Only actual console handles (where GetConsoleMode succeeds) are
				// omitted from the explicit handle list.
				DWORD dwConsoleMode = 0;
				const bool bIsConsole = (dwType == FILE_TYPE_CHAR && GetConsoleMode(h, &dwConsoleMode) != FALSE);
				if (bIsConsole)
				{
					hOut = h;
					return;
				}
				if (!SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
					return;
				hOut = h;
				for (DWORD j = 0; j < nInheritedHandles; ++j)
				{
					if (inheritedHandles[j] == h)
						return;
				}
				inheritedHandles[nInheritedHandles++] = h;
			};
			addStdHandle(STD_INPUT_HANDLE, hStdIn);
			addStdHandle(STD_OUTPUT_HANDLE, hStdOut);
			addStdHandle(STD_ERROR_HANDLE, hStdErr);
		}

		const DWORD nAttrCount = (nInheritedHandles > 0) ? 2u : 1u;
		SIZE_T nAttrSize = 0;
		InitializeProcThreadAttributeList(nullptr, nAttrCount, 0, &nAttrSize);
		if (!nAttrSize)
		{
			AppendWin32Error(svError, L"InitializeProcThreadAttributeList (sizing) failed", GetLastError());
			break;
		}

		std::vector<BYTE> vAttrBuffer(nAttrSize);
		auto pAttrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(vAttrBuffer.data());
		if (!InitializeProcThreadAttributeList(pAttrList, nAttrCount, 0, &nAttrSize))
		{
			AppendWin32Error(svError, L"InitializeProcThreadAttributeList failed", GetLastError());
			break;
		}

		bool bAttrListReady = true;
		if (!UpdateProcThreadAttribute(pAttrList, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
			&securityCapabilities, sizeof(securityCapabilities), nullptr, nullptr))
		{
			AppendWin32Error(svError, L"UpdateProcThreadAttribute(SECURITY_CAPABILITIES) failed", GetLastError());
			bAttrListReady = false;
		}
		if (bAttrListReady && nInheritedHandles > 0)
		{
			if (!UpdateProcThreadAttribute(pAttrList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
				inheritedHandles, nInheritedHandles * sizeof(HANDLE), nullptr, nullptr))
			{
				AppendWin32Error(svError, L"UpdateProcThreadAttribute(HANDLE_LIST) failed", GetLastError());
				bAttrListReady = false;
			}
		}

		if (!bAttrListReady)
		{
			DeleteProcThreadAttributeList(pAttrList);
			break;
		}

		STARTUPINFOEXW startupInfo = {};
		startupInfo.StartupInfo.cb = sizeof(startupInfo);
		startupInfo.lpAttributeList = pAttrList;

		BOOL bInheritHandles = (nInheritedHandles > 0) ? TRUE : FALSE;
		if (bDedicated && nInheritedHandles > 0)
		{
			startupInfo.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;
			startupInfo.StartupInfo.hStdInput = hStdIn;
			startupInfo.StartupInfo.hStdOutput = hStdOut;
			startupInfo.StartupInfo.hStdError = hStdErr;
		}

		std::vector<std::pair<std::wstring, std::wstring>> vEnvOverrides;
		if (!svSandboxTemp.empty())
		{
			vEnvOverrides.emplace_back(L"TEMP", svSandboxTemp);
			vEnvOverrides.emplace_back(L"TMP", svSandboxTemp);
		}
		const std::wstring svTitanfall2 = FindTitanfall2Install();
		if (!svTitanfall2.empty())
		{
			// Optional external content: a missing grant only costs the R2
			// converted maps, so warn instead of aborting the launch.
			std::wstring svR2Error;
			if (!GrantReadTree(svTitanfall2, pProfileSid, svR2Error, vVisitedRoots))
			{
				if (bDedicated && GetConsoleWindow())
					fwprintf(stderr, L"R1Delta: the AppContainer could not read the Titanfall 2 install: %ls\n", svR2Error.c_str());
			}
			vEnvOverrides.emplace_back(L"R1DELTA_TITANFALL2_PATH", svTitanfall2);
		}
		for (const wchar_t* const wszR5Env : { L"R1DELTA_R5_PATH", L"R5PORT_CACHE_DIR" })
		{
			const std::wstring svR5Dir = GetEnvironmentVariableString(wszR5Env);
			if (!svR5Dir.empty() && IsDirectory(svR5Dir))
			{
				std::wstring svR5Error;
				GrantReadTree(svR5Dir, pProfileSid, svR5Error, vVisitedRoots);
			}
		}

		std::vector<std::wstring> vEnvironment;
		if (!BuildEnvironmentBlock(vEnvironment, vEnvOverrides, svError))
		{
			DeleteProcThreadAttributeList(pAttrList);
			break;
		}
		const std::vector<wchar_t> vEnvBlock = MakeEnvironmentBlock(vEnvironment);

		const std::wstring svCommandLine = BuildCommandLine(svExePathForLaunch, vArgs);
		std::vector<wchar_t> vCmdLine(svCommandLine.begin(), svCommandLine.end());
		vCmdLine.push_back(L'\0');

		// Bind the child's lifetime to the outer wrapper via a Job Object so
		// terminating the wrapper never orphans the sandboxed game process.
		HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
		if (hJob)
		{
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli = {};
			jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
			if (!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli)))
			{
				CloseHandle(hJob);
				hJob = nullptr;
			}
		}

		PROCESS_INFORMATION processInfo = {};
		const DWORD dwCreateFlags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED;
		const BOOL bCreated = CreateProcessW(svExePathForLaunch.c_str(), vCmdLine.data(), nullptr, nullptr,
			bInheritHandles, dwCreateFlags,
			const_cast<wchar_t*>(vEnvBlock.data()), svCurrentDir.c_str(), &startupInfo.StartupInfo, &processInfo);

		DWORD dwCreateError = GetLastError();
		DeleteProcThreadAttributeList(pAttrList);

		if (!bCreated)
		{
			if (hJob)
				CloseHandle(hJob);
			AppendWin32Error(svError, (L"CreateProcessW inside the AppContainer failed for \"" + svExePathForLaunch + L"\"").c_str(), dwCreateError);
			break;
		}

		if (hJob)
			AssignProcessToJobObject(hJob, processInfo.hProcess);

		ResumeThread(processInfo.hThread);
		CloseHandle(processInfo.hThread);

		WaitForSingleObject(processInfo.hProcess, INFINITE);
		DWORD dwExitCode = 1;
		GetExitCodeProcess(processInfo.hProcess, &dwExitCode);
		CloseHandle(processInfo.hProcess);
		if (hJob)
			CloseHandle(hJob);

		if (pdwExitCode)
			*pdwExitCode = dwExitCode;
		bSuccess = true;
	} while (false);

	for (size_t i = 0; i < _countof(pCapabilitySids); i++)
	{
		if (pCapabilitySids[i])
			LocalFree(pCapabilitySids[i]);
		pCapabilitySids[i] = nullptr;
	}
	if (pProfileSid)
		FreeSid(pProfileSid);

	return bSuccess;
}

#endif // APPCONTAINER_H
