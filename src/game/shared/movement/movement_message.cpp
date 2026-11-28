//=============================================================================//
//
// Purpose: The authority message of the movement VM (movement_message.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/movement/movement_message.h"
#include "game/shared/movement/movement_native.h"

namespace
{
constexpr size_t MESSAGE_WORDS_DISABLED = 9;   // command, enabled, session, handle, command, frame, jumps, power, time
constexpr size_t MESSAGE_WORDS_ENABLED = 12;   // the above plus name, fingerprint, state
constexpr size_t MESSAGE_HEX_WORD = 8;

int HexValue(const char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';

	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;

	return -1;
}

bool ParseHexWord(const std::string_view text, uint32& nValue)
{
	if (text.size() != MESSAGE_HEX_WORD)
		return false;

	nValue = 0;

	for (const char c : text)
	{
		const int nDigit = HexValue(c);

		if (nDigit < 0)
			return false;

		nValue = (nValue << 4) | static_cast<unsigned>(nDigit);
	}

	return true;
}

bool IsNameCharacter(const char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}
}

bool MovementMessage_Parse(const char* const pszCommand, MovementAuthorityMessage_t& parsed)
{
	parsed = MovementAuthorityMessage_t();

	const size_t nLength = strnlen_s(pszCommand, MOVEMENT_AUTHORITY_BYTES);

	if (!nLength || nLength == MOVEMENT_AUTHORITY_BYTES)
		return false;

	std::array<std::string_view, MESSAGE_WORDS_ENABLED> words;
	unsigned nCount = 0;
	const char* pCursor = pszCommand;

	while (*pCursor)
	{
		if (nCount == words.size() || *pCursor == ' ')
			return false;

		const char* const pBegin = pCursor;

		while (*pCursor && *pCursor != ' ')
			++pCursor;

		words[nCount++] = std::string_view(pBegin, pCursor - pBegin);

		if (*pCursor && !*++pCursor)
			return false;
	}

	uint32 nRemaining = 0, nPowerBits = 0, nTimeBits = 0;

	if ((nCount != MESSAGE_WORDS_DISABLED && nCount != MESSAGE_WORDS_ENABLED) || words[0] != MOVEMENT_AUTHORITY_COMMAND
		|| (words[1] != "0" && words[1] != "1")
		|| !ParseHexWord(words[2], parsed.generation) || !parsed.generation
		|| !ParseHexWord(words[3], parsed.handle) || parsed.handle == MOVEMENT_INVALID_HANDLE
		|| parsed.handle != Movement_NetworkHandle(parsed.handle)
		|| !ParseHexWord(words[4], parsed.command) || !ParseHexWord(words[5], parsed.frame)
		|| !ParseHexWord(words[6], nRemaining) || !ParseHexWord(words[7], nPowerBits)
		|| !ParseHexWord(words[8], nTimeBits))
		return false;

	parsed.jump.remaining = static_cast<int32>(nRemaining);
	memcpy(&parsed.jump.power, &nPowerBits, sizeof(nPowerBits));
	memcpy(&parsed.time, &nTimeBits, sizeof(nTimeBits));

	if (!std::isfinite(parsed.jump.power) || !std::isfinite(parsed.time))
		return false;

	parsed.enabled = words[1] == "1";

	if (parsed.enabled)
	{
		if (nCount != MESSAGE_WORDS_ENABLED || words[9].empty() || words[9].size() > MOVEMENT_NAME_LENGTH
			|| words[10].size() != MOVEMENT_FINGERPRINT_LENGTH)
			return false;

		for (const char c : words[9])
		{
			if (!IsNameCharacter(c))
				return false;
		}

		for (const char c : words[10])
		{
			if (HexValue(c) < 0)
				return false;
		}

		memcpy(parsed.name, words[9].data(), words[9].size());
		memcpy(parsed.fingerprint, words[10].data(), words[10].size());

		if (words[11].empty() || words[11].size() % MESSAGE_HEX_WORD
			|| words[11].size() > MOVEMENT_STATE_WORDS * MESSAGE_HEX_WORD
			|| words[11].size() < MOVEMENT_NATIVE_STATE_COUNT * MESSAGE_HEX_WORD)
			return false;

		const unsigned nSerializedWords = static_cast<unsigned>(words[11].size() / MESSAGE_HEX_WORD);
		parsed.slots = nSerializedWords - MOVEMENT_NATIVE_STATE_COUNT;

		if (parsed.slots > MOVEMENT_SLOTS)
			return false;

		for (unsigned i = 0; i < parsed.slots; ++i)
		{
			if (!ParseHexWord(words[11].substr(i * MESSAGE_HEX_WORD, MESSAGE_HEX_WORD), parsed.state[i]))
				return false;
		}

		for (unsigned i = 0; i < MOVEMENT_NATIVE_STATE_COUNT; ++i)
		{
			if (!ParseHexWord(words[11].substr((parsed.slots + i) * MESSAGE_HEX_WORD, MESSAGE_HEX_WORD), parsed.state[MOVEMENT_NATIVE_STATE_FIRST + i]))
				return false;
		}
	}
	else if (nCount != MESSAGE_WORDS_DISABLED)
	{
		return false;
	}

	parsed.valid = true;
	return true;
}

size_t MovementMessage_Format(char (&szOut)[MOVEMENT_AUTHORITY_BYTES], const MovementProgram_t* const pProgram, const MovementState_t& state,
	const MovementJumpState_t& jump, const uint32 nSession, const uint32 nHandle, const uint32 nCommand, const uint32 nFrame, const float flTime)
{
	if (!std::isfinite(jump.power) || !std::isfinite(flTime))
		return 0;

	if (pProgram && pProgram->slots > MOVEMENT_SLOTS)
		return 0;

	uint32 nPowerBits = 0, nTimeBits = 0;
	memcpy(&nPowerBits, &jump.power, sizeof(nPowerBits));
	memcpy(&nTimeBits, &flTime, sizeof(nTimeBits));

	const int nPrefix = _snprintf_s(szOut, sizeof(szOut), _TRUNCATE, "%s %d %08x %08x %08x %08x %08x %08x %08x", MOVEMENT_AUTHORITY_COMMAND,
		pProgram ? 1 : 0, nSession, nHandle, nCommand, nFrame, static_cast<uint32>(jump.remaining), nPowerBits, nTimeBits);

	if (nPrefix < 0)
		return 0;

	size_t nLength = nPrefix;

	if (pProgram)
	{
		const int nWritten = _snprintf_s(szOut + nLength, sizeof(szOut) - nLength, _TRUNCATE, " %s %s ", pProgram->name, pProgram->fingerprint);

		if (nWritten < 0)
			return 0;

		nLength += nWritten;
		const size_t nStateHexBytes = (static_cast<size_t>(pProgram->slots) + MOVEMENT_NATIVE_STATE_COUNT) * MESSAGE_HEX_WORD;

		if (nLength + nStateHexBytes >= sizeof(szOut))
			return 0;

		constexpr char DIGITS[] = "0123456789abcdef";

		const auto appendWord = [&](const uint32 nWord)
		{
			for (unsigned nNibble = 0; nNibble != MESSAGE_HEX_WORD; ++nNibble)
				szOut[nLength++] = DIGITS[(nWord >> (28 - nNibble * 4)) & 15];
		};

		for (unsigned i = 0; i < pProgram->slots; ++i)
			appendWord(state[i]);

		for (unsigned i = 0; i < MOVEMENT_NATIVE_STATE_COUNT; ++i)
			appendWord(state[MOVEMENT_NATIVE_STATE_FIRST + i]);
	}

	szOut[nLength] = '\0';
	return nLength;
}
