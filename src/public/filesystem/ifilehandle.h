//===========================================================================//
//
// Purpose: The file handle interface of the game's filesystem. A
//          'FileHandle_t' is a pointer to an object with this vtable; the
//          filesystem's handle functions (Read, Seek, Tell, Size, Close, ...)
//          dispatch through it, so an implementation defined outside the
//          filesystem module works wherever the game's own handles do.
//
// Reconstructed from 'filesystem_stdio.dll' (vtables of 'TFOFileHandle' and
// 'CFileHandle'); see docs/re/filesystem.md.
//
//===========================================================================//
#ifndef IFILEHANDLE_H
#define IFILEHANDLE_H

#include "tier0/platform.h"

// Values of IFileHandle::GetType.
enum FileType_t : int
{
	FT_NORMAL = 0,
	FT_PACK_BINARY,
	// ReadLine drops carriage returns of handles of this type.
	FT_PACK_TEXT,
};

class IFileHandle
{
public:
	// The filesystem's Close calls the deleting destructor.
	virtual ~IFileHandle() = default;

	virtual int GetSectorSize() = 0;
	virtual bool IsOK() = 0;
	virtual void Flush() = 0;
	virtual void SetBufferSize(int nBytes) = 0;

	// 'nDestSize' is the capacity of the buffer, or -1 when the caller did
	// not bound it. Returns the bytes read.
	virtual int64 Read(void* pBuffer, int64 nDestSize, int64 nLength) = 0;
	virtual int64 Write(const void* pBuffer, int64 nLength) = 0;

	// 'nWhence' is SEEK_SET, SEEK_CUR or SEEK_END. Returns 0.
	virtual int64 Seek(int64 nOffset, int64 nWhence) = 0;
	virtual int64 Tell() = 0;
	virtual int64 Size() = 0;

	// Offset of the file inside the container it is read from.
	virtual int64 AbsoluteBaseOffset() = 0;
	virtual bool EndOfFile() = 0;

	// The zip pack file handle of files inside a map's embedded pack.
	virtual void* GetPackFileHandle() = 0;
	virtual void SetPackFileHandle(void* pPackFileHandle) = 0;

	virtual int64 GetLength() = 0;
	virtual void SetLength(int64 nLength) = 0;
	virtual int GetType() = 0;
	virtual void SetType(int nType) = 0;
};

#endif // IFILEHANDLE_H
