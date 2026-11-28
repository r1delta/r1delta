//===========================================================================//
//
// Purpose: Read handle over a buffer the SDK holds in memory, for files the
//          filesystem serves that exist on no disk (converted Titanfall 2
//          files, addon preview pictures).
//
//===========================================================================//
#ifndef MEMORYFILEHANDLE_H
#define MEMORYFILEHANDLE_H

#include "tier0/platform.h"

#include "filesystem/ifilehandle.h"
#include "filesystem/filebytes.h"

#include <algorithm>
#include <memory>
#include <vector>

class CMemoryFileHandle final : public IFileHandle
{
public:
	CMemoryFileHandle(FileBytes_t pData, const int nType)
		: m_pData(std::move(pData))
		, m_nType(nType)
	{
	}

	virtual int GetSectorSize() override { return 1; }
	virtual bool IsOK() override { return true; }
	virtual void Flush() override { }
	virtual void SetBufferSize(int /*nBytes*/) override { }

	virtual int64 Read(void* pBuffer, int64 nDestSize, int64 nLength) override
	{
		if (nDestSize >= 0 && nDestSize < nLength)
			nLength = nDestSize;
		if (nLength <= 0)
			return 0;

		AcquireSRWLockExclusive(&m_Lock);
		const int64 nSize = static_cast<int64>(m_pData->size());
		const int64 nCount = (std::min)(nLength, (std::max)(nSize - m_nPosition, int64(0)));
		if (nCount > 0)
		{
			memcpy(pBuffer, m_pData->data() + m_nPosition, static_cast<size_t>(nCount));
			m_nPosition += nCount;
		}
		ReleaseSRWLockExclusive(&m_Lock);
		return nCount;
	}

	virtual int64 Write(const void* /*pBuffer*/, int64 /*nLength*/) override { return 0; }

	virtual int64 Seek(int64 nOffset, int64 nWhence) override
	{
		AcquireSRWLockExclusive(&m_Lock);
		const int64 nSize = static_cast<int64>(m_pData->size());
		int64 nBase = 0;
		if (nWhence == SEEK_CUR)
			nBase = m_nPosition;
		else if (nWhence == SEEK_END)
			nBase = nSize;
		m_nPosition = std::clamp(nBase + nOffset, int64(0), nSize);
		ReleaseSRWLockExclusive(&m_Lock);
		return 0;
	}

	virtual int64 Tell() override
	{
		AcquireSRWLockShared(&m_Lock);
		const int64 nPosition = m_nPosition;
		ReleaseSRWLockShared(&m_Lock);
		return nPosition;
	}

	virtual int64 Size() override { return static_cast<int64>(m_pData->size()); }
	virtual int64 AbsoluteBaseOffset() override { return 0; }

	virtual bool EndOfFile() override
	{
		AcquireSRWLockShared(&m_Lock);
		const bool bEnd = m_nPosition >= static_cast<int64>(m_pData->size());
		ReleaseSRWLockShared(&m_Lock);
		return bEnd;
	}

	virtual void* GetPackFileHandle() override { return nullptr; }
	virtual void SetPackFileHandle(void* /*pPackFileHandle*/) override { }
	virtual int64 GetLength() override { return static_cast<int64>(m_pData->size()); }
	virtual void SetLength(int64 /*nLength*/) override { }
	virtual int GetType() override { return m_nType; }
	virtual void SetType(int nType) override { m_nType = nType; }

private:
	SRWLOCK m_Lock = SRWLOCK_INIT;
	FileBytes_t m_pData;
	int64 m_nPosition = 0;
	int m_nType;
};

#endif // MEMORYFILEHANDLE_H
