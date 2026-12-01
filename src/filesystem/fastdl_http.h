//=============================================================================//
//
// Purpose: Streaming WinHTTP client and end-to-end signed-addon download,
//          verification, and atomic installation pipeline. Engine-free
//          (unit- and integration-tested against a local HTTP server).
//
//=============================================================================//
#ifndef FASTDL_HTTP_H
#define FASTDL_HTTP_H

#include "tier0/platform.h"

#include "filesystem/fastdl_crypto.h"
#include "filesystem/fastdl_manifest.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

struct FastDlProgress_t
{
	std::string m_svAddonId;
	std::string m_svStage; // "manifest", "downloading", "verifying", "extracting", "done"
	uint64 m_nBytesDownloaded = 0;
	uint64 m_nTotalBytes = 0;
	// The manifest's display title; empty until the manifest is read, and in
	// the byte counts of the download.
	std::string m_svTitle;
};

using FastDlProgressCallback_t = std::function<void(const FastDlProgress_t&)>;

struct FastDlDownloadOptions_t
{
	bool m_bAllowHttp = true;
	uint64 m_nMaxArchiveBytes = 2048ull * 1024ull * 1024ull; // 2048 MiB default
	int m_nConnectTimeoutMs = 10000;
	int m_nReadTimeoutMs = 30000;
	const std::atomic<bool>* m_pCancel = nullptr;
	FastDlProgressCallback_t m_ProgressCallback;
};

struct FastDlInstallResult_t
{
	bool m_bSuccess = false;
	bool m_bAlreadyUpToDate = false;
	std::string m_svAddonId;
	std::string m_svInstalledName;
	std::string m_svVersion;
	std::string m_svSha256;
	std::string m_svError;
};

// Fetches a small text resource (e.g. manifest JSON) with strict size cap.
// Returns HTTP status in 'nStatusOut' (0 on network/transport error).
bool FastDL_HttpGetText(std::string_view svUrl, size_t nMaxBytes,
	const FastDlDownloadOptions_t& options, int& nStatusOut,
	std::string& svBodyOut, std::string& svError);

// Streams a file directly to 'destPath' while computing SHA-256 on the fly
// and enforcing 'nMaxBytes'.
bool FastDL_HttpDownloadFile(std::string_view svUrl, const std::filesystem::path& destPath,
	uint64 nMaxBytes, std::string_view svAddonIdForProgress, uint64 nExpectedBytes,
	const FastDlDownloadOptions_t& options, FastDlSha256_t& sha256Out,
	uint64& nBytesWrittenOut, std::string& svError);

// End-to-end signed-addon fetch + ECDSA P-256 verify + streaming download +
// SHA-256 verify + safe extraction + atomic install + receipt write.
FastDlInstallResult_t FastDL_FetchAndInstallSignedAddon(std::string_view svBaseUrl,
	std::string_view svAddonId, std::string_view svExpectedSha256Prefix,
	const std::filesystem::path& addonsDir,
	const std::vector<FastDlTrustedKey_t>& vecTrustedKeys,
	const FastDlDownloadOptions_t& options);

#endif // FASTDL_HTTP_H
