//=============================================================================//
//
// Purpose: Bounded SDK wire-bit span, not a native bf_read layout or dispatch mirror.
//
//=============================================================================//
#pragma once
#include "tier0/platform.h"
#include "tier1/bitbuf.h"

//
// Purpose: Bit reader over a byte buffer with the engine's bit order
//          (bf_read: LSB first), for the input hardening guards that
//          pre-read a net message before the engine parses it.
//
// Engine free (no hooks, no engine state) so tests/security can compile the
// guards' decision functions. Reading past the end sets the overflow flag
// and returns zero bits, as bf_read does.
//

constexpr int SEC_BITS_PER_BYTE = 8;
constexpr int SEC_MAX_UBITS = 32;

class CSecBitReader
{
public:
	// Reads bits [nStartBit, nEndBit) of 'pData' ('nEndBit' <= 8 * bytes).
	CSecBitReader(const uint8* const pData, const size_t nEndBit, const size_t nStartBit = 0)
		: m_pData(pData), m_nEndBit(nEndBit), m_nCurBit(nStartBit), m_bOverflow(nStartBit > nEndBit) { }

	// Non-consuming, unpadded view of the native reader's remaining logical bits.
	explicit CSecBitReader(const bf_read& buffer, const size_t nMaxBits = SIZE_MAX)
		: m_pData(buffer.GetBasePointer()), m_nEndBit(0),
		  m_nCurBit(static_cast<size_t>(buffer.GetNumBitsRead())), m_bOverflow(false)
	{
		const intp nBitsLeft = buffer.GetNumBitsLeft();
		const size_t nRemaining = m_pData && nBitsLeft > 0 ? static_cast<size_t>(nBitsLeft) : 0;
		m_nEndBit = m_nCurBit + (nMaxBits < nRemaining ? nMaxBits : nRemaining);
	}

	bool ReadBit(void)
	{
		if (m_nCurBit >= m_nEndBit)
		{
			m_bOverflow = true;
			return false;
		}

		const bool bBit = ((m_pData[m_nCurBit / SEC_BITS_PER_BYTE] >> (m_nCurBit % SEC_BITS_PER_BYTE)) & 1) != 0;
		m_nCurBit++;
		return bBit;
	}

	// Unsigned value of 'nBits' bits (0..32).
	uint32 ReadUBits(const int nBits)
	{
		uint32 nValue = 0;
		for (int i = 0; i < nBits && i < SEC_MAX_UBITS; i++)
		{
			if (ReadBit())
				nValue |= 1u << i;
		}

		return m_bOverflow ? 0 : nValue;
	}

	// Skips 'nBits'; overflows when fewer remain.
	void SkipBits(const size_t nBits)
	{
		if (nBits > GetNumBitsLeft())
		{
			m_nCurBit = m_nEndBit;
			m_bOverflow = true;
			return;
		}

		m_nCurBit += nBits;
	}

	// Skips a NUL-terminated string as bf_read::ReadString consumes it (every
	// byte up to and including the NUL, whatever the destination size).
	void SkipString(void)
	{
		while (!m_bOverflow)
		{
			if (ReadUBits(SEC_BITS_PER_BYTE) == 0)
				break;
		}
	}

	bool IsOverflowed(void) const { return m_bOverflow; }
	size_t GetNumBitsRead(void) const { return m_nCurBit; }
	size_t GetNumBitsLeft(void) const { return m_nCurBit < m_nEndBit ? m_nEndBit - m_nCurBit : 0; }

private:
	const uint8* m_pData;
	size_t m_nEndBit;
	size_t m_nCurBit;
	bool m_bOverflow;
};
