//===========================================================================//
//
// Purpose: File handle the game's filesystem gets for a file read from a
//          Respawn VPK archive.
//
//===========================================================================//
#ifndef VPKFILEHANDLE_H
#define VPKFILEHANDLE_H

#include "tier0/platform.h"

#include "filesystem/ifilehandle.h"
#include "vpklib/packedstore.h"

class CVPKFileHandle final : public IFileHandle
{
public:
	CVPKFileHandle(std::unique_ptr<CPackedStoreFile> pFile, const int nType);
	virtual ~CVPKFileHandle() override = default;

	virtual int GetSectorSize() override;
	virtual bool IsOK() override;
	virtual void Flush() override;
	virtual void SetBufferSize(int nBytes) override;
	virtual int64 Read(void* pBuffer, int64 nDestSize, int64 nLength) override;
	virtual int64 Write(const void* pBuffer, int64 nLength) override;
	virtual int64 Seek(int64 nOffset, int64 nWhence) override;
	virtual int64 Tell() override;
	virtual int64 Size() override;
	virtual int64 AbsoluteBaseOffset() override;
	virtual bool EndOfFile() override;
	virtual void* GetPackFileHandle() override;
	virtual void SetPackFileHandle(void* pPackFileHandle) override;
	virtual int64 GetLength() override;
	virtual void SetLength(int64 nLength) override;
	virtual int GetType() override;
	virtual void SetType(int nType) override;

private:
	// The game's own handles for packed files serialize their operations.
	SRWLOCK m_Lock = SRWLOCK_INIT;
	std::unique_ptr<CPackedStoreFile> m_pFile;
	int m_nType;
};

#endif // VPKFILEHANDLE_H
