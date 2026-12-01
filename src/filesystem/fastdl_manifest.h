//=============================================================================//
//
// Purpose: Signed-addon FastDL manifest parsing, canonical signing payload,
//          ECDSA signature verification, install receipts, and connect-reject
//          wire protocol helpers. Engine-free (unit-tested).
//
//=============================================================================//
#ifndef FASTDL_MANIFEST_H
#define FASTDL_MANIFEST_H

#include "tier0/platform.h"

#include "filesystem/fastdl_crypto.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

constexpr int FASTDL_MANIFEST_SCHEMA_VERSION = 1;
constexpr size_t FASTDL_MAX_ADDON_ID_LEN = 64;
constexpr size_t FASTDL_MAX_VERSION_LEN = 64;
constexpr size_t FASTDL_MAX_URL_LEN = 512;
constexpr size_t FASTDL_MAX_MANIFEST_BYTES = 64u * 1024u;
constexpr size_t FASTDL_SHA256_PIN_HEX_LEN = 16;
constexpr size_t FASTDL_USERINFO_MAX_LEN = 250;
constexpr char FASTDL_STATE_DIR_NAME[] = ".fastdl";
constexpr char FASTDL_REJECT_MARKER_PREFIX[] = "[R1D_FASTDL:";
// Longest manifest 'title' kept, in bytes.
constexpr size_t FASTDL_MAX_TITLE_LEN = 64;

struct FastDlManifest_t
{
	int m_nSchemaVersion = 0;
	std::string m_svAddonId;
	std::string m_svVersion;
	std::string m_svFormat;       // "zip" or "vpk"
	uint64 m_nSizeBytes = 0;
	std::string m_svSha256;       // 64 lowercase hex chars
	std::string m_svDownloadUrl;  // relative path under sv_downloadurl or full http(s) URL
	std::string m_svKeyId;
	std::string m_svSignature;    // 128 hex chars (raw P-256 r || s)
	// Optional "title": the name the download dialog shows instead of the ID.
	// Not part of the signed payload, so older manifests (without it) and
	// their signatures stay valid; display only, sanitized, may be empty.
	std::string m_svTitle;
};

struct FastDlReceipt_t
{
	std::string m_svAddonId;
	std::string m_svVersion;
	std::string m_svFormat;
	std::string m_svSha256;
	std::string m_svKeyId;
	std::string m_svInstalledName; // directory name (<id>) or archive filename (<id>.vpk)
};

struct FastDlRequiredAddon_t
{
	std::string m_svAddonId;
	std::string m_svSha256Prefix; // optional 16-char lowercase hex prefix pin
};

struct FastDlRejectDirective_t
{
	std::string m_svBaseUrl;
	std::vector<FastDlRequiredAddon_t> m_vecAddons;
};

// Strict field validators.
bool FastDL_IsValidAddonId(std::string_view svAddonId);
bool FastDL_IsValidVersion(std::string_view svVersion);
bool FastDL_IsValidFormat(std::string_view svFormat);
bool FastDL_IsValidSha256Hex(std::string_view svHex);
bool FastDL_IsValidBaseUrl(std::string_view svBaseUrl, bool bAllowHttp);
bool FastDL_IsValidDownloadUrl(std::string_view svUrl);

// Resolves a relative path (or validates an absolute http(s) URL) against svBaseUrl.
bool FastDL_ResolveUrl(std::string_view svBaseUrl, std::string_view svRelativeOrAbsolute,
	bool bAllowHttp, std::string& svOutUrl, std::string& svError);

// Deterministic canonical payload covered by the ECDSA P-256 signature.
std::string FastDL_CanonicalManifestPayload(const FastDlManifest_t& manifest);

// A manifest 'title' as the dialog may show it: no control characters, no
// leading '#' (a localization token), at most FASTDL_MAX_TITLE_LEN bytes cut
// on a UTF-8 character boundary, trimmed.
std::string FastDL_SanitizeTitle(std::string_view svTitle);

// Parses and validates all fields of a manifest JSON document (does not verify signature yet).
bool FastDL_ParseManifestJson(std::string_view svJson, FastDlManifest_t& outManifest, std::string& svError);

// Verifies the manifest's detached ECDSA P-256 signature against 'vecTrustedKeys'.
// Strictly refuses unsigned manifests, unknown key_ids, or invalid signatures.
bool FastDL_VerifyManifestSignature(const FastDlManifest_t& manifest,
	const std::vector<FastDlTrustedKey_t>& vecTrustedKeys, std::string& svError);

// Install receipt persistence under '<addonsDir>/.fastdl/<addon_id>.installed.json'.
bool FastDL_WriteReceipt(const std::filesystem::path& addonsDir, const FastDlReceipt_t& receipt, std::string& svError);
bool FastDL_ReadReceipt(const std::filesystem::path& addonsDir, std::string_view svAddonId, FastDlReceipt_t& outReceipt);
std::vector<FastDlReceipt_t> FastDL_ScanReceipts(const std::filesystem::path& addonsDir);

// True when the addon has a matching receipt AND its directory/vpk exists on disk.
bool FastDL_IsAddonInstalledWithHash(const std::filesystem::path& addonsDir,
	std::string_view svAddonId, std::string_view svExpectedSha256Prefix);

// Wire protocol helpers (userinfo token + S2C_CONNREJECT directive).
bool FastDL_ParseRequiredAddonsSpec(std::string_view svSpec, std::vector<FastDlRequiredAddon_t>& vecOut);
std::string FastDL_FormatInstalledToken(const std::vector<FastDlReceipt_t>& vecReceipts);
bool FastDL_ClientHasRequiredAddon(std::string_view svInstalledToken, const FastDlRequiredAddon_t& req);
std::string FastDL_FormatRejectReason(std::string_view svDownloadUrl,
	const std::vector<FastDlRequiredAddon_t>& vecMissing, size_t nMaxLen);
bool FastDL_ParseRejectReason(std::string_view svRejectReason, bool bAllowHttp, FastDlRejectDirective_t& outDirective);

#endif // FASTDL_MANIFEST_H
