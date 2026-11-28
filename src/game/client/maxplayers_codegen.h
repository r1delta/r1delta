//=============================================================================//
//
// Purpose: Compile-time byte strings for the client.dll 64-player patches:
//          parses the checked original bytes and assembles the replacement
//          bytes from the layout constants, so a static_assert can compare
//          them with docs/re/limits.md.
//
//=============================================================================//
#ifndef MAXPLAYERS_CODEGEN_H
#define MAXPLAYERS_CODEGEN_H
#include "tier0/platform.h"

// Longest instruction sequence any client.dll 64-player site replaces.
constexpr size_t MAXPLAYERS_SITE_MAX_BYTES = 64;

//-----------------------------------------------------------------------------
// Purpose: a fixed-capacity byte string that can be built in constexpr
//          context; 'bValid' is cleared by any value that does not fit its
//          encoding
//-----------------------------------------------------------------------------
struct MaxPlayersBytes_t
{
	uint8 data[MAXPLAYERS_SITE_MAX_BYTES] = {};
	size_t size = 0;
	bool bValid = true;

	constexpr void Emit(const uint8 nByte)
	{
		if (size >= MAXPLAYERS_SITE_MAX_BYTES)
		{
			bValid = false;
			return;
		}
		data[size++] = nByte;
	}

	constexpr void Emit(std::initializer_list<uint8> bytes)
	{
		for (const uint8 nByte : bytes)
			Emit(nByte);
	}

	// Little-endian value of 'nWidth' bytes (1: sign-extended imm8/rel8,
	// 4: imm32/disp32) at 'nOffset'.
	constexpr void Store(const size_t nOffset, const size_t nWidth, const int64 nValue)
	{
		if (nOffset + nWidth > size || (nWidth != 1 && nWidth != 4))
		{
			bValid = false;
			return;
		}

		const int64 nMin = nWidth == 1 ? INT8_MIN : INT32_MIN;
		const int64 nMax = nWidth == 1 ? INT8_MAX : INT32_MAX;

		if (nValue < nMin || nValue > nMax)
		{
			bValid = false;
			return;
		}

		const uint64 nBits = static_cast<uint64>(nValue);
		for (size_t i = 0; i < nWidth; i++)
			data[nOffset + i] = static_cast<uint8>(nBits >> (i * 8));
	}

	constexpr void EmitValue(const size_t nWidth, const int64 nValue)
	{
		const size_t nOffset = size;
		for (size_t i = 0; i < nWidth; i++)
			Emit(0);
		Store(nOffset, nWidth, nValue);
	}

	constexpr bool operator==(const MaxPlayersBytes_t& other) const
	{
		if (size != other.size || bValid != other.bValid)
			return false;

		for (size_t i = 0; i < size; i++)
		{
			if (data[i] != other.data[i])
				return false;
		}
		return true;
	}
};

//-----------------------------------------------------------------------------
// Purpose: parses "4C 8D 0D 7F" (hex byte pairs separated by spaces)
//-----------------------------------------------------------------------------
constexpr int MaxPlayers_HexDigit(const char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

constexpr MaxPlayersBytes_t MaxPlayers_ParseHex(const char* const pszHex)
{
	MaxPlayersBytes_t bytes;

	for (const char* p = pszHex; *p; )
	{
		if (*p == ' ')
		{
			p++;
			continue;
		}

		const int nHigh = MaxPlayers_HexDigit(p[0]);
		const int nLow = nHigh < 0 ? -1 : MaxPlayers_HexDigit(p[1]);

		if (nLow < 0)
		{
			bytes.bValid = false;
			return bytes;
		}

		bytes.Emit(static_cast<uint8>((nHigh << 4) | nLow));
		p += 2;
	}

	return bytes;
}

// Displacement of a rel8/rel32/RIP-relative operand: target minus the
// address of the next instruction.
constexpr int64 MaxPlayers_RelativeTo(const QWORD nTargetRVA, const QWORD nNextInstructionRVA)
{
	return static_cast<int64>(nTargetRVA) - static_cast<int64>(nNextInstructionRVA);
}

#endif // MAXPLAYERS_CODEGEN_H
