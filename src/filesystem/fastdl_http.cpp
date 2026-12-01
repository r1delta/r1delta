//=============================================================================//
//
// Purpose: Streaming WinHTTP client and end-to-end signed-addon download,
//          verification, and atomic installation pipeline.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/fastdl_http.h"
#include "filesystem/fastdl_archive.h"

#include <winhttp.h>
#include <fstream>
#include <random>

#pragma comment(lib, "winhttp.lib")

static constexpr wchar_t FASTDL_USER_AGENT[] = L"R1Delta-FastDL/1";
static constexpr int FASTDL_MAX_REDIRECTS = 5;
static constexpr size_t FASTDL_HTTP_CHUNK_BYTES = 64u * 1024u;
static constexpr int FASTDL_RESOLVE_TIMEOUT_MS = 10000;
static constexpr uint64 FASTDL_MAX_UNCOMPRESSED_HARD_CAP = 4096ull * 1024ull * 1024ull; // 4 GiB

class CWinHttpHandle
{
public:
	explicit CWinHttpHandle(const HINTERNET h) : m_h(h) {}
	~CWinHttpHandle()
	{
		if (m_h)
			WinHttpCloseHandle(m_h);
	}
	CWinHttpHandle(const CWinHttpHandle&) = delete;
	CWinHttpHandle& operator=(const CWinHttpHandle&) = delete;

	HINTERNET Get() const { return m_h; }
	explicit operator bool() const { return m_h != nullptr; }

private:
	HINTERNET m_h;
};

static std::wstring FastDL_Utf8ToWide(const std::string_view svText)
{
	if (svText.empty())
		return {};

	const int nLen = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
		svText.data(), static_cast<int>(svText.size()), nullptr, 0);
	if (nLen <= 0)
		return {};

	std::wstring svOut(static_cast<size_t>(nLen), L'\0');
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
		svText.data(), static_cast<int>(svText.size()), svOut.data(), nLen) != nLen)
	{
		return {};
	}
	return svOut;
}

static std::string FastDL_WideToUtf8(const std::wstring_view svText)
{
	if (svText.empty())
		return {};

	const int nLen = WideCharToMultiByte(CP_UTF8, 0,
		svText.data(), static_cast<int>(svText.size()), nullptr, 0, nullptr, nullptr);
	if (nLen <= 0)
		return {};

	std::string svOut(static_cast<size_t>(nLen), '\0');
	if (WideCharToMultiByte(CP_UTF8, 0,
		svText.data(), static_cast<int>(svText.size()), svOut.data(), nLen, nullptr, nullptr) != nLen)
	{
		return {};
	}
	return svOut;
}

struct ParsedHttpUrl_t
{
	bool m_bHttps = false;
	std::wstring m_svHost;
	std::wstring m_svPath;
	INTERNET_PORT m_nPort = 0;
};

//-----------------------------------------------------------------------------
// Purpose: a URL fetched (the manifest's or archive's, or a redirect target):
//          an absolute http(s) URL like a base URL, but it
//          may carry a query string. Download hosts such as GitHub release
//          assets and S3/R2/Azure pre-signed URLs redirect to signed URLs
//          ('...?sig=...'). The base URL check refuses '?', ';' and brackets
//          only because a base URL is framed into the connect-reject
//          directive; a redirect target never is.
//-----------------------------------------------------------------------------
static bool FastDL_IsValidRedirectUrl(const std::string_view svUrl, const bool bAllowHttp)
{
	const size_t nQuery = svUrl.find('?');
	const std::string_view svBase = nQuery == std::string_view::npos ? svUrl : svUrl.substr(0, nQuery);
	if (!FastDL_IsValidBaseUrl(svBase, bAllowHttp))
		return false;

	for (const char c : svUrl)
	{
		if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
			return false;
	}

	return svUrl.size() <= 4096;
}

static bool FastDL_CrackHttpUrl(const std::string_view svUrl, const bool bAllowHttp,
	ParsedHttpUrl_t& outUrl, std::string& svError)
{
	if (!FastDL_IsValidRedirectUrl(svUrl, bAllowHttp))
	{
		svError = "URL is invalid or uses a disallowed scheme";
		return false;
	}

	const std::wstring svWide = FastDL_Utf8ToWide(svUrl);
	if (svWide.empty())
	{
		svError = "URL is not valid UTF-8";
		return false;
	}

	URL_COMPONENTS comp{};
	comp.dwStructSize = sizeof(comp);
	comp.dwSchemeLength = static_cast<DWORD>(-1);
	comp.dwHostNameLength = static_cast<DWORD>(-1);
	comp.dwUserNameLength = static_cast<DWORD>(-1);
	comp.dwPasswordLength = static_cast<DWORD>(-1);
	comp.dwUrlPathLength = static_cast<DWORD>(-1);
	comp.dwExtraInfoLength = static_cast<DWORD>(-1);

	if (!WinHttpCrackUrl(svWide.c_str(), static_cast<DWORD>(svWide.size()), 0, &comp))
	{
		svError = "failed to parse HTTP URL";
		return false;
	}

	if (comp.dwUserNameLength != 0 || comp.dwPasswordLength != 0 || !comp.lpszHostName || comp.dwHostNameLength == 0)
	{
		svError = "HTTP URL contains credentials or empty host";
		return false;
	}

	if (comp.nScheme == INTERNET_SCHEME_HTTPS)
	{
		outUrl.m_bHttps = true;
		outUrl.m_nPort = comp.nPort ? comp.nPort : INTERNET_DEFAULT_HTTPS_PORT;
	}
	else if (comp.nScheme == INTERNET_SCHEME_HTTP && bAllowHttp)
	{
		outUrl.m_bHttps = false;
		outUrl.m_nPort = comp.nPort ? comp.nPort : INTERNET_DEFAULT_HTTP_PORT;
	}
	else
	{
		svError = "HTTP URL scheme not permitted";
		return false;
	}

	outUrl.m_svHost.assign(comp.lpszHostName, comp.dwHostNameLength);
	outUrl.m_svPath.clear();
	if (comp.lpszUrlPath && comp.dwUrlPathLength > 0)
		outUrl.m_svPath.assign(comp.lpszUrlPath, comp.dwUrlPathLength);
	if (comp.lpszExtraInfo && comp.dwExtraInfoLength > 0)
		outUrl.m_svPath.append(comp.lpszExtraInfo, comp.dwExtraInfoLength);
	if (outUrl.m_svPath.empty())
		outUrl.m_svPath = L"/";

	return true;
}

using HttpSinkFn_t = std::function<bool(const uint8* pData, size_t nLen, std::string& svError)>;

static bool FastDL_HttpGetStream(const std::string_view svInitialUrl, const uint64 nMaxBytes,
	const FastDlDownloadOptions_t& options, int& nStatusOut, uint64& nBytesOut,
	const HttpSinkFn_t& sink, std::string& svError)
{
	nStatusOut = 0;
	nBytesOut = 0;
	svError.clear();

	std::string svCurrentUrl(svInitialUrl);

	for (int nRedirect = 0; nRedirect <= FASTDL_MAX_REDIRECTS; ++nRedirect)
	{
		if (options.m_pCancel && options.m_pCancel->load(std::memory_order_relaxed))
		{
			svError = "download cancelled";
			return false;
		}

		ParsedHttpUrl_t parsed;
		if (!FastDL_CrackHttpUrl(svCurrentUrl, options.m_bAllowHttp, parsed, svError))
			return false;

		const CWinHttpHandle session(WinHttpOpen(FASTDL_USER_AGENT,
			WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
		if (!session)
		{
			svError = "WinHttpOpen failed (error " + std::to_string(GetLastError()) + ")";
			return false;
		}

		WinHttpSetTimeouts(session.Get(), FASTDL_RESOLVE_TIMEOUT_MS,
			options.m_nConnectTimeoutMs, options.m_nReadTimeoutMs, options.m_nReadTimeoutMs);

		const CWinHttpHandle conn(WinHttpConnect(session.Get(), parsed.m_svHost.c_str(), parsed.m_nPort, 0));
		if (!conn)
		{
			svError = "WinHttpConnect failed (error " + std::to_string(GetLastError()) + ")";
			return false;
		}

		const DWORD nOpenFlags = parsed.m_bHttps ? WINHTTP_FLAG_SECURE : 0;
		const CWinHttpHandle req(WinHttpOpenRequest(conn.Get(), L"GET", parsed.m_svPath.c_str(),
			nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, nOpenFlags));
		if (!req)
		{
			svError = "WinHttpOpenRequest failed (error " + std::to_string(GetLastError()) + ")";
			return false;
		}

		// Handle redirects manually so every hop is re-validated against scheme/URL policy.
		DWORD nDisable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
		WinHttpSetOption(req.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &nDisable, sizeof(nDisable));

		if (!WinHttpSendRequest(req.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
			|| !WinHttpReceiveResponse(req.Get(), nullptr))
		{
			svError = "HTTP request failed (WinHTTP error " + std::to_string(GetLastError()) + ")";
			return false;
		}

		DWORD nStatus = 0;
		DWORD nStatusSize = sizeof(nStatus);
		if (!WinHttpQueryHeaders(req.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX, &nStatus, &nStatusSize, WINHTTP_NO_HEADER_INDEX))
		{
			svError = "failed to read HTTP status code";
			return false;
		}

		nStatusOut = static_cast<int>(nStatus);

		if (nStatus == 301 || nStatus == 302 || nStatus == 303 || nStatus == 307 || nStatus == 308)
		{
			if (nRedirect == FASTDL_MAX_REDIRECTS)
			{
				svError = "too many HTTP redirects";
				return false;
			}

			DWORD nLocBytes = 0;
			WinHttpQueryHeaders(req.Get(), WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
				nullptr, &nLocBytes, WINHTTP_NO_HEADER_INDEX);
			if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || nLocBytes == 0 || nLocBytes > 4096)
			{
				svError = "HTTP redirect missing Location header";
				return false;
			}

			std::wstring svLocWide(nLocBytes / sizeof(wchar_t), L'\0');
			if (!WinHttpQueryHeaders(req.Get(), WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
				svLocWide.data(), &nLocBytes, WINHTTP_NO_HEADER_INDEX))
			{
				svError = "failed to read HTTP redirect Location";
				return false;
			}

			while (!svLocWide.empty() && svLocWide.back() == L'\0')
				svLocWide.pop_back();

			const std::string svNext = FastDL_WideToUtf8(svLocWide);
			if (!FastDL_IsValidRedirectUrl(svNext, options.m_bAllowHttp))
			{
				svError = "HTTP redirect target is disallowed";
				return false;
			}

			// Never allow an HTTPS URL to downgrade to plain HTTP via redirect.
			if (parsed.m_bHttps && _strnicmp(svNext.c_str(), "https://", 8) != 0)
			{
				svError = "refused HTTPS-to-HTTP redirect downgrade";
				return false;
			}

			svCurrentUrl = svNext;
			continue;
		}

		if (nStatus != HTTP_STATUS_OK)
		{
			svError = "HTTP status " + std::to_string(nStatus);
			return false;
		}

		// Check Content-Length upfront if provided.
		wchar_t wszLen[32] = {};
		DWORD nLenBufSize = sizeof(wszLen);
		if (WinHttpQueryHeaders(req.Get(), WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
			wszLen, &nLenBufSize, WINHTTP_NO_HEADER_INDEX))
		{
			const uint64 nDeclared = _wcstoui64(wszLen, nullptr, 10);
			if (nDeclared > nMaxBytes)
			{
				svError = "remote Content-Length (" + std::to_string(nDeclared) + " bytes) exceeds limit";
				return false;
			}
		}

		std::vector<uint8> vecBuf(FASTDL_HTTP_CHUNK_BYTES);
		for (;;)
		{
			if (options.m_pCancel && options.m_pCancel->load(std::memory_order_relaxed))
			{
				svError = "download cancelled";
				return false;
			}

			DWORD nRead = 0;
			if (!WinHttpReadData(req.Get(), vecBuf.data(), static_cast<DWORD>(vecBuf.size()), &nRead))
			{
				svError = "WinHttpReadData failed (error " + std::to_string(GetLastError()) + ")";
				return false;
			}

			if (nRead == 0)
				break;

			if (nBytesOut + nRead > nMaxBytes)
			{
				svError = "download exceeded maximum permitted byte limit";
				return false;
			}

			if (!sink(vecBuf.data(), nRead, svError))
				return false;

			nBytesOut += nRead;
		}

		return true;
	}

	svError = "HTTP request failed";
	return false;
}

bool FastDL_HttpGetText(const std::string_view svUrl, const size_t nMaxBytes,
	const FastDlDownloadOptions_t& options, int& nStatusOut,
	std::string& svBodyOut, std::string& svError)
{
	svBodyOut.clear();
	uint64 nBytes = 0;

	return FastDL_HttpGetStream(svUrl, nMaxBytes, options, nStatusOut, nBytes,
		[&svBodyOut](const uint8* const pData, const size_t nLen, std::string& /*svSinkErr*/) -> bool
		{
			svBodyOut.append(reinterpret_cast<const char*>(pData), nLen);
			return true;
		}, svError);
}

bool FastDL_HttpDownloadFile(const std::string_view svUrl, const std::filesystem::path& destPath,
	const uint64 nMaxBytes, const std::string_view svAddonIdForProgress, const uint64 nExpectedBytes,
	const FastDlDownloadOptions_t& options, FastDlSha256_t& sha256Out,
	uint64& nBytesWrittenOut, std::string& svError)
{
	nBytesWrittenOut = 0;
	svError.clear();

	std::error_code ec;
	if (destPath.has_parent_path())
		std::filesystem::create_directories(destPath.parent_path(), ec);

	CFastDlSha256Hasher hasher;
	if (!hasher.Init())
	{
		svError = "failed to initialize SHA-256 hasher";
		return false;
	}

	std::ofstream out(destPath, std::ios::binary | std::ios::trunc);
	if (!out)
	{
		svError = "failed to open staging file for download";
		return false;
	}

	uint64 nWritten = 0;
	int nStatus = 0;
	const bool bOk = FastDL_HttpGetStream(svUrl, nMaxBytes, options, nStatus, nBytesWrittenOut,
		[&](const uint8* const pData, const size_t nLen, std::string& svSinkErr) -> bool
		{
			if (!hasher.Update(pData, nLen))
			{
				svSinkErr = "SHA-256 update failed";
				return false;
			}

			out.write(reinterpret_cast<const char*>(pData), static_cast<std::streamsize>(nLen));
			if (!out)
			{
				svSinkErr = "failed writing downloaded chunk to disk";
				return false;
			}

			nWritten += nLen;
			if (options.m_ProgressCallback)
			{
				FastDlProgress_t prog;
				prog.m_svAddonId = std::string(svAddonIdForProgress);
				prog.m_svStage = "downloading";
				prog.m_nBytesDownloaded = nWritten;
				prog.m_nTotalBytes = nExpectedBytes;
				options.m_ProgressCallback(prog);
			}

			return true;
		}, svError);

	out.close();

	if (!bOk)
	{
		std::filesystem::remove(destPath, ec);
		return false;
	}

	if (!hasher.Finish(sha256Out))
	{
		std::filesystem::remove(destPath, ec);
		svError = "failed to finalize SHA-256 hash";
		return false;
	}

	return true;
}

static std::string FastDL_RandomPartSuffix()
{
	std::random_device rd;
	const uint64 nVal = (static_cast<uint64>(rd()) << 32) ^ static_cast<uint64>(rd());
	char szBuf[24];
	snprintf(szBuf, sizeof(szBuf), "%016llx", static_cast<unsigned long long>(nVal));
	return szBuf;
}

FastDlInstallResult_t FastDL_FetchAndInstallSignedAddon(const std::string_view svBaseUrl,
	const std::string_view svAddonId, const std::string_view svExpectedSha256Prefix,
	const std::filesystem::path& addonsDir,
	const std::vector<FastDlTrustedKey_t>& vecTrustedKeys,
	const FastDlDownloadOptions_t& options)
{
	FastDlInstallResult_t result;
	result.m_svAddonId = std::string(svAddonId);

	if (!FastDL_IsValidAddonId(svAddonId))
	{
		result.m_svError = "invalid addon_id '" + std::string(svAddonId) + "'";
		return result;
	}

	if (!FastDL_IsValidBaseUrl(svBaseUrl, options.m_bAllowHttp))
	{
		result.m_svError = "invalid FastDL base URL";
		return result;
	}

	const auto reportStage = [&](const char* const pszStage, const uint64 nDone, const uint64 nTotal)
	{
		if (options.m_ProgressCallback)
		{
			FastDlProgress_t prog;
			prog.m_svAddonId = result.m_svAddonId;
			prog.m_svStage = pszStage;
			prog.m_nBytesDownloaded = nDone;
			prog.m_nTotalBytes = nTotal;
			options.m_ProgressCallback(prog);
		}
	};

	reportStage("manifest", 0, 0);

	// Try '<baseUrl>/<addon_id>.json' first; if 404, try '<baseUrl>/addons/<addon_id>.json'.
	std::string svManifestUrl;
	if (!FastDL_ResolveUrl(svBaseUrl, std::string(svAddonId) + ".json", options.m_bAllowHttp, svManifestUrl, result.m_svError))
		return result;

	int nStatus = 0;
	std::string svManifestJson;
	if (!FastDL_HttpGetText(svManifestUrl, FASTDL_MAX_MANIFEST_BYTES, options, nStatus, svManifestJson, result.m_svError))
	{
		if (nStatus == 404)
		{
			std::string svAltUrl;
			std::string svAltError;
			if (FastDL_ResolveUrl(svBaseUrl, "addons/" + std::string(svAddonId) + ".json", options.m_bAllowHttp, svAltUrl, svAltError)
				&& FastDL_HttpGetText(svAltUrl, FASTDL_MAX_MANIFEST_BYTES, options, nStatus, svManifestJson, svAltError))
			{
				result.m_svError.clear();
			}
			else
			{
				return result;
			}
		}
		else
		{
			return result;
		}
	}

	FastDlManifest_t manifest;
	if (!FastDL_ParseManifestJson(svManifestJson, manifest, result.m_svError))
		return result;

	if (manifest.m_svAddonId != svAddonId)
	{
		result.m_svError = "manifest addon_id '" + manifest.m_svAddonId + "' does not match requested '" + std::string(svAddonId) + "'";
		return result;
	}

	if (!svExpectedSha256Prefix.empty())
	{
		std::string svLowerPin(svExpectedSha256Prefix);
		for (char& c : svLowerPin)
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

		if (manifest.m_svSha256.size() < svLowerPin.size()
			|| manifest.m_svSha256.compare(0, svLowerPin.size(), svLowerPin) != 0)
		{
			result.m_svError = "manifest sha256 does not match server's pinned hash prefix";
			return result;
		}
	}

	// Verify cryptographic signature BEFORE downloading or touching the archive.
	if (!FastDL_VerifyManifestSignature(manifest, vecTrustedKeys, result.m_svError))
		return result;

	// What the dialog can show before the archive arrives: the size, and the
	// title of a manifest that has one.
	if (options.m_ProgressCallback)
	{
		FastDlProgress_t prog;
		prog.m_svAddonId = result.m_svAddonId;
		prog.m_svStage = "manifest";
		prog.m_nTotalBytes = manifest.m_nSizeBytes;
		prog.m_svTitle = manifest.m_svTitle;
		options.m_ProgressCallback(prog);
	}

	if (manifest.m_nSizeBytes > options.m_nMaxArchiveBytes)
	{
		result.m_svError = "addon archive size (" + std::to_string(manifest.m_nSizeBytes)
			+ " bytes) exceeds delta_fastdl_max_mb limit";
		return result;
	}

	// Already installed with this exact verified SHA-256?
	if (FastDL_IsAddonInstalledWithHash(addonsDir, manifest.m_svAddonId, manifest.m_svSha256))
	{
		FastDlReceipt_t existing;
		FastDL_ReadReceipt(addonsDir, manifest.m_svAddonId, existing);
		result.m_bSuccess = true;
		result.m_bAlreadyUpToDate = true;
		result.m_svInstalledName = existing.m_svInstalledName;
		result.m_svVersion = manifest.m_svVersion;
		result.m_svSha256 = manifest.m_svSha256;
		reportStage("done", manifest.m_nSizeBytes, manifest.m_nSizeBytes);
		return result;
	}

	std::string svArchiveUrl;
	if (!FastDL_ResolveUrl(svBaseUrl, manifest.m_svDownloadUrl, options.m_bAllowHttp, svArchiveUrl, result.m_svError))
		return result;

	const std::filesystem::path stagingFile = addonsDir / FASTDL_STATE_DIR_NAME / "staging"
		/ (manifest.m_svAddonId + "." + FastDL_RandomPartSuffix() + ".part");

	FastDlSha256_t actualSha{};
	uint64 nDownloaded = 0;
	if (!FastDL_HttpDownloadFile(svArchiveUrl, stagingFile, manifest.m_nSizeBytes,
		manifest.m_svAddonId, manifest.m_nSizeBytes, options, actualSha, nDownloaded, result.m_svError))
	{
		return result;
	}

	reportStage("verifying", nDownloaded, manifest.m_nSizeBytes);

	std::error_code ec;
	if (nDownloaded != manifest.m_nSizeBytes)
	{
		std::filesystem::remove(stagingFile, ec);
		result.m_svError = "downloaded size (" + std::to_string(nDownloaded)
			+ ") does not match signed manifest (" + std::to_string(manifest.m_nSizeBytes) + ")";
		return result;
	}

	const std::string svActualHex = FastDL_HexEncode(actualSha.data(), actualSha.size());
	if (svActualHex != manifest.m_svSha256)
	{
		std::filesystem::remove(stagingFile, ec);
		result.m_svError = "SHA-256 mismatch: archive does not match signed manifest";
		return result;
	}

	reportStage("extracting", nDownloaded, manifest.m_nSizeBytes);

	const uint64 nMaxUncompressed = (std::min<uint64>)(
		options.m_nMaxArchiveBytes <= FASTDL_MAX_UNCOMPRESSED_HARD_CAP / 2
			? options.m_nMaxArchiveBytes * 2
			: FASTDL_MAX_UNCOMPRESSED_HARD_CAP,
		FASTDL_MAX_UNCOMPRESSED_HARD_CAP);

	if (!FastDL_InstallVerifiedArchive(stagingFile, manifest, addonsDir, nMaxUncompressed,
		result.m_svInstalledName, result.m_svError))
	{
		std::filesystem::remove(stagingFile, ec);
		return result;
	}

	// For 'vpk', FastDL_InstallVerifiedArchive moved stagingFile directly; for 'zip', remove the temp archive.
	std::filesystem::remove(stagingFile, ec);

	result.m_bSuccess = true;
	result.m_svVersion = manifest.m_svVersion;
	result.m_svSha256 = manifest.m_svSha256;
	reportStage("done", nDownloaded, manifest.m_nSizeBytes);
	return result;
}
