//===========================================================================//
//
// Purpose: The bit reader the client hands to its user message handlers
//          (the client's bf_read, Source's CBitRead), as the TFO client lays
//          it out. Named apart from the engine's bf_read reconstruction
//          (game/shared/persistentdata_netmsg.h). The dispatcher
//          (CUserMessages::DispatchUserMessage) passes each handler its own
//          copy, so a handler reads it without affecting the others.
//
//===========================================================================//
#ifndef USERMESSAGE_BITBUF_H
#define USERMESSAGE_BITBUF_H
#include "tier0/platform.h"

class CUserMessageReader
{
public:
	unsigned int ReadUBitLong(const int nNumBits);
	bool ReadOneBit(void) { return ReadUBitLong(1) != 0; }
	int ReadByte(void) { return static_cast<int>(ReadUBitLong(8)); }

	// Reads a null terminated string into 'pStr'. False when the message ran
	// out or the string did not fit; the string is truncated then.
	bool ReadString(char* const pStr, const int nMaxLen);

	bool IsOverflowed(void) const { return m_bOverflow; }

private:
	void GrabNextDWord(const bool bOverflowImmediately);
	void FetchNext(void);

	static unsigned int BitMask(const int nNumBits)
	{
		return nNumBits >= 32 ? 0xFFFFFFFFu : (1u << nNumBits) - 1u;
	}

	const char*      m_pDebugName;  //0x0000
	bool             m_bOverflow;   //0x0008
	char             m_Unknown[0x17];
	uint32         m_nInBufWord;  //0x0020
	int              m_nBitsAvail;  //0x0024
	const uint32*  m_pDataIn;     //0x0028
	const uint32*  m_pBufferEnd;  //0x0030
	const uint32*  m_pData;       //0x0038
};
static_assert(sizeof(CUserMessageReader) == 0x40);

//-----------------------------------------------------------------------------
// Purpose: loads the next 32 bits; past the end the reader overflows
//-----------------------------------------------------------------------------
inline void CUserMessageReader::GrabNextDWord(const bool bOverflowImmediately)
{
	if (m_pDataIn == m_pBufferEnd)
	{
		// The next read runs out of words.
		m_nBitsAvail = 1;
		m_nInBufWord = 0;
		m_pDataIn++;

		if (bOverflowImmediately)
			m_bOverflow = true;
	}
	else if (m_pDataIn > m_pBufferEnd)
	{
		m_bOverflow = true;
		m_nInBufWord = 0;
	}
	else
	{
		m_nInBufWord = *(m_pDataIn++);
	}
}

inline void CUserMessageReader::FetchNext(void)
{
	m_nBitsAvail = 32;
	GrabNextDWord(false);
}

//-----------------------------------------------------------------------------
// Purpose: reads 1 to 32 bits as an unsigned value
//-----------------------------------------------------------------------------
inline unsigned int CUserMessageReader::ReadUBitLong(const int nNumBits)
{
	if (m_nBitsAvail >= nNumBits)
	{
		const unsigned int nRet = m_nInBufWord & BitMask(nNumBits);
		m_nBitsAvail -= nNumBits;

		if (m_nBitsAvail)
			m_nInBufWord >>= nNumBits;
		else
			FetchNext();

		return nRet;
	}

	// Merge in the next word.
	const int nAdjustedBits = nNumBits - m_nBitsAvail;
	unsigned int nRet = m_nInBufWord;

	GrabNextDWord(true);

	if (m_bOverflow)
		return 0;

	nRet |= (m_nInBufWord & BitMask(nAdjustedBits)) << m_nBitsAvail;
	m_nBitsAvail = 32 - nAdjustedBits;
	m_nInBufWord >>= nAdjustedBits;

	return nRet;
}

inline bool CUserMessageReader::ReadString(char* const pStr, const int nMaxLen)
{
	bool bTooSmall = false;
	int nChar = 0;

	for (;;)
	{
		const char c = static_cast<char>(ReadUBitLong(8));

		if (c == '\0')
			break;

		if (nChar < nMaxLen - 1)
			pStr[nChar++] = c;
		else
			bTooSmall = true;
	}

	pStr[nChar] = '\0';
	return !m_bOverflow && !bTooSmall;
}

#endif // USERMESSAGE_BITBUF_H
