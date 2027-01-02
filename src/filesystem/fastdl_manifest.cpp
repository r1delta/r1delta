//=============================================================================//
//
// Purpose: Signed-addon FastDL manifest parsing, signature verification,
//          install receipts, and wire protocol helpers.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/fastdl_manifest.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>

static constexpr char FASTDL_CANONICAL_HEADER[] = "R1DELTA-ADDON-MANIFEST-V1\n";
static constexpr size_t FASTDL_MAX_REQUIRED_ADDONS = 16;

static std::string FastDL_ToLowerAscii(std::string_view svIn)
{
	std::string svOut(svIn);
	for (char& c : svOut)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return svOut;
}

static bool FastDL_IsReservedWindowsName(const std::string_view svName)
{
	const std::string svLower = FastDL_ToLowerAscii(svName);
	if (svLower == "con" || svLower == "prn" || svLower == "aux" || svLower == "nul")
		return true;

	if (svLower.size() == 4
		&& (svLower.compare(0, 3, "com") == 0 || svLower.compare(0, 3, "lpt") == 0)
		&& svLower[3] >= '1' && svLower[3] <= '9')
	{
		return true;
	}

	return false;
}

bool FastDL_IsValidAddonId(const std::string_view svAddonId)
{
	if (svAddonId.empty() || svAddonId.size() > FASTDL_MAX_ADDON_ID_LEN)
		return false;

	for (const char c : svAddonId)
	{
		const bool bOk = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
			|| (c >= '0' && c <= '9') || c == '_' || c == '-';
		if (!bOk)
			return false;
	}

	return !FastDL_IsReservedWindowsName(svAddonId);
}

bool FastDL_IsValidVersion(const std::string_view svVersion)
{
	if (svVersion.empty() || svVersion.size() > FASTDL_MAX_VERSION_LEN)
		return false;

	for (const char c : svVersion)
	{
		const bool bOk = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
			|| (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+';
		if (!bOk)
			return false;
	}

	return true;
}

bool FastDL_IsValidFormat(const std::string_view svFormat)
{
	return svFormat == "zip" || svFormat == "vpk";
}

bool FastDL_IsValidSha256Hex(const std::string_view svHex)
{
	if (svHex.size() != FASTDL_SHA256_BYTES * 2)
		return false;

	for (const char c : svHex)
	{
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return false;
	}

	return true;
}

static bool FastDL_HasControlOrSpace(const std::string_view svText)
{
	for (const char c : svText)
	{
		const unsigned char uc = static_cast<unsigned char>(c);
		if (uc <= 0x20 || uc >= 0x7F)
			return true;
	}
	return false;
}

bool FastDL_IsValidBaseUrl(const std::string_view svBaseUrl, const bool bAllowHttp)
{
	if (svBaseUrl.empty() || svBaseUrl.size() > FASTDL_MAX_URL_LEN || FastDL_HasControlOrSpace(svBaseUrl))
		return false;

	size_t nSchemeLen = 0;
	if (svBaseUrl.size() > 8 && _strnicmp(svBaseUrl.data(), "https://", 8) == 0)
		nSchemeLen = 8;
	else if (bAllowHttp && svBaseUrl.size() > 7 && _strnicmp(svBaseUrl.data(), "http://", 7) == 0)
		nSchemeLen = 7;
	else
		return false;

	const std::string_view svRest = svBaseUrl.substr(nSchemeLen);
	const size_t nSlash = svRest.find_first_of("/?#");
	const std::string_view svAuthority = nSlash == std::string_view::npos ? svRest : svRest.substr(0, nSlash);

	if (svAuthority.empty() || svAuthority.find('@') != std::string_view::npos)
		return false;

	// Reject query/fragment/brackets that would break our directive framing.
	if (svBaseUrl.find_first_of("?;[]") != std::string_view::npos)
		return false;

	return true;
}

bool FastDL_IsValidDownloadUrl(const std::string_view svUrl)
{
	if (svUrl.empty() || svUrl.size() > FASTDL_MAX_URL_LEN || FastDL_HasControlOrSpace(svUrl))
		return false;

	if (svUrl.find("://") != std::string_view::npos)
	{
		// Absolute URL: allow https:// or http:// (caller enforces bAllowHttp).
		return FastDL_IsValidBaseUrl(svUrl, true);
	}

	// Relative path under sv_downloadurl: no leading '/', no '\', no ':', no '..'.
	if (svUrl.front() == '/' || svUrl.find('\\') != std::string_view::npos || svUrl.find(':') != std::string_view::npos)
		return false;

	size_t nPos = 0;
	while (nPos < svUrl.size())
	{
		size_t nNext = svUrl.find('/', nPos);
		if (nNext == std::string_view::npos)
			nNext = svUrl.size();

		const std::string_view svSeg = svUrl.substr(nPos, nNext - nPos);
		if (svSeg.empty() || svSeg == "." || svSeg == "..")
			return false;

		nPos = nNext + 1;
	}

	return true;
}

bool FastDL_ResolveUrl(const std::string_view svBaseUrl, const std::string_view svRelativeOrAbsolute,
	const bool bAllowHttp, std::string& svOutUrl, std::string& svError)
{
	svOutUrl.clear();

	if (!FastDL_IsValidDownloadUrl(svRelativeOrAbsolute))
	{
		svError = "invalid download_url in manifest";
		return false;
	}

	if (svRelativeOrAbsolute.find("://") != std::string_view::npos)
	{
		if (!FastDL_IsValidBaseUrl(svRelativeOrAbsolute, bAllowHttp))
		{
			svError = "manifest download_url scheme is not permitted";
			return false;
		}
		svOutUrl = std::string(svRelativeOrAbsolute);
		return true;
	}

	if (!FastDL_IsValidBaseUrl(svBaseUrl, bAllowHttp))
	{
		svError = "invalid FastDL base URL";
		return false;
	}

	svOutUrl = std::string(svBaseUrl);
	if (svOutUrl.back() != '/')
		svOutUrl.push_back('/');
	svOutUrl.append(svRelativeOrAbsolute);
	return true;
}

std::string FastDL_CanonicalManifestPayload(const FastDlManifest_t& manifest)
{
	std::string svPayload;
	svPayload.reserve(512);
	svPayload += FASTDL_CANONICAL_HEADER;
	svPayload += "addon_id=" + manifest.m_svAddonId + "\n";
	svPayload += "version=" + manifest.m_svVersion + "\n";
	svPayload += "format=" + manifest.m_svFormat + "\n";
	svPayload += "size_bytes=" + std::to_string(manifest.m_nSizeBytes) + "\n";
	svPayload += "sha256=" + manifest.m_svSha256 + "\n";
	svPayload += "download_url=" + manifest.m_svDownloadUrl + "\n";
	return svPayload;
}

std::string FastDL_SanitizeTitle(const std::string_view svTitle)
{
	std::string svOut;
	svOut.reserve((std::min)(svTitle.size(), FASTDL_MAX_TITLE_LEN));

	for (const char c : svTitle)
	{
		const unsigned char uc = static_cast<unsigned char>(c);

		// Control characters (line breaks included) would break the dialog's layout.
		svOut.push_back(uc < 0x20 || uc == 0x7F ? ' ' : c);
	}

	// A leading '#' makes the game's labels look the text up as a localization token.
	const size_t nStart = svOut.find_first_not_of(" #");
	svOut.erase(0, nStart == std::string::npos ? svOut.size() : nStart);

	if (svOut.size() > FASTDL_MAX_TITLE_LEN)
	{
		size_t nLen = FASTDL_MAX_TITLE_LEN;

		// Cut before a UTF-8 continuation byte, never inside a character.
		while (nLen > 0 && (static_cast<unsigned char>(svOut[nLen]) & 0xC0) == 0x80)
			--nLen;

		svOut.resize(nLen);
	}

	while (!svOut.empty() && svOut.back() == ' ')
		svOut.pop_back();

	return svOut;
}

bool FastDL_ParseManifestJson(const std::string_view svJson, FastDlManifest_t& outManifest, std::string& svError)
{
	outManifest = FastDlManifest_t{};
	svError.clear();

	if (svJson.empty() || svJson.size() > FASTDL_MAX_MANIFEST_BYTES)
	{
		svError = "manifest is empty or exceeds size limit";
		return false;
	}

	const nlohmann::json doc = nlohmann::json::parse(svJson.begin(), svJson.end(), nullptr, false);
	if (doc.is_discarded() || !doc.is_object())
	{
		svError = "manifest is not valid JSON object";
		return false;
	}

	const auto readString = [&](const char* const pszField, std::string& svDst) -> bool
	{
		const auto it = doc.find(pszField);
		if (it == doc.end() || !it->is_string())
		{
			svError = std::string("manifest missing string field '") + pszField + "'";
			return false;
		}
		svDst = it->get<std::string>();
		return true;
	};

	const auto schemaIt = doc.find("schema_version");
	if (schemaIt == doc.end() || !schemaIt->is_number_integer())
	{
		svError = "manifest missing integer 'schema_version'";
		return false;
	}
	outManifest.m_nSchemaVersion = schemaIt->get<int>();
	if (outManifest.m_nSchemaVersion != FASTDL_MANIFEST_SCHEMA_VERSION)
	{
		svError = "unsupported manifest schema_version";
		return false;
	}

	const auto sizeIt = doc.find("size_bytes");
	if (sizeIt == doc.end() || !sizeIt->is_number_unsigned() || sizeIt->get<uint64>() == 0)
	{
		svError = "manifest missing positive 'size_bytes'";
		return false;
	}
	outManifest.m_nSizeBytes = sizeIt->get<uint64>();

	if (!readString("addon_id", outManifest.m_svAddonId)
		|| !readString("version", outManifest.m_svVersion)
		|| !readString("format", outManifest.m_svFormat)
		|| !readString("sha256", outManifest.m_svSha256)
		|| !readString("download_url", outManifest.m_svDownloadUrl)
		|| !readString("key_id", outManifest.m_svKeyId)
		|| !readString("signature", outManifest.m_svSignature))
	{
		return false;
	}

	outManifest.m_svSha256 = FastDL_ToLowerAscii(outManifest.m_svSha256);

	if (!FastDL_IsValidAddonId(outManifest.m_svAddonId))
	{
		svError = "manifest has unsafe addon_id";
		return false;
	}
	if (!FastDL_IsValidVersion(outManifest.m_svVersion))
	{
		svError = "manifest has invalid version";
		return false;
	}
	if (!FastDL_IsValidFormat(outManifest.m_svFormat))
	{
		svError = "manifest format must be 'zip' or 'vpk'";
		return false;
	}
	if (!FastDL_IsValidSha256Hex(outManifest.m_svSha256))
	{
		svError = "manifest sha256 must be 64 lowercase hex characters";
		return false;
	}
	if (!FastDL_IsValidDownloadUrl(outManifest.m_svDownloadUrl))
	{
		svError = "manifest download_url is invalid";
		return false;
	}
	if (outManifest.m_svKeyId.empty() || outManifest.m_svKeyId.size() > FASTDL_MAX_ADDON_ID_LEN)
	{
		svError = "manifest key_id is invalid";
		return false;
	}
	if (outManifest.m_svSignature.empty())
	{
		svError = "unsigned addon refused: manifest signature is empty";
		return false;
	}

	// Optional and unsigned: a missing or unusable title leaves the ID shown.
	const auto titleIt = doc.find("title");
	if (titleIt != doc.end() && titleIt->is_string())
		outManifest.m_svTitle = FastDL_SanitizeTitle(titleIt->get<std::string>());

	return true;
}

bool FastDL_VerifyManifestSignature(const FastDlManifest_t& manifest,
	const std::vector<FastDlTrustedKey_t>& vecTrustedKeys, std::string& svError)
{
	svError.clear();

	if (manifest.m_svSignature.empty())
	{
		svError = "unsigned addon refused: missing signature";
		return false;
	}

	FastDlP256Signature_t sig{};
	if (!FastDL_HexDecode(manifest.m_svSignature, sig.data(), sig.size()))
	{
		svError = "malformed ECDSA P-256 signature (expected 128 hex characters)";
		return false;
	}

	if (vecTrustedKeys.empty())
	{
		svError = "no trusted signing keys configured";
		return false;
	}

	const std::string svCanonical = FastDL_CanonicalManifestPayload(manifest);
	bool bMatchedKeyId = false;

	for (const FastDlTrustedKey_t& key : vecTrustedKeys)
	{
		if (key.m_svKeyId != manifest.m_svKeyId)
			continue;

		bMatchedKeyId = true;
		if (FastDL_VerifyP256Bytes(key.m_PubKey, svCanonical.data(), svCanonical.size(), sig))
			return true;
	}

	if (!bMatchedKeyId)
		svError = "untrusted signing key_id '" + manifest.m_svKeyId + "'";
	else
		svError = "ECDSA P-256 signature verification failed for key_id '" + manifest.m_svKeyId + "'";

	return false;
}

//-----------------------------------------------------------------------------
// Install receipts under '<addonsDir>/.fastdl/<addon_id>.installed.json'
//-----------------------------------------------------------------------------
static std::filesystem::path FastDL_ReceiptPath(const std::filesystem::path& addonsDir, const std::string_view svAddonId)
{
	return addonsDir / FASTDL_STATE_DIR_NAME / (std::string(svAddonId) + ".installed.json");
}

bool FastDL_WriteReceipt(const std::filesystem::path& addonsDir, const FastDlReceipt_t& receipt, std::string& svError)
{
	if (!FastDL_IsValidAddonId(receipt.m_svAddonId))
	{
		svError = "cannot write receipt for invalid addon_id";
		return false;
	}

	std::error_code ec;
	const std::filesystem::path stateDir = addonsDir / FASTDL_STATE_DIR_NAME;
	std::filesystem::create_directories(stateDir, ec);
	if (ec)
	{
		svError = "failed to create FastDL state directory: " + ec.message();
		return false;
	}

	const nlohmann::json doc =
	{
		{ "addon_id", receipt.m_svAddonId },
		{ "version", receipt.m_svVersion },
		{ "format", receipt.m_svFormat },
		{ "sha256", receipt.m_svSha256 },
		{ "key_id", receipt.m_svKeyId },
		{ "installed_name", receipt.m_svInstalledName },
	};

	const std::filesystem::path target = FastDL_ReceiptPath(addonsDir, receipt.m_svAddonId);
	const std::filesystem::path tmp = target.wstring() + L".tmp";

	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		if (!out)
		{
			svError = "failed to open FastDL receipt temp file";
			return false;
		}
		const std::string svDump = doc.dump(2);
		out.write(svDump.data(), static_cast<std::streamsize>(svDump.size()));
		if (!out)
		{
			svError = "failed to write FastDL receipt";
			return false;
		}
	}

	if (!MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		std::filesystem::remove(tmp, ec);
		svError = "failed to commit FastDL receipt";
		return false;
	}

	return true;
}

bool FastDL_ReadReceipt(const std::filesystem::path& addonsDir, const std::string_view svAddonId, FastDlReceipt_t& outReceipt)
{
	outReceipt = FastDlReceipt_t{};
	if (!FastDL_IsValidAddonId(svAddonId))
		return false;

	std::ifstream in(FastDL_ReceiptPath(addonsDir, svAddonId), std::ios::binary);
	if (!in)
		return false;

	const std::string svText((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const nlohmann::json doc = nlohmann::json::parse(svText, nullptr, false);
	if (doc.is_discarded() || !doc.is_object())
		return false;

	if (!doc.contains("addon_id") || !doc["addon_id"].is_string()
		|| !doc.contains("version") || !doc["version"].is_string()
		|| !doc.contains("format") || !doc["format"].is_string()
		|| !doc.contains("sha256") || !doc["sha256"].is_string()
		|| !doc.contains("key_id") || !doc["key_id"].is_string()
		|| !doc.contains("installed_name") || !doc["installed_name"].is_string())
	{
		return false;
	}

	outReceipt.m_svAddonId = doc["addon_id"].get<std::string>();
	outReceipt.m_svVersion = doc["version"].get<std::string>();
	outReceipt.m_svFormat = doc["format"].get<std::string>();
	outReceipt.m_svSha256 = FastDL_ToLowerAscii(doc["sha256"].get<std::string>());
	outReceipt.m_svKeyId = doc["key_id"].get<std::string>();
	outReceipt.m_svInstalledName = doc["installed_name"].get<std::string>();

	return outReceipt.m_svAddonId == svAddonId && FastDL_IsValidSha256Hex(outReceipt.m_svSha256);
}

static bool FastDL_IsReceiptPayloadActive(const std::filesystem::path& addonsDir, const FastDlReceipt_t& receipt)
{
	std::error_code ec;
	const std::filesystem::path installedPath = addonsDir / receipt.m_svInstalledName;
	if (receipt.m_svFormat == "vpk")
		return std::filesystem::is_regular_file(installedPath, ec);

	if (!std::filesystem::is_directory(installedPath, ec))
		return false;

	// An existing '<id>.vpk' shadows '<id>/' in AddonManager_ScanInstalled;
	// treat a shadowed directory receipt as not cleanly installed so it reinstalls.
	std::error_code shadowEc;
	const std::filesystem::path shadowVpk = addonsDir / (receipt.m_svAddonId + ".vpk");
	if (std::filesystem::is_regular_file(shadowVpk, shadowEc))
		return false;

	return true;
}

std::vector<FastDlReceipt_t> FastDL_ScanReceipts(const std::filesystem::path& addonsDir)
{
	std::vector<FastDlReceipt_t> vecReceipts;
	const std::filesystem::path stateDir = addonsDir / FASTDL_STATE_DIR_NAME;

	std::error_code ec;
	std::filesystem::directory_iterator it(stateDir, ec);
	constexpr std::string_view svSuffix = ".installed.json";

	for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec))
	{
		std::error_code fileEc;
		if (!it->is_regular_file(fileEc))
			continue;

		const std::string svFileName = it->path().filename().string();
		if (svFileName.size() <= svSuffix.size()
			|| svFileName.compare(svFileName.size() - svSuffix.size(), svSuffix.size(), svSuffix) != 0)
		{
			continue;
		}

		const std::string svAddonId = svFileName.substr(0, svFileName.size() - svSuffix.size());
		FastDlReceipt_t receipt;
		if (!FastDL_ReadReceipt(addonsDir, svAddonId, receipt))
			continue;

		// Only report receipts whose installed payload is active and unshadowed.
		if (FastDL_IsReceiptPayloadActive(addonsDir, receipt))
			vecReceipts.push_back(std::move(receipt));
	}

	std::sort(vecReceipts.begin(), vecReceipts.end(),
		[](const FastDlReceipt_t& a, const FastDlReceipt_t& b) { return a.m_svAddonId < b.m_svAddonId; });

	return vecReceipts;
}

bool FastDL_IsAddonInstalledWithHash(const std::filesystem::path& addonsDir,
	const std::string_view svAddonId, const std::string_view svExpectedSha256Prefix)
{
	FastDlReceipt_t receipt;
	if (!FastDL_ReadReceipt(addonsDir, svAddonId, receipt))
		return false;

	if (!FastDL_IsReceiptPayloadActive(addonsDir, receipt))
		return false;

	if (svExpectedSha256Prefix.empty())
		return true;

	const std::string svLower = FastDL_ToLowerAscii(svExpectedSha256Prefix);
	return receipt.m_svSha256.size() >= svLower.size()
		&& receipt.m_svSha256.compare(0, svLower.size(), svLower) == 0;
}

//-----------------------------------------------------------------------------
// Wire protocol helpers
//-----------------------------------------------------------------------------
static bool FastDL_IsHexPrefix(const std::string_view svHex)
{
	if (svHex.empty() || svHex.size() > FASTDL_SHA256_BYTES * 2)
		return false;

	for (const char c : svHex)
	{
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
			return false;
	}
	return true;
}

bool FastDL_ParseRequiredAddonsSpec(const std::string_view svSpec, std::vector<FastDlRequiredAddon_t>& vecOut)
{
	vecOut.clear();
	size_t nPos = 0;

	while (nPos < svSpec.size())
	{
		while (nPos < svSpec.size() && (svSpec[nPos] == ',' || svSpec[nPos] == ';' || isspace(static_cast<unsigned char>(svSpec[nPos]))))
			++nPos;

		if (nPos >= svSpec.size())
			break;

		size_t nEnd = nPos;
		while (nEnd < svSpec.size() && svSpec[nEnd] != ',' && svSpec[nEnd] != ';' && !isspace(static_cast<unsigned char>(svSpec[nEnd])))
			++nEnd;

		const std::string_view svItem = svSpec.substr(nPos, nEnd - nPos);
		nPos = nEnd;

		std::string_view svId = svItem;
		std::string_view svPin;
		const size_t nColon = svItem.find(':');
		if (nColon != std::string_view::npos)
		{
			svId = svItem.substr(0, nColon);
			svPin = svItem.substr(nColon + 1);
			if (!FastDL_IsHexPrefix(svPin))
				return false;
		}

		if (!FastDL_IsValidAddonId(svId))
			return false;

		if (vecOut.size() >= FASTDL_MAX_REQUIRED_ADDONS)
			return false;

		const bool bDup = std::any_of(vecOut.begin(), vecOut.end(),
			[svId](const FastDlRequiredAddon_t& existing) { return existing.m_svAddonId == svId; });
		if (!bDup)
			vecOut.push_back({ std::string(svId), FastDL_ToLowerAscii(svPin) });
	}

	return true;
}

std::string FastDL_FormatInstalledToken(const std::vector<FastDlReceipt_t>& vecReceipts)
{
	std::string svToken;

	for (const FastDlReceipt_t& r : vecReceipts)
	{
		if (!FastDL_IsValidAddonId(r.m_svAddonId) || r.m_svSha256.size() < FASTDL_SHA256_PIN_HEX_LEN)
			continue;

		const std::string svEntry = r.m_svAddonId + "=" + r.m_svSha256.substr(0, FASTDL_SHA256_PIN_HEX_LEN);
		const size_t nNeeded = svToken.empty() ? svEntry.size() : svToken.size() + 1 + svEntry.size();
		if (nNeeded > FASTDL_USERINFO_MAX_LEN)
			break;

		if (!svToken.empty())
			svToken.push_back(',');
		svToken += svEntry;
	}

	return svToken;
}

bool FastDL_ClientHasRequiredAddon(const std::string_view svInstalledToken, const FastDlRequiredAddon_t& req)
{
	size_t nPos = 0;
	while (nPos < svInstalledToken.size())
	{
		size_t nComma = svInstalledToken.find(',', nPos);
		if (nComma == std::string_view::npos)
			nComma = svInstalledToken.size();

		const std::string_view svItem = svInstalledToken.substr(nPos, nComma - nPos);
		nPos = nComma + 1;

		const size_t nEq = svItem.find('=');
		const std::string_view svId = nEq == std::string_view::npos ? svItem : svItem.substr(0, nEq);
		const std::string_view svHash = nEq == std::string_view::npos ? std::string_view{} : svItem.substr(nEq + 1);

		if (svId != req.m_svAddonId)
			continue;

		if (req.m_svSha256Prefix.empty())
			return true;

		const std::string svLowerHash = FastDL_ToLowerAscii(svHash);
		const size_t nCompare = (std::min)(svLowerHash.size(), req.m_svSha256Prefix.size());
		if (nCompare >= 8 && svLowerHash.compare(0, nCompare, req.m_svSha256Prefix, 0, nCompare) == 0)
			return true;
	}

	return false;
}

std::string FastDL_FormatRejectReason(const std::string_view svDownloadUrl,
	const std::vector<FastDlRequiredAddon_t>& vecMissing, const size_t nMaxLen)
{
	std::string svAddons;
	for (const FastDlRequiredAddon_t& req : vecMissing)
	{
		if (!svAddons.empty())
			svAddons.push_back(',');
		svAddons += req.m_svAddonId;
		if (!req.m_svSha256Prefix.empty())
		{
			svAddons.push_back(':');
			svAddons += req.m_svSha256Prefix.substr(0, (std::min)(req.m_svSha256Prefix.size(), FASTDL_SHA256_PIN_HEX_LEN));
		}
	}

	std::string svReason;
	if (!svDownloadUrl.empty())
	{
		svReason = "Missing required signed addons. " + std::string(FASTDL_REJECT_MARKER_PREFIX)
			+ "url=" + std::string(svDownloadUrl) + ";addons=" + svAddons + "]";
	}
	else
	{
		svReason = "Missing required addons: " + svAddons + " (server has no sv_downloadurl configured).";
	}

	if (nMaxLen > 1 && svReason.size() >= nMaxLen)
		svReason.resize(nMaxLen - 1);

	return svReason;
}

bool FastDL_ParseRejectReason(const std::string_view svRejectReason, const bool bAllowHttp, FastDlRejectDirective_t& outDirective)
{
	outDirective = FastDlRejectDirective_t{};

	const std::string_view svPrefix(FASTDL_REJECT_MARKER_PREFIX);
	const size_t nStart = svRejectReason.find(svPrefix);
	if (nStart == std::string_view::npos)
		return false;

	const size_t nBodyStart = nStart + svPrefix.size();
	const size_t nEnd = svRejectReason.find(']', nBodyStart);
	if (nEnd == std::string_view::npos)
		return false;

	const std::string_view svBody = svRejectReason.substr(nBodyStart, nEnd - nBodyStart);
	const size_t nSemi = svBody.find(";addons=");
	if (nSemi == std::string_view::npos || svBody.compare(0, 4, "url=") != 0)
		return false;

	const std::string_view svUrl = svBody.substr(4, nSemi - 4);
	const std::string_view svAddons = svBody.substr(nSemi + 8);

	if (!FastDL_IsValidBaseUrl(svUrl, bAllowHttp))
		return false;

	if (!FastDL_ParseRequiredAddonsSpec(svAddons, outDirective.m_vecAddons) || outDirective.m_vecAddons.empty())
		return false;

	outDirective.m_svBaseUrl = std::string(svUrl);
	return true;
}
