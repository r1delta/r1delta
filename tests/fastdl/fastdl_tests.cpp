//===========================================================================//
//
// Purpose: Unit tests and local-HTTP integration driver for signed-addon
//          FastDL (crypto, manifest signing/verification, Zip-Slip/symlink/
//          zip-bomb defenses, atomic install receipts, and wire protocol).
//
//===========================================================================//
#include "tier0/platform.h"

#include "core/stdafx.h"
#include "filesystem/fastdl_archive.h"
#include "filesystem/fastdl_crypto.h"
#include "filesystem/fastdl_http.h"
#include "filesystem/fastdl_manifest.h"
#include "vpklib/packedstore.h"
#include "zstd/zstd.h"

#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

static int s_nChecks = 0;
static int s_nFailures = 0;

static void Check(const bool bCond, const char* const pszName)
{
	++s_nChecks;
	if (bCond)
		return;
	++s_nFailures;
	std::cerr << "FAILED: " << pszName << '\n';
}

//-----------------------------------------------------------------------------
// Ephemeral CNG P-256 keypair generator + signer for self-contained C++ tests
//-----------------------------------------------------------------------------
struct TestKeyPair_t
{
	BCRYPT_ALG_HANDLE m_hAlg = nullptr;
	BCRYPT_KEY_HANDLE m_hKey = nullptr;
	FastDlP256PublicKey_t m_PubKey{};

	~TestKeyPair_t()
	{
		if (m_hKey)
			BCryptDestroyKey(m_hKey);
		if (m_hAlg)
			BCryptCloseAlgorithmProvider(m_hAlg, 0);
	}

	bool Generate()
	{
		if (BCryptOpenAlgorithmProvider(&m_hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0)
			return false;
		if (BCryptGenerateKeyPair(m_hAlg, &m_hKey, 256, 0) != 0)
			return false;
		if (BCryptFinalizeKeyPair(m_hKey, 0) != 0)
			return false;

		ULONG nBlobLen = 0;
		if (BCryptExportKey(m_hKey, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &nBlobLen, 0) != 0)
			return false;

		std::vector<uint8> vecBlob(nBlobLen);
		if (BCryptExportKey(m_hKey, nullptr, BCRYPT_ECCPUBLIC_BLOB, vecBlob.data(), nBlobLen, &nBlobLen, 0) != 0)
			return false;

		if (nBlobLen < sizeof(BCRYPT_ECCKEY_BLOB) + FASTDL_P256_PUBKEY_BYTES)
			return false;

		memcpy(m_PubKey.data(), vecBlob.data() + sizeof(BCRYPT_ECCKEY_BLOB), FASTDL_P256_PUBKEY_BYTES);
		return true;
	}

	bool SignBytes(const std::string_view svData, std::string& svSigHexOut) const
	{
		FastDlSha256_t digest{};
		if (!FastDL_Sha256Buffer(svData.data(), svData.size(), digest))
			return false;

		FastDlP256Signature_t sig{};
		ULONG nSigLen = 0;
		if (BCryptSignHash(m_hKey, nullptr, digest.data(), static_cast<ULONG>(digest.size()),
			sig.data(), static_cast<ULONG>(sig.size()), &nSigLen, 0) != 0 || nSigLen != sig.size())
		{
			return false;
		}

		svSigHexOut = FastDL_HexEncode(sig.data(), sig.size());
		return true;
	}
};

//-----------------------------------------------------------------------------
// Minimal ZIP builder for testing STORE, ZSTD, Zip-Slip, symlinks, CRC, bombs
//-----------------------------------------------------------------------------
struct TestZipEntry_t
{
	std::string m_svName;
	std::vector<uint8> m_vecRaw;
	uint16 m_nMethod = 0; // 0=STORE, 93=ZSTD
	uint16 m_nMadeBy = 0x031E; // Unix
	uint32 m_nExtAttr = 0x81A40000u; // regular file 0644
	bool m_bCorruptCrc = false;
	uint32 m_nFakeUncompSize = 0; // nonzero overrides reported uncompressed size
};

static uint32 TestCrc32(const uint8* const p, const size_t n)
{
	uint32 c = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i)
	{
		c ^= p[i];
		for (int b = 0; b < 8; ++b)
			c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
	}
	return c ^ 0xFFFFFFFFu;
}

static void AppendLE16(std::vector<uint8>& v, const uint16 x)
{
	v.push_back(static_cast<uint8>(x & 0xFF));
	v.push_back(static_cast<uint8>((x >> 8) & 0xFF));
}

static void AppendLE32(std::vector<uint8>& v, const uint32 x)
{
	for (int i = 0; i < 4; ++i)
		v.push_back(static_cast<uint8>((x >> (i * 8)) & 0xFF));
}

static bool WriteTestZip(const std::filesystem::path& path, const std::vector<TestZipEntry_t>& vecEntries)
{
	std::vector<uint8> vecOut;
	std::vector<uint8> vecCd;

	for (const TestZipEntry_t& e : vecEntries)
	{
		const uint32 nLocalOff = static_cast<uint32>(vecOut.size());
		uint32 nCrc = TestCrc32(e.m_vecRaw.data(), e.m_vecRaw.size());
		if (e.m_bCorruptCrc)
			nCrc ^= 0x12345678u;

		std::vector<uint8> vecPayload = e.m_vecRaw;
		if (e.m_nMethod == 93)
		{
			const size_t nBound = ZSTD_compressBound(e.m_vecRaw.size());
			vecPayload.resize(nBound);
			const size_t nComp = ZSTD_compress(vecPayload.data(), nBound, e.m_vecRaw.data(), e.m_vecRaw.size(), 3);
			if (ZSTD_isError(nComp))
				return false;
			vecPayload.resize(nComp);
		}

		const uint32 nUncomp = e.m_nFakeUncompSize ? e.m_nFakeUncompSize : static_cast<uint32>(e.m_vecRaw.size());
		const uint32 nComp = static_cast<uint32>(vecPayload.size());

		// Local file header
		AppendLE32(vecOut, 0x04034B50u);
		AppendLE16(vecOut, 20);
		AppendLE16(vecOut, 0);
		AppendLE16(vecOut, e.m_nMethod);
		AppendLE16(vecOut, 0);
		AppendLE16(vecOut, 0);
		AppendLE32(vecOut, nCrc);
		AppendLE32(vecOut, nComp);
		AppendLE32(vecOut, nUncomp);
		AppendLE16(vecOut, static_cast<uint16>(e.m_svName.size()));
		AppendLE16(vecOut, 0);
		vecOut.insert(vecOut.end(), e.m_svName.begin(), e.m_svName.end());
		vecOut.insert(vecOut.end(), vecPayload.begin(), vecPayload.end());

		// Central directory header
		AppendLE32(vecCd, 0x02014B50u);
		AppendLE16(vecCd, e.m_nMadeBy);
		AppendLE16(vecCd, 20);
		AppendLE16(vecCd, 0);
		AppendLE16(vecCd, e.m_nMethod);
		AppendLE16(vecCd, 0);
		AppendLE16(vecCd, 0);
		AppendLE32(vecCd, nCrc);
		AppendLE32(vecCd, nComp);
		AppendLE32(vecCd, nUncomp);
		AppendLE16(vecCd, static_cast<uint16>(e.m_svName.size()));
		AppendLE16(vecCd, 0);
		AppendLE16(vecCd, 0);
		AppendLE16(vecCd, 0);
		AppendLE16(vecCd, 0);
		AppendLE32(vecCd, e.m_nExtAttr);
		AppendLE32(vecCd, nLocalOff);
		vecCd.insert(vecCd.end(), e.m_svName.begin(), e.m_svName.end());
	}

	const uint32 nCdOff = static_cast<uint32>(vecOut.size());
	vecOut.insert(vecOut.end(), vecCd.begin(), vecCd.end());

	// EOCD
	AppendLE32(vecOut, 0x06054B50u);
	AppendLE16(vecOut, 0);
	AppendLE16(vecOut, 0);
	AppendLE16(vecOut, static_cast<uint16>(vecEntries.size()));
	AppendLE16(vecOut, static_cast<uint16>(vecEntries.size()));
	AppendLE32(vecOut, static_cast<uint32>(vecCd.size()));
	AppendLE32(vecOut, nCdOff);
	AppendLE16(vecOut, 0);

	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out)
		return false;
	out.write(reinterpret_cast<const char*>(vecOut.data()), static_cast<std::streamsize>(vecOut.size()));
	return static_cast<bool>(out);
}

static void TestCryptoAndManifest()
{
	// NIST SHA-256("abc")
	FastDlSha256_t sha{};
	Check(FastDL_Sha256Buffer("abc", 3, sha), "crypto: sha256 buffer succeeds");
	Check(FastDL_HexEncode(sha.data(), sha.size()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
		"crypto: sha256('abc') matches NIST vector");

	TestKeyPair_t goodKey;
	TestKeyPair_t wrongKey;
	Check(goodKey.Generate() && wrongKey.Generate(), "crypto: generate P-256 test keypairs");

	FastDlManifest_t manifest;
	manifest.m_nSchemaVersion = 1;
	manifest.m_svAddonId = "kings_canyon";
	manifest.m_svVersion = "1.0.0";
	manifest.m_svFormat = "zip";
	manifest.m_nSizeBytes = 123456;
	manifest.m_svSha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
	manifest.m_svDownloadUrl = "kings_canyon-1.0.0.zip";
	manifest.m_svKeyId = "test-key-1";

	const std::string svPayload = FastDL_CanonicalManifestPayload(manifest);
	Check(goodKey.SignBytes(svPayload, manifest.m_svSignature), "crypto: sign canonical manifest");

	std::vector<FastDlTrustedKey_t> vecTrusted = { { "test-key-1", goodKey.m_PubKey } };
	std::vector<FastDlTrustedKey_t> vecWrong = { { "test-key-1", wrongKey.m_PubKey } };

	std::string svErr;
	Check(FastDL_VerifyManifestSignature(manifest, vecTrusted, svErr), "manifest: valid signature accepted");
	Check(!FastDL_VerifyManifestSignature(manifest, vecWrong, svErr), "manifest: wrong key rejected");

	// Tampered fields must each invalidate the signature
	{
		FastDlManifest_t m = manifest;
		m.m_svVersion = "1.0.1";
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: tampered version rejected");
	}
	{
		FastDlManifest_t m = manifest;
		m.m_nSizeBytes = 123457;
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: tampered size_bytes rejected");
	}
	{
		FastDlManifest_t m = manifest;
		m.m_svSha256[0] = 'c';
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: tampered sha256 rejected");
	}
	{
		FastDlManifest_t m = manifest;
		m.m_svDownloadUrl = "evil.zip";
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: tampered download_url rejected");
	}
	{
		FastDlManifest_t m = manifest;
		m.m_svSignature.clear();
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: unsigned manifest rejected");
	}
	{
		FastDlManifest_t m = manifest;
		m.m_svKeyId = "unknown-key";
		Check(!FastDL_VerifyManifestSignature(m, vecTrusted, svErr), "manifest: unknown key_id rejected");
	}

	// JSON parse checks (including unsigned refusal)
	nlohmann::json j = {
		{ "schema_version", 1 },
		{ "addon_id", manifest.m_svAddonId },
		{ "version", manifest.m_svVersion },
		{ "format", manifest.m_svFormat },
		{ "size_bytes", manifest.m_nSizeBytes },
		{ "sha256", manifest.m_svSha256 },
		{ "download_url", manifest.m_svDownloadUrl },
		{ "key_id", manifest.m_svKeyId },
		{ "signature", manifest.m_svSignature },
	};
	FastDlManifest_t parsed;
	Check(FastDL_ParseManifestJson(j.dump(), parsed, svErr), "manifest: valid JSON parses");
	Check(FastDL_VerifyManifestSignature(parsed, vecTrusted, svErr), "manifest: parsed JSON signature verifies");
	Check(parsed.m_svTitle.empty(), "manifest: no title, none shown");

	// The optional title is display only: outside the signed payload.
	j["title"] = "  #Frontier\nDefense 2 ";
	Check(FastDL_ParseManifestJson(j.dump(), parsed, svErr), "manifest: JSON with a title parses");
	Check(FastDL_VerifyManifestSignature(parsed, vecTrusted, svErr), "manifest: a title leaves the signature valid");
	Check(parsed.m_svTitle == "Frontier Defense 2", "manifest: title sanitized (control characters, leading '#', spaces)");
	j["title"] = 42;
	Check(FastDL_ParseManifestJson(j.dump(), parsed, svErr) && parsed.m_svTitle.empty(), "manifest: a title that is not a string is ignored");
	Check(FastDL_SanitizeTitle(std::string(100, 'a')).size() == FASTDL_MAX_TITLE_LEN, "manifest: title length capped");
	// 63 ASCII bytes then a two-byte character: the cut keeps whole characters.
	Check(FastDL_SanitizeTitle(std::string(63, 'a') + "\xC3\xA9xyz") == std::string(63, 'a'), "manifest: title cut on a UTF-8 boundary");
	j.erase("title");

	j["signature"] = "";
	Check(!FastDL_ParseManifestJson(j.dump(), parsed, svErr), "manifest: empty signature JSON rejected at parse");
}

static void TestValidationAndWireProtocol()
{
	// addon_id validation
	Check(FastDL_IsValidAddonId("kings_canyon") && FastDL_IsValidAddonId("hl2-buggy_01"),
		"id: valid addon_ids accepted");
	Check(!FastDL_IsValidAddonId("") && !FastDL_IsValidAddonId("../evil") && !FastDL_IsValidAddonId("a/b")
		&& !FastDL_IsValidAddonId("a\\b") && !FastDL_IsValidAddonId("C:\\evil") && !FastDL_IsValidAddonId("bad.id")
		&& !FastDL_IsValidAddonId("CON") && !FastDL_IsValidAddonId("nul") && !FastDL_IsValidAddonId("COM1"),
		"id: unsafe or reserved addon_ids rejected");

	// Archive entry path validation
	std::string svNorm, svErr;
	bool bDir = false;
	Check(FastDL_ValidateArchiveEntryPath("addoninfo.txt", svNorm, bDir, svErr) && svNorm == "addoninfo.txt" && !bDir,
		"path: plain file path accepted");
	Check(FastDL_ValidateArchiveEntryPath("scripts/vscripts/mp/test.nut", svNorm, bDir, svErr) && svNorm == "scripts/vscripts/mp/test.nut",
		"path: nested relative path accepted");
	Check(!FastDL_ValidateArchiveEntryPath("../evil.txt", svNorm, bDir, svErr), "path: '..' traversal rejected");
	Check(!FastDL_ValidateArchiveEntryPath("a/../../evil.txt", svNorm, bDir, svErr), "path: nested '..' rejected");
	Check(!FastDL_ValidateArchiveEntryPath("/etc/passwd", svNorm, bDir, svErr), "path: leading '/' rejected");
	Check(!FastDL_ValidateArchiveEntryPath("\\Windows\\win.ini", svNorm, bDir, svErr), "path: leading '\\' rejected");
	Check(!FastDL_ValidateArchiveEntryPath("C:\\evil.txt", svNorm, bDir, svErr), "path: drive letter rejected");
	Check(!FastDL_ValidateArchiveEntryPath("file.txt:ads", svNorm, bDir, svErr), "path: NTFS ADS ':' rejected");
	Check(!FastDL_ValidateArchiveEntryPath("dir/CON.txt", svNorm, bDir, svErr), "path: reserved Windows device name rejected");
	Check(!FastDL_ValidateArchiveEntryPath("dir/trailing.", svNorm, bDir, svErr), "path: trailing dot rejected");
	Check(!FastDL_ValidateArchiveEntryPath("dir/trailing ", svNorm, bDir, svErr), "path: trailing space rejected");

	// Wire protocol round-trip
	std::vector<FastDlRequiredAddon_t> vecReq;
	Check(FastDL_ParseRequiredAddonsSpec("kings_canyon:abcdef0123456789, hl2_buggy", vecReq) && vecReq.size() == 2,
		"wire: parse required addons spec");
	std::vector<FastDlRequiredAddon_t> vecBadReq;
	Check(!FastDL_ParseRequiredAddonsSpec("../evil", vecBadReq), "wire: reject unsafe addon_id in spec");

	std::vector<FastDlReceipt_t> vecReceipts = {
		{ "kings_canyon", "1.0.0", "zip", "abcdef0123456789000000000000000000000000000000000000000000000000", "k1", "kings_canyon" },
	};
	const std::string svTok = FastDL_FormatInstalledToken(vecReceipts);
	Check(FastDL_ClientHasRequiredAddon(svTok, { "kings_canyon", "abcdef0123456789" }),
		"wire: installed token matches pinned sha256");
	Check(!FastDL_ClientHasRequiredAddon(svTok, { "kings_canyon", "1111111111111111" }),
		"wire: installed token rejects wrong sha256 pin");
	Check(!FastDL_ClientHasRequiredAddon(svTok, { "hl2_buggy", "" }),
		"wire: installed token detects missing addon");

	const std::string svReject = FastDL_FormatRejectReason("https://fastdl.example.com/r1", vecReq, 256);
	FastDlRejectDirective_t dir;
	Check(FastDL_ParseRejectReason(svReject, false, dir)
		&& dir.m_svBaseUrl == "https://fastdl.example.com/r1" && dir.m_vecAddons.size() == 2,
		"wire: reject directive round-trip over HTTPS");

	const std::string svHttpReject = FastDL_FormatRejectReason("http://127.0.0.1:8080", vecReq, 256);
	Check(!FastDL_ParseRejectReason(svHttpReject, false, dir), "wire: HTTP directive refused when bAllowHttp=false");
	Check(FastDL_ParseRejectReason(svHttpReject, true, dir), "wire: HTTP directive accepted when bAllowHttp=true");
	Check(!FastDL_ParseRejectReason("[R1D_FASTDL:url=file:///C:/evil;addons=foo]", true, dir),
		"wire: file:// URL refused in reject directive");
}

static void TestArchiveSafetyAndInstall()
{
	std::error_code ec;
	const std::filesystem::path tmpRoot = std::filesystem::temp_directory_path(ec) / "r1delta_fastdl_unit_test";
	std::filesystem::remove_all(tmpRoot, ec);
	std::filesystem::create_directories(tmpRoot, ec);

	const std::filesystem::path addonsDir = tmpRoot / "addons";
	std::string svErr;
	std::string svInstalledName;

	// 1. Valid ZIP (STORE + ZSTD + single wrapper directory stripping)
	{
		const std::string svInfo = "\"AddonInfo\"\n{\n\t\"addontitle\" \"Unit Test\"\n}\n";
		const std::string svScript = "printt(\"hello zstd zip\")\n";
		const std::filesystem::path zipPath = tmpRoot / "good.zip";
		Check(WriteTestZip(zipPath, {
			{ "test_mod/addoninfo.txt", { svInfo.begin(), svInfo.end() }, 0 },
			{ "test_mod/scripts/mod.nut", { svScript.begin(), svScript.end() }, 93 },
		}), "archive: build valid STORE+ZSTD ZIP");

		FastDlSha256_t sha{};
		uint64 nBytes = 0;
		Check(FastDL_Sha256File(zipPath, sha, nBytes), "archive: sha256 valid ZIP");

		FastDlManifest_t m;
		m.m_nSchemaVersion = 1;
		m.m_svAddonId = "test_mod";
		m.m_svVersion = "1.0.0";
		m.m_svFormat = "zip";
		m.m_nSizeBytes = nBytes;
		m.m_svSha256 = FastDL_HexEncode(sha.data(), sha.size());
		m.m_svDownloadUrl = "good.zip";
		m.m_svKeyId = "k1";

		Check(FastDL_InstallVerifiedArchive(zipPath, m, addonsDir, 1024 * 1024, svInstalledName, svErr)
			&& svInstalledName == "test_mod",
			"archive: install valid ZIP with wrapper stripping");
		Check(std::filesystem::is_regular_file(addonsDir / "test_mod" / "addoninfo.txt"),
			"archive: addoninfo.txt landed at addon root");
		Check(std::filesystem::is_regular_file(addonsDir / "test_mod" / "scripts" / "mod.nut"),
			"archive: zstd-compressed file extracted");
		Check(FastDL_IsAddonInstalledWithHash(addonsDir, "test_mod", m.m_svSha256),
			"archive: receipt written and matches installed addon");
	}

	// 2. Zip-Slip attack inside ZIP rejected
	{
		const std::string svInfo = "\"AddonInfo\" {}";
		const std::string svEvil = "pwned";
		const std::filesystem::path evilZip = tmpRoot / "zipslip.zip";
		Check(WriteTestZip(evilZip, {
			{ "addoninfo.txt", { svInfo.begin(), svInfo.end() }, 0 },
			{ "../escaped.txt", { svEvil.begin(), svEvil.end() }, 0 },
		}), "archive: build Zip-Slip ZIP");

		Check(!FastDL_ExtractZipSafe(evilZip, tmpRoot / "out_zipslip", "evil", 1024 * 1024, svErr),
			"archive: Zip-Slip rejected");
		Check(!std::filesystem::exists(tmpRoot / "escaped.txt"),
			"archive: Zip-Slip wrote nothing outside target");
	}

	// 3. Symlink entry inside ZIP rejected
	{
		const std::string svTarget = "C:\\Windows\\System32";
		const std::filesystem::path symZip = tmpRoot / "symlink.zip";
		TestZipEntry_t sym;
		sym.m_svName = "link";
		sym.m_vecRaw.assign(svTarget.begin(), svTarget.end());
		sym.m_nMadeBy = 0x031E;
		sym.m_nExtAttr = 0xA1FF0000u; // Unix symlink 0120777
		Check(WriteTestZip(symZip, { sym }), "archive: build symlink ZIP");
		Check(!FastDL_ExtractZipSafe(symZip, tmpRoot / "out_sym", "sym", 1024 * 1024, svErr),
			"archive: symlink ZIP entry rejected");
	}

	// 4. CRC-32 mismatch rejected
	{
		const std::string svInfo = "\"AddonInfo\" {}";
		const std::filesystem::path crcZip = tmpRoot / "badcrc.zip";
		TestZipEntry_t e;
		e.m_svName = "addoninfo.txt";
		e.m_vecRaw.assign(svInfo.begin(), svInfo.end());
		e.m_bCorruptCrc = true;
		Check(WriteTestZip(crcZip, { e }), "archive: build bad-CRC ZIP");
		Check(!FastDL_ExtractZipSafe(crcZip, tmpRoot / "out_crc", "crc", 1024 * 1024, svErr),
			"archive: bad CRC-32 rejected");
	}

	// 5. Zip bomb (exceeds uncompressed cap) rejected
	{
		const std::string svData(1024, 'A');
		const std::filesystem::path bombZip = tmpRoot / "bomb.zip";
		TestZipEntry_t e;
		e.m_svName = "addoninfo.txt";
		e.m_vecRaw.assign(svData.begin(), svData.end());
		e.m_nFakeUncompSize = 100u * 1024u * 1024u;
		Check(WriteTestZip(bombZip, { e }), "archive: build oversized-uncompressed ZIP");
		Check(!FastDL_ExtractZipSafe(bombZip, tmpRoot / "out_bomb", "bomb", 1024 * 1024, svErr),
			"archive: zip bomb exceeding limit rejected");
	}

	// 6. Invalid VPK magic rejected; valid VPK magic accepted
	{
		const std::filesystem::path badVpk = tmpRoot / "bad.vpk";
		{
			std::ofstream f(badVpk, std::ios::binary);
			const char szJunk[16] = "NOT_A_VPK_FILE!";
			f.write(szJunk, sizeof(szJunk));
		}
		FastDlManifest_t m;
		m.m_nSchemaVersion = 1;
		m.m_svAddonId = "bad_vpk";
		m.m_svVersion = "1.0.0";
		m.m_svFormat = "vpk";
		m.m_nSizeBytes = 16;
		m.m_svSha256 = std::string(64, '0');
		m.m_svDownloadUrl = "bad.vpk";
		m.m_svKeyId = "k1";
		Check(!FastDL_InstallVerifiedArchive(badVpk, m, addonsDir, 1024 * 1024, svInstalledName, svErr),
			"archive: bogus VPK header marker rejected");

		const std::filesystem::path goodVpk = tmpRoot / "good.vpk";
		{
			std::ofstream f(goodVpk, std::ios::binary);
			const uint32 hdr[4] = { VPK_HEADER_MARKER, 2u, 0u, 0u };
			f.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
		}
		m.m_svAddonId = "good_vpk";
		Check(FastDL_InstallVerifiedArchive(goodVpk, m, addonsDir, 1024 * 1024, svInstalledName, svErr)
			&& svInstalledName == "good_vpk.vpk"
			&& std::filesystem::is_regular_file(addonsDir / "good_vpk.vpk"),
			"archive: valid VPK installed atomically");
	}

	std::filesystem::remove_all(tmpRoot, ec);
}

static int RunFetchCli(const int argc, char** argv)
{
	// --fetch <base_url> <addon_id> <addons_dir> <pubkey_spec> [expected_pin]
	if (argc < 6)
	{
		std::cerr << "usage: fastdl_tests --fetch <base_url> <addon_id> <addons_dir> <pubkey_spec> [expected_pin]\n";
		return 2;
	}

	const std::string svBaseUrl = argv[2];
	const std::string svAddonId = argv[3];
	const std::filesystem::path addonsDir = std::filesystem::u8path(argv[4]);
	const std::string svPubKeySpec = argv[5];
	const std::string svPin = argc >= 7 ? argv[6] : "";

	FastDlTrustedKey_t key;
	if (!FastDL_ParsePublicKeySpec(svPubKeySpec, key))
	{
		std::cerr << "invalid pubkey spec\n";
		return 2;
	}

	FastDlDownloadOptions_t opts;
	opts.m_bAllowHttp = true;
	opts.m_nMaxArchiveBytes = 64ull * 1024ull * 1024ull;

	const FastDlInstallResult_t res = FastDL_FetchAndInstallSignedAddon(
		svBaseUrl, svAddonId, svPin, addonsDir, { key }, opts);

	if (!res.m_bSuccess)
	{
		std::cerr << "FETCH_FAILED: " << res.m_svError << '\n';
		return 1;
	}

	std::cout << "FETCH_OK addon=" << res.m_svAddonId
		<< " installed=" << res.m_svInstalledName
		<< " version=" << res.m_svVersion
		<< " already_up_to_date=" << (res.m_bAlreadyUpToDate ? 1 : 0) << '\n';
	return 0;
}

int main(int argc, char** argv)
{
	if (argc >= 2 && strcmp(argv[1], "--fetch") == 0)
		return RunFetchCli(argc, argv);

	try
	{
		TestCryptoAndManifest();
		TestValidationAndWireProtocol();
		TestArchiveSafetyAndInstall();
	}
	catch (const std::exception& e)
	{
		std::cerr << "FAILED: unexpected exception: " << e.what() << '\n';
		return 1;
	}

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " of " << s_nChecks << " FastDL check(s) failed\n";
		return 1;
	}

	std::cout << "All " << s_nChecks << " FastDL unit checks passed\n";
	return 0;
}
