//=============================================================================//
//
// Purpose: Identity of a movement program, shared by the client and server VMs:
//          SHA-256 over API version, native state format, name, slot count and
//          source text. Header only so tests/game compiles the shipped code.
//
//=============================================================================//
#ifndef MOVEMENT_FINGERPRINT_H
#define MOVEMENT_FINGERPRINT_H
#include "tier0/platform.h"
#include "game/shared/movement/movement_types.h"


#include <bcrypt.h>
#include <cstring>
#include <string>
#include <string_view>

#pragma comment(lib, "bcrypt.lib")

constexpr char MOVEMENT_FINGERPRINT_VERSION[] = "R1Delta movement API 3";
constexpr char MOVEMENT_NATIVE_STATE_TAG[] = "R1Delta movement native state format 2";
constexpr size_t MOVEMENT_FINGERPRINT_DIGEST_BYTES = 32;

//-----------------------------------------------------------------------------
// Purpose: the program source is a squirrel verbatim string inside
//          scripts/vscripts/movement/*.nut, so it carries the line endings of
//          the file it was checked out as. Both peers must agree on the
//          program, not on the checkout: CRLF and lone CR become LF. Nothing
//          else is touched (trailing blanks can sit inside a string literal).
//-----------------------------------------------------------------------------
inline std::string Movement_NormalizeSource(const std::string_view source)
{
	std::string normalized;
	normalized.reserve(source.size());

	for (size_t i = 0; i < source.size(); ++i)
	{
		if (source[i] != '\r')
		{
			normalized.push_back(source[i]);
			continue;
		}

		normalized.push_back('\n');

		if (i + 1 < source.size() && source[i + 1] == '\n')
			++i;
	}

	return normalized;
}

//-----------------------------------------------------------------------------
// Purpose: name, slots and source to 64 hex characters plus a terminator.
//          The source is hashed after Movement_NormalizeSource.
//-----------------------------------------------------------------------------
inline bool Movement_FingerprintSource(const char* const pszName, const char* const pszSource, const unsigned nSlots, char (&szOut)[MOVEMENT_FINGERPRINT_LENGTH + 1])
{
	if (!pszName || !pszSource)
		return false;

	const std::string normalized = Movement_NormalizeSource(pszSource);

	BCRYPT_ALG_HANDLE hAlgorithm = nullptr;
	BCRYPT_HASH_HANDLE hHash = nullptr;
	unsigned char digest[MOVEMENT_FINGERPRINT_DIGEST_BYTES] = {};

	bool bOk = BCryptOpenAlgorithmProvider(&hAlgorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;

	if (bOk)
		bOk = BCryptCreateHash(hAlgorithm, &hHash, nullptr, 0, nullptr, 0, 0) >= 0;

	const auto append = [&](const void* const pData, const size_t nLength)
	{
		return BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<void*>(pData)), static_cast<ULONG>(nLength), 0) >= 0;
	};

	if (bOk)
	{
		bOk = append(MOVEMENT_FINGERPRINT_VERSION, sizeof(MOVEMENT_FINGERPRINT_VERSION))
			&& append(MOVEMENT_NATIVE_STATE_TAG, sizeof(MOVEMENT_NATIVE_STATE_TAG))
			&& append(pszName, strlen(pszName) + 1)
			&& append(&nSlots, sizeof(nSlots))
			&& append(normalized.data(), normalized.size());
	}

	if (bOk)
		bOk = BCryptFinishHash(hHash, digest, sizeof(digest), 0) >= 0;

	if (hHash)
		BCryptDestroyHash(hHash);

	if (hAlgorithm)
		BCryptCloseAlgorithmProvider(hAlgorithm, 0);

	if (!bOk)
		return false;

	constexpr char DIGITS[] = "0123456789abcdef";

	for (size_t i = 0; i < sizeof(digest); ++i)
	{
		szOut[i * 2] = DIGITS[digest[i] >> 4];
		szOut[i * 2 + 1] = DIGITS[digest[i] & 15];
	}

	szOut[MOVEMENT_FINGERPRINT_LENGTH] = '\0';
	return true;
}

#endif // MOVEMENT_FINGERPRINT_H
