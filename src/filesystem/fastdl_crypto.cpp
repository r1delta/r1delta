//=============================================================================//
//
// Purpose: Cryptographic primitives for signed-addon FastDL (SHA-256 and
//          ECDSA P-256 via Windows CNG / bcrypt).
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/fastdl_crypto.h"

#include <bcrypt.h>
#include <fstream>

#pragma comment(lib, "bcrypt.lib")

// Streaming read buffer for hashing files on disk.
static constexpr size_t FASTDL_HASH_FILE_CHUNK = 64u * 1024u;
static constexpr size_t FASTDL_MAX_KEY_ID_LEN = 64;
static constexpr char FASTDL_ENV_TEST_PUBKEY[] = "R1DELTA_FASTDL_TEST_PUBKEY";

//-----------------------------------------------------------------------------
// Compiled-in official R1Delta signed-addon public key set (ECDSA P-256 X||Y).
// Replace with the release signing public key
// before shipping production signed addons; never commit private keys.
//-----------------------------------------------------------------------------
struct FastDlBuiltinKey_t
{
	const char* m_pszKeyId;
	const char* m_pszPubKeyHex; // 128 hex chars = 64 bytes (X || Y)
};

// Production release public key (ECDSA P-256 X||Y; private key kept offline).
static constexpr FastDlBuiltinKey_t s_BuiltinTrustedKeys[] =
{
	{
		"r1delta-official-1",
		"e7b5ac3c98a16bc1582248ecf772831bec4f1a7b1bdef5ddac34689bf941f276"
		"5777f0b83183bf1faacd89c973fc8063361f39b533732387764100b97ff5f266"
	},
};

static int FastDL_HexNibble(const char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

bool FastDL_HexDecode(const std::string_view svHex, uint8* const pOut, const size_t nExpectedBytes)
{
	if (!pOut || svHex.size() != nExpectedBytes * 2)
		return false;

	for (size_t i = 0; i < nExpectedBytes; ++i)
	{
		const int nHi = FastDL_HexNibble(svHex[i * 2]);
		const int nLo = FastDL_HexNibble(svHex[i * 2 + 1]);
		if (nHi < 0 || nLo < 0)
			return false;

		pOut[i] = static_cast<uint8>((nHi << 4) | nLo);
	}

	return true;
}

std::string FastDL_HexEncode(const uint8* const pData, const size_t nSize)
{
	static constexpr char s_szHex[] = "0123456789abcdef";
	std::string svOut;
	svOut.resize(nSize * 2);

	for (size_t i = 0; i < nSize; ++i)
	{
		svOut[i * 2] = s_szHex[pData[i] >> 4];
		svOut[i * 2 + 1] = s_szHex[pData[i] & 0x0F];
	}

	return svOut;
}

//-----------------------------------------------------------------------------
// CFastDlSha256Hasher
//-----------------------------------------------------------------------------
CFastDlSha256Hasher::~CFastDlSha256Hasher()
{
	Reset();
}

void CFastDlSha256Hasher::Reset()
{
	if (m_hHash)
	{
		BCryptDestroyHash(m_hHash);
		m_hHash = nullptr;
	}

	if (m_hAlg)
	{
		BCryptCloseAlgorithmProvider(m_hAlg, 0);
		m_hAlg = nullptr;
	}

	m_vecHashObject.clear();
}

bool CFastDlSha256Hasher::Init()
{
	Reset();

	BCRYPT_ALG_HANDLE hAlg = nullptr;
	if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
		return false;

	DWORD nObjectLen = 0;
	DWORD nCopied = 0;
	if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&nObjectLen),
		sizeof(nObjectLen), &nCopied, 0) != 0 || nObjectLen == 0)
	{
		BCryptCloseAlgorithmProvider(hAlg, 0);
		return false;
	}

	m_hAlg = hAlg;
	m_vecHashObject.resize(nObjectLen);

	BCRYPT_HASH_HANDLE hHash = nullptr;
	if (BCryptCreateHash(hAlg, &hHash, m_vecHashObject.data(), nObjectLen, nullptr, 0, 0) != 0)
	{
		Reset();
		return false;
	}

	m_hHash = hHash;
	return true;
}

bool CFastDlSha256Hasher::Update(const void* const pData, const size_t nSize)
{
	if (!m_hHash)
		return false;

	if (nSize == 0)
		return true;

	if (!pData)
		return false;

	const uint8* pBytes = static_cast<const uint8*>(pData);
	size_t nRemaining = nSize;

	while (nRemaining > 0)
	{
		const ULONG nChunk = static_cast<ULONG>((std::min<size_t>)(nRemaining, 0x40000000u));
		if (BCryptHashData(m_hHash, const_cast<PUCHAR>(pBytes), nChunk, 0) != 0)
			return false;

		pBytes += nChunk;
		nRemaining -= nChunk;
	}

	return true;
}

bool CFastDlSha256Hasher::Finish(FastDlSha256_t& digest)
{
	if (!m_hHash)
		return false;

	const bool bOk = BCryptFinishHash(m_hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0;
	Reset();
	return bOk;
}

bool FastDL_Sha256Buffer(const void* const pData, const size_t nSize, FastDlSha256_t& digest)
{
	CFastDlSha256Hasher hasher;
	return hasher.Init() && hasher.Update(pData, nSize) && hasher.Finish(digest);
}

bool FastDL_Sha256File(const std::filesystem::path& filePath, FastDlSha256_t& digest, uint64& nBytesRead)
{
	nBytesRead = 0;
	std::ifstream input(filePath, std::ios::binary);
	if (!input)
		return false;

	CFastDlSha256Hasher hasher;
	if (!hasher.Init())
		return false;

	std::vector<uint8> vecBuf(FASTDL_HASH_FILE_CHUNK);
	while (input)
	{
		input.read(reinterpret_cast<char*>(vecBuf.data()), static_cast<std::streamsize>(vecBuf.size()));
		const std::streamsize nRead = input.gcount();
		if (nRead > 0)
		{
			if (!hasher.Update(vecBuf.data(), static_cast<size_t>(nRead)))
				return false;

			nBytesRead += static_cast<uint64>(nRead);
		}
	}

	if (!input.eof())
		return false;

	return hasher.Finish(digest);
}

bool FastDL_VerifyP256Digest(const FastDlP256PublicKey_t& pubKey, const FastDlSha256_t& digest, const FastDlP256Signature_t& signature)
{
	BCRYPT_ALG_HANDLE hAlg = nullptr;
	if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0)
		return false;

	uint8 keyBlob[sizeof(BCRYPT_ECCKEY_BLOB) + FASTDL_P256_PUBKEY_BYTES];
	BCRYPT_ECCKEY_BLOB* const pHeader = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(keyBlob);
	pHeader->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
	pHeader->cbKey = 32;
	memcpy(keyBlob + sizeof(BCRYPT_ECCKEY_BLOB), pubKey.data(), pubKey.size());

	BCRYPT_KEY_HANDLE hKey = nullptr;
	bool bValid = false;

	if (BCryptImportKeyPair(hAlg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &hKey,
		keyBlob, static_cast<ULONG>(sizeof(keyBlob)), 0) == 0)
	{
		bValid = BCryptVerifySignature(hKey, nullptr,
			const_cast<PUCHAR>(digest.data()), static_cast<ULONG>(digest.size()),
			const_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()), 0) == 0;
		BCryptDestroyKey(hKey);
	}

	BCryptCloseAlgorithmProvider(hAlg, 0);
	return bValid;
}

bool FastDL_VerifyP256Bytes(const FastDlP256PublicKey_t& pubKey, const void* const pData, const size_t nSize, const FastDlP256Signature_t& signature)
{
	FastDlSha256_t digest{};
	return FastDL_Sha256Buffer(pData, nSize, digest) && FastDL_VerifyP256Digest(pubKey, digest, signature);
}

static bool FastDL_IsValidKeyId(const std::string_view svKeyId)
{
	if (svKeyId.empty() || svKeyId.size() > FASTDL_MAX_KEY_ID_LEN)
		return false;

	for (const char c : svKeyId)
	{
		const bool bOk = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
			|| (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
		if (!bOk)
			return false;
	}

	return true;
}

bool FastDL_ParsePublicKeySpec(std::string_view svSpec, FastDlTrustedKey_t& outKey)
{
	while (!svSpec.empty() && isspace(static_cast<unsigned char>(svSpec.front())))
		svSpec.remove_prefix(1);
	while (!svSpec.empty() && isspace(static_cast<unsigned char>(svSpec.back())))
		svSpec.remove_suffix(1);

	if (svSpec.empty())
		return false;

	std::string_view svKeyId = "dev-override";
	std::string_view svHex = svSpec;

	const size_t nColon = svSpec.find(':');
	if (nColon != std::string_view::npos)
	{
		svKeyId = svSpec.substr(0, nColon);
		svHex = svSpec.substr(nColon + 1);
	}

	if (!FastDL_IsValidKeyId(svKeyId))
		return false;

	// Accept either raw 64-byte X||Y (128 hex) or uncompressed SEC1 04||X||Y (130 hex).
	if (svHex.size() == (FASTDL_P256_PUBKEY_BYTES + 1) * 2
		&& svHex[0] == '0' && svHex[1] == '4')
	{
		svHex.remove_prefix(2);
	}

	FastDlP256PublicKey_t key{};
	if (!FastDL_HexDecode(svHex, key.data(), key.size()))
		return false;

	outKey.m_svKeyId = std::string(svKeyId);
	outKey.m_PubKey = key;
	return true;
}

std::vector<FastDlTrustedKey_t> FastDL_GetTrustedKeys(const std::string_view svDevOverrideSpec)
{
	std::vector<FastDlTrustedKey_t> vecKeys;
	vecKeys.reserve(4);

	for (const FastDlBuiltinKey_t& builtin : s_BuiltinTrustedKeys)
	{
		FastDlTrustedKey_t key;
		key.m_svKeyId = builtin.m_pszKeyId;
		if (FastDL_HexDecode(builtin.m_pszPubKeyHex, key.m_PubKey.data(), key.m_PubKey.size()))
			vecKeys.push_back(std::move(key));
	}

	const auto appendSpecs = [&vecKeys](const std::string_view svList)
	{
		size_t nStart = 0;
		while (nStart < svList.size())
		{
			size_t nEnd = svList.find_first_of(",;", nStart);
			if (nEnd == std::string_view::npos)
				nEnd = svList.size();

			FastDlTrustedKey_t extra;
			if (FastDL_ParsePublicKeySpec(svList.substr(nStart, nEnd - nStart), extra))
				vecKeys.push_back(std::move(extra));

			nStart = nEnd + 1;
		}
	};

	if (!svDevOverrideSpec.empty())
		appendSpecs(svDevOverrideSpec);

	char szEnvKey[512] = {};
	const DWORD nEnvLen = GetEnvironmentVariableA(FASTDL_ENV_TEST_PUBKEY, szEnvKey, static_cast<DWORD>(sizeof(szEnvKey)));
	if (nEnvLen > 0 && nEnvLen < sizeof(szEnvKey))
		appendSpecs(std::string_view(szEnvKey, nEnvLen));

	return vecKeys;
}
