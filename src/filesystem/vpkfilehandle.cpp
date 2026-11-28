//===========================================================================//
//
// Purpose: File handle the game's filesystem gets for a file read from a
//          Respawn VPK archive.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/vpkfilehandle.h"

// Sector size the game's handle for packed files reports: reads need no
// alignment.
constexpr int VPK_HANDLE_SECTOR_SIZE = 1;

CVPKFileHandle::CVPKFileHandle(std::unique_ptr<CPackedStoreFile> pFile, const int nType)
	: m_pFile(std::move(pFile))
	, m_nType(nType)
{
}

int CVPKFileHandle::GetSectorSize()
{
	return VPK_HANDLE_SECTOR_SIZE;
}

bool CVPKFileHandle::IsOK()
{
	AcquireSRWLockShared(&m_Lock);
	const bool bOk = m_pFile->IsOk();
	ReleaseSRWLockShared(&m_Lock);

	return bOk;
}

void CVPKFileHandle::Flush()
{
}

void CVPKFileHandle::SetBufferSize(int /*nBytes*/)
{
}

int64 CVPKFileHandle::Read(void* pBuffer, int64 nDestSize, int64 nLength)
{
	if (nDestSize >= 0 && nDestSize < nLength)
		nLength = nDestSize;

	AcquireSRWLockExclusive(&m_Lock);
	const int64 nRead = m_pFile->Read(pBuffer, nLength);
	ReleaseSRWLockExclusive(&m_Lock);

	return nRead;
}

int64 CVPKFileHandle::Write(const void* /*pBuffer*/, int64 /*nLength*/)
{
	return 0;
}

int64 CVPKFileHandle::Seek(int64 nOffset, int64 nWhence)
{
	AcquireSRWLockExclusive(&m_Lock);
	m_pFile->Seek(nOffset, static_cast<int>(nWhence));
	ReleaseSRWLockExclusive(&m_Lock);

	return 0;
}

int64 CVPKFileHandle::Tell()
{
	AcquireSRWLockShared(&m_Lock);
	const int64 nPosition = static_cast<int64>(m_pFile->Tell());
	ReleaseSRWLockShared(&m_Lock);

	return nPosition;
}

int64 CVPKFileHandle::Size()
{
	return static_cast<int64>(m_pFile->Size());
}

int64 CVPKFileHandle::AbsoluteBaseOffset()
{
	return 0;
}

bool CVPKFileHandle::EndOfFile()
{
	AcquireSRWLockShared(&m_Lock);
	const bool bEndOfFile = m_pFile->EndOfFile();
	ReleaseSRWLockShared(&m_Lock);

	return bEndOfFile;
}

void* CVPKFileHandle::GetPackFileHandle()
{
	return nullptr;
}

void CVPKFileHandle::SetPackFileHandle(void* /*pPackFileHandle*/)
{
}

int64 CVPKFileHandle::GetLength()
{
	return static_cast<int64>(m_pFile->Size());
}

void CVPKFileHandle::SetLength(int64 /*nLength*/)
{
}

int CVPKFileHandle::GetType()
{
	return m_nType;
}

void CVPKFileHandle::SetType(int nType)
{
	m_nType = nType;
}
