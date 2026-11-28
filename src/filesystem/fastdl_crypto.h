//=============================================================================//
//
// Purpose: Cryptographic primitives for signed-addon FastDL: SHA-256 hashing
//          (buffer and streaming) and ECDSA P-256 signature verification via
//          Windows CNG (bcrypt). Engine-free (unit-tested).
//
//=============================================================================//
#ifndef FASTDL_CRYPTO_H
#define FASTDL_CRYPTO_H

#include "tier0/platform.h"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

constexpr size_t FASTDL_SHA256_BYTES = 32;
constexpr size_t FASTDL_P256_PUBKEY_BYTES = 64;    // raw X || Y (32 bytes each, big-endian)
constexpr size_t FASTDL_P256_SIGNATURE_BYTES = 64; // raw r || s (32 bytes each, big-endian)

typedef std::array<uint8, FASTDL_SHA256_BYTES> FastDlSha256_t;
typedef std::array<uint8, FASTDL_P256_PUBKEY_BYTES> FastDlP256PublicKey_t;
typedef std::array<uint8, FASTDL_P256_SIGNATURE_BYTES> FastDlP256Signature_t;

struct FastDlTrustedKey_t
{
	std::string m_svKeyId;
	FastDlP256PublicKey_t m_PubKey{};
};

// Hex helpers (lowercase output; decoder accepts upper or lower hex).
bool FastDL_HexDecode(std::string_view svHex, uint8* pOut, size_t nExpectedBytes);
std::string FastDL_HexEncode(const uint8* pData, size_t nSize);

// One-shot SHA-256 helpers.
bool FastDL_Sha256Buffer(const void* pData, size_t nSize, FastDlSha256_t& digest);
bool FastDL_Sha256File(const std::filesystem::path& filePath, FastDlSha256_t& digest, uint64& nBytesRead);

//-----------------------------------------------------------------------------
// Purpose: RAII streaming SHA-256 hasher backed by Windows CNG (bcrypt)
//-----------------------------------------------------------------------------
class CFastDlSha256Hasher
{
public:
	CFastDlSha256Hasher() = default;
	~CFastDlSha256Hasher();

	CFastDlSha256Hasher(const CFastDlSha256Hasher&) = delete;
	CFastDlSha256Hasher& operator=(const CFastDlSha256Hasher&) = delete;

	bool Init();
	bool Update(const void* pData, size_t nSize);
	bool Finish(FastDlSha256_t& digest);

private:
	void Reset();

	void* m_hAlg = nullptr;
	void* m_hHash = nullptr;
	std::vector<uint8> m_vecHashObject;
};

// ECDSA P-256 verification over a SHA-256 digest (raw r || s signature).
bool FastDL_VerifyP256Digest(const FastDlP256PublicKey_t& pubKey, const FastDlSha256_t& digest, const FastDlP256Signature_t& signature);

// Hashes 'pData' with SHA-256 and verifies the ECDSA P-256 signature over it.
bool FastDL_VerifyP256Bytes(const FastDlP256PublicKey_t& pubKey, const void* pData, size_t nSize, const FastDlP256Signature_t& signature);

// Parses a key spec of the form "<hex128>" (default key_id "dev-override") or
// "<key_id>:<hex128>" (also accepts 130-char uncompressed "04<X><Y>").
bool FastDL_ParsePublicKeySpec(std::string_view svSpec, FastDlTrustedKey_t& outKey);

// Returns the compiled-in trusted public keys, plus optional dev/test override
// keys from 'svDevOverrideSpec' and env R1DELTA_FASTDL_TEST_PUBKEY.
// Unsigned addons are never trusted regardless of overrides.
std::vector<FastDlTrustedKey_t> FastDL_GetTrustedKeys(std::string_view svDevOverrideSpec = {});

#endif // FASTDL_CRYPTO_H
