//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//===========================================================================//

#ifndef FILESYSTEM_H
#define FILESYSTEM_H
#pragma once

#include <limits.h>

#include "tier0/threadtools.h"
#include "tier0/memalloc.h"
#include "tier1/interface.h"
#include "tier1/utlsymbol.h"
#include "tier1/utlstring.h"
#include "appframework/IAppSystem.h"
#include "tier1/checksum_crc.h"
#include "tier1/checksum_md5.h"
#include "tier1/refcount.h"

#ifdef _WIN32
#pragma once
#endif

//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------

class CUtlBuffer;
class KeyValues;
class IFileList;
class IThreadPool;
class CMemoryFileBacking;
class IFileHandle;
class CUtlString;
struct FileSystemStdioHandle_t;
struct FileSystemStdioOpenState_t;
struct IFileSystemTFO;
typedef void * FileNameHandle_t;
typedef void (*FileSystemExtendedLoggingFunc_t)( const char *fileName, const char *accessType, const char *pathID );

typedef void * FileHandle_t;
typedef void * FileCacheHandle_t;
typedef int64 FileFindHandle_t;
static_assert(sizeof(FileFindHandle_t) == 8);
typedef void (*FileSystemLoggingFunc_t)( const char *fileName, const char *accessType );
typedef int WaitForResourcesHandle_t;

#ifdef _X360
typedef void* HANDLE;
#endif

#define USE_CRC_FILE_TRACKING 0

// Turn on some extra pure server debug spew in certain builds.
// WARNING: This spew can be used by hackers to locate places to hack
// the code to bypas sv_pure!  Be careful!
#if defined( _DEBUG ) || defined( STAGING_ONLY )
	#define PURE_SERVER_DEBUG_SPEW
#endif

/// How strict will the pure server be for a particular set of files
enum EPureServerFileClass
{
	ePureServerFileClass_Unknown = -1, // dummy debugging value
	ePureServerFileClass_Any = 0,
	ePureServerFileClass_AnyTrusted,
	ePureServerFileClass_CheckHash,
};

class IPureServerWhitelist
{
public:

	// Reference counting
	virtual void AddRef() = 0;
	virtual void Release() = 0;

	// What should we do with a particular file?
	virtual EPureServerFileClass GetFileClass( const char *pszFilename ) = 0;

	// Access list of trusted keys which we will allow to set trusted content
	virtual int GetTrustedKeyCount() const = 0;
	virtual const byte *GetTrustedKey( int iKeyIndex, int *nKeySize ) const = 0;
};

//-----------------------------------------------------------------------------
// Enums used by the interface
//-----------------------------------------------------------------------------

#define FILESYSTEM_MAX_SEARCH_PATHS 128

enum FileSystemSeek_t
{
	FILESYSTEM_SEEK_HEAD	= SEEK_SET,
	FILESYSTEM_SEEK_CURRENT = SEEK_CUR,
	FILESYSTEM_SEEK_TAIL	= SEEK_END,
};

enum
{
	FILESYSTEM_INVALID_FIND_HANDLE = -1
};

enum FileWarningLevel_t
{
	// A problem!
	FILESYSTEM_WARNING = -1,

	// Don't print anything
	FILESYSTEM_WARNING_QUIET = 0,

	// On shutdown, report names of files left unclosed
	FILESYSTEM_WARNING_REPORTUNCLOSED,

	// Report number of times a file was opened, closed
	FILESYSTEM_WARNING_REPORTUSAGE,

	// Report all open/close events to console ( !slow! )
	FILESYSTEM_WARNING_REPORTALLACCESSES,

	// Report all open/close/read events to the console ( !slower! )
	FILESYSTEM_WARNING_REPORTALLACCESSES_READ,

	// Report all open/close/read/write events to the console ( !slower! )
	FILESYSTEM_WARNING_REPORTALLACCESSES_READWRITE,

	// Report all open/close/read/write events and all async I/O file events to the console ( !slower(est)! )
	FILESYSTEM_WARNING_REPORTALLACCESSES_ASYNC,

};

// search path filtering
enum PathTypeFilter_t
{
	FILTER_NONE        = 0,	// no filtering, all search path types match
	FILTER_CULLPACK    = 1,	// pack based search paths are culled (maps and zips)
	FILTER_CULLNONPACK = 2,	// non-pack based search paths are culled
};

// search path querying (bit flags)
enum
{
	PATH_IS_NORMAL      = 0x00, // normal path, not pack based
	PATH_IS_PACKFILE    = 0x01, // path is a pack file
	PATH_IS_MAPPACKFILE = 0x02, // path is a map pack file
	PATH_IS_REMOTE		= 0x04, // path is the remote filesystem
};
typedef uint32 PathTypeQuery_t;

#define IS_PACKFILE( n ) ( n & ( PATH_IS_PACKFILE | PATH_IS_MAPPACKFILE ) )
#define IS_REMOTE( n )   ( n & PATH_IS_REMOTE )

enum DVDMode_t
{
	DVDMODE_OFF    = 0, // not using dvd
	DVDMODE_STRICT = 1, // dvd device only
	DVDMODE_DEV    = 2, // dev mode, mutiple devices ok
};

// In non-retail builds, enable the file blocking access tracking stuff...
#if defined( TRACK_BLOCKING_IO )
enum FileBlockingWarning_t
{
	// Report how long synchronous i/o took to complete
	FILESYSTEM_BLOCKING_SYNCHRONOUS = 0,
	// Report how long async i/o took to complete if AsyncFileFinished caused it to load via "blocking" i/o
	FILESYSTEM_BLOCKING_ASYNCHRONOUS_BLOCK,
	// Report how long async i/o took to complete
	FILESYSTEM_BLOCKING_ASYNCHRONOUS,
	// Report how long the async "callback" took
	FILESYSTEM_BLOCKING_CALLBACKTIMING,

	FILESYSTEM_BLOCKING_NUMBINS,
};

#pragma pack(1)
class FileBlockingItem
{
public:
	enum
	{
		FB_ACCESS_OPEN = 1,
		FB_ACCESS_CLOSE = 2,
		FB_ACCESS_READ = 3,
		FB_ACCESS_WRITE = 4,
		FB_ACCESS_APPEND = 5,
		FB_ACCESS_SIZE = 6
	};

	FileBlockingItem() :
		m_ItemType( (FileBlockingWarning_t)0 ),
		m_flElapsed( 0.0f ),
		m_nAccessType( 0 )
	{
		SetFileName( NULL );
	}

	FileBlockingItem( int type, char const *filename, float elapsed, int accessType ) :
		m_ItemType( (FileBlockingWarning_t)type ),
		m_flElapsed( elapsed ),
		m_nAccessType( accessType )
	{
		SetFileName( filename );
	}

	void SetFileName( char const *filename )
	{
		if ( !filename )
		{
			m_szFilename[ 0 ] = 0;
			return;
		}

		int len = Q_strlen( filename );
		if ( len >= sizeof( m_szFilename ) )
		{
			Q_strncpy( m_szFilename, &filename[ len - sizeof( m_szFilename ) + 1 ], sizeof( m_szFilename ) );
		}
		else
		{
			Q_strncpy( m_szFilename, filename, sizeof( m_szFilename ) );
		}
	}

	char const *GetFileName() const
	{
		return m_szFilename;
	}

	FileBlockingWarning_t	m_ItemType;
	float					m_flElapsed;
	byte					m_nAccessType;
private:

	char					m_szFilename[ 32 ];
};
#pragma pack()

class IBlockingFileItemList
{
public:
	
	// You can't call any of the below calls without locking first
	virtual void	LockMutex() = 0;
	virtual void	UnlockMutex() = 0;

	virtual int		First() const = 0;
	virtual int		Next( int i ) const = 0;
	virtual int		InvalidIndex() const = 0;

	virtual const	FileBlockingItem& Get( int index ) const = 0;

	virtual void	Reset() = 0;
};

#endif // TRACK_BLOCKING_IO

enum FilesystemMountRetval_t
{
	FILESYSTEM_MOUNT_OK = 0,
	FILESYSTEM_MOUNT_FAILED,
};

enum SearchPathAdd_t
{
	PATH_ADD_TO_HEAD,		// First path searched
	PATH_ADD_TO_TAIL,		// Last path searched
};

enum FilesystemOpenExFlags_t
{
	FSOPEN_UNBUFFERED		= (1 << 0),
	FSOPEN_FORCE_TRACK_CRC	= (1 << 1),		// This makes it calculate a CRC for the file (if the file came from disk) regardless 
											// of the IFileList passed to RegisterFileWhitelist.
	FSOPEN_NEVERINPACK	    = (1 << 2),		// 360 only, hint to FS that file is not allowed to be in pack file
};

#define FILESYSTEM_INVALID_HANDLE	( FileHandle_t )0

//-----------------------------------------------------------------------------
// Structures used by the interface
//-----------------------------------------------------------------------------

struct FileSystemStatistics
{
	CInterlockedUInt	nReads,		
						nWrites,		
						nBytesRead,
						nBytesWritten,
						nSeeks;
};

//-----------------------------------------------------------------------------
// File system allocation functions. Client must free on failure
//-----------------------------------------------------------------------------
typedef void *(*FSAllocFunc_t)( const char *pszFilename, uint64 nBytes );


//-----------------------------------------------------------------------------
// Used to display dirty disk error functions
//-----------------------------------------------------------------------------
typedef void (*FSDirtyDiskReportFunc_t)();


//-----------------------------------------------------------------------------
// Asynchronous support types
//-----------------------------------------------------------------------------
DECLARE_POINTER_HANDLE(FSAsyncControl_t);
DECLARE_POINTER_HANDLE(FSAsyncFile_t);
const FSAsyncFile_t FS_INVALID_ASYNC_FILE = (FSAsyncFile_t)(0x0000ffff);


//---------------------------------------------------------
// Async file status
//---------------------------------------------------------
enum FSAsyncStatus_t
{
	FSASYNC_ERR_NOT_MINE     = -8,	// Filename not part of the specified file system, try a different one.  (Used internally to find the right filesystem)
	FSASYNC_ERR_RETRY_LATER  = -7,	// Failure for a reason that might be temporary.  You might retry, but not immediately.  (E.g. Network problems)
	FSASYNC_ERR_ALIGNMENT    = -6,	// read parameters invalid for unbuffered IO
	FSASYNC_ERR_FAILURE      = -5,	// hard subsystem failure
	FSASYNC_ERR_READING      = -4,	// read error on file
	FSASYNC_ERR_NOMEMORY     = -3,	// out of memory for file read
	FSASYNC_ERR_UNKNOWNID    = -2,	// caller's provided id is not recognized
	FSASYNC_ERR_FILEOPEN     = -1,	// filename could not be opened (bad path, not exist, etc)
	FSASYNC_OK               = 0,	// operation is successful
	FSASYNC_STATUS_PENDING,			// file is properly queued, waiting for service
	FSASYNC_STATUS_INPROGRESS,		// file is being accessed
	FSASYNC_STATUS_ABORTED,			// file was aborted by caller
	FSASYNC_STATUS_UNSERVICED,		// file is not yet queued
};

//---------------------------------------------------------
// Async request flags
//---------------------------------------------------------
enum FSAsyncFlags_t
{
	FSASYNC_FLAGS_ALLOCNOFREE		= ( 1 << 0 ),	// do the allocation for dataPtr, but don't free
	FSASYNC_FLAGS_FREEDATAPTR		= ( 1 << 1 ),	// free the memory for the dataPtr post callback
	FSASYNC_FLAGS_SYNC				= ( 1 << 2 ),	// Actually perform the operation synchronously. Used to simplify client code paths
	FSASYNC_FLAGS_NULLTERMINATE		= ( 1 << 3 ),	// allocate an extra byte and null terminate the buffer read in
};

//---------------------------------------------------------
// Return value for CheckFileCRC.
//---------------------------------------------------------
enum EFileCRCStatus
{
	k_eFileCRCStatus_CantOpenFile,		// We don't have this file. 
	k_eFileCRCStatus_GotCRC,
	k_eFileCRCStatus_FileInVPK
};

// Used in CacheFileCRCs.
enum ECacheCRCType
{
	k_eCacheCRCType_SingleFile,
	k_eCacheCRCType_Directory,
	k_eCacheCRCType_Directory_Recursive
};

//---------------------------------------------------------
// Optional completion callback for each async file serviced (or failed)
// call is not reentrant, async i/o guaranteed suspended until return
// Note: If you change the signature of the callback, you will have to account for it in FileSystemV12 (toml [4/18/2005] )
//---------------------------------------------------------
struct FileAsyncRequest_t;
typedef void (*FSAsyncCallbackFunc_t)(const FileAsyncRequest_t &request, int64 nNativePosition, int64 nBytesRead, FSAsyncStatus_t err, int64 nUnknown);
struct FileAsyncChunk_t
{
	void *m_pData;
	int m_nBytes;
	int m_nFirstFrame;
	int m_nEndFrame;
};
struct FileAsyncChunkList_t
{
	FileAsyncChunk_t *m_pBegin;
	FileAsyncChunk_t *m_pEnd;
	FileAsyncChunk_t *m_pCapacity;
};
typedef void (*FSAsyncDecodedCallbackFunc_t)(const FileAsyncRequest_t &request, FileAsyncChunkList_t *pChunks, FSAsyncStatus_t err);
static_assert(sizeof(FileAsyncChunk_t) == 24);
static_assert(sizeof(FileAsyncChunkList_t) == 3 * sizeof(void *));

//---------------------------------------------------------
// Description of an async request
//---------------------------------------------------------
struct FileAsyncRequest_t
{
	FileAsyncRequest_t()	{ memset( this, 0, sizeof(*this) ); hSpecificAsyncFile = FS_INVALID_ASYNC_FILE;	}
	const char *			pszFilename;		// file system name
	void *					pData;				// optional, system will alloc/free if NULL
	int64					nOffset;			// optional initial seek_set, 0=beginning
	int64					nBytes;				// optional read clamp, -1=exist test, 0=full read
	int64					nChunkBytes;
	bool					bDecodeVorbis;
	FSAsyncDecodedCallbackFunc_t pfnDecodedCallback;
	FSAsyncCallbackFunc_t	pfnCallback;		// optional completion callback
	void *					pContext;			// caller's unique file identifier
	int						priority;			// inter list priority, 0=lowest
	unsigned				flags;				// behavior modifier
	const char *			pszPathID;			// path ID (NOTE: this field is here to remain binary compatible with release HL2 filesystem interface)
	FSAsyncFile_t			hSpecificAsyncFile; // Optional hint obtained using AsyncBeginRead()
	FSAllocFunc_t			pfnAlloc;			// custom allocator. can be null. not compatible with FSASYNC_FLAGS_FREEDATAPTR
};
static_assert(sizeof(FileAsyncRequest_t) == 0x68);
static_assert(offsetof(FileAsyncRequest_t, nOffset) == 0x10);
static_assert(offsetof(FileAsyncRequest_t, nBytes) == 0x18);
static_assert(offsetof(FileAsyncRequest_t, nChunkBytes) == 0x20);
static_assert(offsetof(FileAsyncRequest_t, bDecodeVorbis) == 0x28);
static_assert(offsetof(FileAsyncRequest_t, pfnDecodedCallback) == 0x30);
static_assert(offsetof(FileAsyncRequest_t, pfnCallback) == 0x38);
static_assert(offsetof(FileAsyncRequest_t, pContext) == 0x40);
static_assert(offsetof(FileAsyncRequest_t, priority) == 0x48);
static_assert(offsetof(FileAsyncRequest_t, flags) == 0x4c);
static_assert(offsetof(FileAsyncRequest_t, pszPathID) == 0x50);
static_assert(offsetof(FileAsyncRequest_t, hSpecificAsyncFile) == 0x58);
static_assert(offsetof(FileAsyncRequest_t, pfnAlloc) == 0x60);


struct FileHash_t 
{
	enum EFileHashType_t
	{
		k_EFileHashTypeUnknown			= 0,
		k_EFileHashTypeEntireFile		= 1,
		k_EFileHashTypeIncompleteFile	= 2,
	};
	FileHash_t()
	{
		m_eFileHashType = FileHash_t::k_EFileHashTypeUnknown;
		m_cbFileLen = 0;
		m_PackFileID = 0;
		m_nPackFileNumber = 0;
	}
	int m_eFileHashType;
	CRC32_t m_crcIOSequence;
	MD5Value_t m_md5contents;
	int m_cbFileLen;
	int m_PackFileID;
	int m_nPackFileNumber;

	bool operator==( const FileHash_t &src ) const
	{
		return m_crcIOSequence == src.m_crcIOSequence && 
			m_md5contents == src.m_md5contents && 
			m_eFileHashType == src.m_eFileHashType;
	}
	bool operator!=( const FileHash_t &src ) const
	{
		return m_crcIOSequence != src.m_crcIOSequence || 
			m_md5contents != src.m_md5contents || 
			m_eFileHashType != src.m_eFileHashType;
	}

};

class CUnverifiedFileHash
{
public:
	char m_PathID[MAX_PATH];
	char m_Filename[MAX_PATH];
	int m_nFileFraction;
	FileHash_t m_FileHash;
};

class CUnverifiedCRCFile
{
public:
	char m_PathID[MAX_PATH];
	char m_Filename[MAX_PATH];
	CRC32_t m_CRC;
};

class CUnverifiedMD5File
{
public:
	char m_PathID[MAX_PATH];
	char m_Filename[MAX_PATH];
	unsigned char bits[MD5_DIGEST_LENGTH];
};

// Spew flags for SetWhitelistSpewFlags (set with the fs_whitelist_spew_flags cvar).
// Update the comment for the fs_whitelist_spew_flags cvar if you change these.
#define WHITELIST_SPEW_WHILE_LOADING		0x0001	// list files as they are added to the CRC tracker
#define WHITELIST_SPEW_RELOAD_FILES			0x0002	// show files the filesystem is telling the engine to reload
#define WHITELIST_SPEW_DONT_RELOAD_FILES	0x0004	// show files the filesystem is NOT telling the engine to reload

//-----------------------------------------------------------------------------
// Interface to fetch a file asynchronously from any source.  This is used
// as a hook
//-----------------------------------------------------------------------------

abstract_class IAsyncFileFetch {
public:
	typedef void *Handle;

	/// Initiate a request.  Returns error status, or on success
	/// returns an opaque handle used to terminate the job
	///
	/// Should return FSASYNC_ERR_NOT_MINE if the filename isn't
	/// handled by this interface
	///
	/// The callback is required, and is the only mechanism to communicate
	/// status.  (No polling.)  The request is automatically destroyed anytime
	/// after the callback is executed.
	virtual FSAsyncStatus_t Start( const FileAsyncRequest_t &request, Handle *pOutHandle, IThreadPool *pThreadPool ) = 0;

	/// Attempt to complete any active work, returning status.  The callback WILL
	/// be executed (this is necessary in case we allocated the buffer).
	/// Afterwards, the request is automatically destroyed.
	virtual FSAsyncStatus_t FinishSynchronous( Handle hControl ) = 0;

	/// Terminate any active work and destroy all resources and bookkeeping info.
	/// The callback will NOT be executed.
	virtual FSAsyncStatus_t Abort( Handle hControl ) = 0;
};

// This interface is for VPK files to communicate with FileTracker
abstract_class IThreadedFileMD5Processor
{
public:
	virtual int				SubmitThreadedMD5Request( uint8 *pubBuffer, int cubBuffer, int PackFileID, int nPackFileNumber, int nPackFileFraction ) = 0;
	virtual bool			BlockUntilMD5RequestComplete( int iRequest, MD5Value_t *pMd5ValueOut ) = 0;
	virtual bool			IsMD5RequestComplete( int iRequest, MD5Value_t *pMd5ValueOut ) = 0;
};

//-----------------------------------------------------------------------------
// Base file system interface
//-----------------------------------------------------------------------------

// This is the minimal interface that can be implemented to provide access to
// a named set of files.
#define BASEFILESYSTEM_INTERFACE_VERSION		"VBaseFileSystem012"

class IBaseFileSystem
{
public:
	virtual int64 Read(void* pOutput, int64 nBytes, IFileHandle* file) = 0; // 0
	virtual int64 Write(const void* pInput, int64 nBytes, IFileHandle* file) = 0;
	virtual IFileHandle* Open(const char* pFileName, const char* pOptions, const char* pathID = nullptr, unsigned flags = 0) = 0;
	virtual void Close(IFileHandle* file) = 0;
	virtual void Seek(IFileHandle* file, int64 nPosition, FileSystemSeek_t seekType) = 0;
	virtual uint64 Tell(IFileHandle* file) = 0;
	// MSVC reverses the virtual Size overload group: filename=6, handle=7.
	virtual uint64 Size(IFileHandle* file) = 0;
	virtual int64 Size(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual void Flush(IFileHandle* file) = 0;
	virtual bool Precache(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual bool FileExists(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual bool IsFileWritable(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual bool SetFileWritable(const char* pFileName, bool bWritable, const char* pathID = nullptr) = 0;
	virtual long GetFileTime(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual bool ReadFile(const char* pFileName, const char* pathID, CUtlBuffer& buffer, int64 nMaxBytes = 0, int64 nStartingByte = 0, FSAllocFunc_t pfnAlloc = nullptr) = 0;
	virtual bool WriteFile(const char* pFileName, const char* pathID, CUtlBuffer& buffer) = 0;
	virtual bool UnzipFile(const char* pFileName, const char* pathID, const char* pDestination) = 0; // 16

	// Detour entries retain the adjusted native secondary receiver.
	static int64 Size(IBaseFileSystem* thisp, const char* pFileName, const char* pathID);
	static bool FileExists(IBaseFileSystem* thisp, const char* pFileName, const char* pathID);
protected:
	IBaseFileSystem() = delete;
	~IBaseFileSystem() = default;
};
static_assert(sizeof(IBaseFileSystem) == 8);


//-----------------------------------------------------------------------------
// Main file system interface
//-----------------------------------------------------------------------------

#define FILESYSTEM_INTERFACE_VERSION			"VFileSystem017"

// Complete VFileSystem017 primary contract. IAppSystem occupies slots 0-7.
// [INFERENCE] names identify TFO-only extensions.
// Declarations qualified "receiver-only behavioral subset" cover erased
// constant/no-op leaves. Their original argument lists are NOT known; their
// inferred semantic names do not establish original symbols/signatures.
class IFileSystem : public IAppSystem, public IBaseFileSystem
{
public:
	virtual bool IsSteam() const = 0; // 8
	virtual int MountSteamContent(int nExtraAppId = -1) = 0;
	virtual bool GetPackedFileSetPath(char* pDest, size_t nDestBytes) = 0; // [INFERENCE]
	virtual uint64 GetPackedFileSetMountState() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void AddSearchPath(const char* pPath, const char* pathID, int addType = 1) = 0;
	virtual bool RemoveSearchPath(const char* pPath, const char* pathID = nullptr) = 0;
	virtual void RemoveAllSearchPaths() = 0;
	virtual void RemoveSearchPaths(const char* pathID) = 0;
	virtual void MarkPathIDByRequestOnly(const char* pathID, bool bRequestOnly) = 0;
	virtual const char* RelativePathToFullPath(const char* pFileName, const char* pathID, char* pDest, size_t nMaxLen, int pathFilter = 0, int* pPathType = nullptr) = 0;
	virtual int64 GetSearchPath(const char* pathID, bool bGetPackFiles, char* pDest, int64 nMaxLen) = 0;
	virtual bool AddPackFile(const char* pFullPath, const char* pathID) = 0;
	virtual void RemoveFile(const char* pRelativePath, const char* pathID = nullptr) = 0; // 20
	virtual bool RenameFile(const char* pOldPath, const char* pNewPath, const char* pathID = nullptr) = 0;
	virtual void CreateDirHierarchy(const char* pPath, const char* pathID = nullptr) = 0;
	virtual bool IsDirectory(const char* pFileName, const char* pathID = nullptr) = 0;
	virtual int64 FileTimeToString(char* pDest, int64 nMaxChars, long fileTime) = 0;
	virtual void SetBufferSize(IFileHandle* file, uint64 nBytes) = 0;
	virtual bool IsOk(IFileHandle* file) = 0;
	virtual bool EndOfFile(IFileHandle* file) = 0;
	virtual char* ReadLine(char* pOutput, int64 nMaxChars, IFileHandle* file) = 0;
	virtual int64 FPrintf(IFileHandle* file, const char* pFormat, ...) = 0;
	virtual CSysModule* LoadModule(const char* pFileName, const char* pathID = nullptr, bool bValidatedDllOnly = true) = 0; // 30
	virtual void UnloadModule(CSysModule* pModule) = 0;
	virtual const char* FindFirst(const char* pWildCard, FileFindHandle_t* pHandle) = 0;
	virtual const char* FindNext(FileFindHandle_t handle) = 0;
	virtual bool FindIsDirectory(FileFindHandle_t handle) = 0;
	virtual void FindClose(FileFindHandle_t handle) = 0;
	virtual const char* FindFirstEx(const char* pWildCard, const char* pathID, FileFindHandle_t* pHandle) = 0;
	virtual void FindFileAbsoluteList(CUtlVector<CUtlString>& outPaths, const char* pWildCard, const char* pathID) = 0;
	virtual const char* GetLocalPath(const char* pFileName, char* pDest, int64 nMaxLen) = 0;
	virtual bool FullPathToRelativePath(const char* pFullPath, char* pDest, int64 nMaxLen) = 0;
	virtual bool GetCurrentDirectory(char* pDirectory, uint32 nMaxLen) = 0; // 40
	virtual FileNameHandle_t FindOrAddFileName(const char* pFileName) = 0;
	// TFO's filename handle is passed directly.
	virtual bool String(FileNameHandle_t handle, char* pDest, int64 nMaxLen) = 0;
	virtual FSAsyncStatus_t AsyncReadMultiple(const FileAsyncRequest_t* pRequests, int nRequests, FSAsyncControl_t* phControls = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncAppend(const char* pFileName, const void* pSrc, int64 nSrcBytes, bool bFreeMemory, FSAsyncControl_t* pControl = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncAppendFile(const char* pAppendToFile, const char* pAppendFromFile, FSAsyncControl_t* pControl = nullptr) = 0;
	virtual void AsyncFinishAll(int nToPriority = 0) = 0;
	virtual void AsyncFinishAllWrites() = 0;
	virtual FSAsyncStatus_t AsyncFlush() = 0;
	virtual bool AsyncSuspend() = 0;
	virtual bool AsyncResume() = 0; // 50
	virtual FSAsyncStatus_t AsyncBeginRead(const char* pFileName, FSAsyncFile_t* phFile) = 0;
	virtual FSAsyncStatus_t AsyncEndRead(FSAsyncFile_t hFile) = 0;
	virtual FSAsyncStatus_t AsyncFinish(FSAsyncControl_t hControl, bool bWait = true) = 0;
	virtual FSAsyncStatus_t AsyncGetResult(FSAsyncControl_t hControl, void** ppData, int64* pSize) = 0;
	virtual FSAsyncStatus_t AsyncAbort(FSAsyncControl_t hControl) = 0;
	virtual FSAsyncStatus_t AsyncStatus(FSAsyncControl_t hControl) = 0;
	virtual FSAsyncStatus_t AsyncSetPriority(FSAsyncControl_t hControl, int nPriority) = 0;
	virtual void AsyncAddRef(FSAsyncControl_t hControl) = 0;
	virtual void AsyncRelease(FSAsyncControl_t hControl) = 0;
	virtual int WaitForResources(const char* pResourceList) = 0; // 60
	virtual bool GetWaitForResourcesProgress(int handle, float* pProgress, bool* pComplete) = 0;
	virtual void CancelWaitForResources(int handle) = 0;
	virtual int HintResourceNeed(const char* pHintList, int nForgetEverything) = 0;
	virtual bool IsFileImmediatelyAvailable(const char* pFileName) = 0;
	virtual void GetLocalCopy(const char* pFileName) = 0;
	virtual void PrintOpenedFiles() = 0;
	virtual void PrintSearchPaths() = 0;
	virtual void SetWarningFunc(void (*pfnWarning)(const char*, ...)) = 0;
	virtual void SetWarningLevel(int level) = 0;
	virtual void AddLoggingFunc(FileSystemLoggingFunc_t pfnLog) = 0; // 70
	virtual void RemoveLoggingFunc(FileSystemLoggingFunc_t pfnLog) = 0;
	virtual void AddExtendedLoggingFunc(FileSystemExtendedLoggingFunc_t pfnLog) = 0; // [INFERENCE]
	virtual void RemoveExtendedLoggingFunc(FileSystemExtendedLoggingFunc_t pfnLog) = 0; // [INFERENCE]
	virtual void LogFileAccess(const char* pFileName, const char* pAccessType) = 0; // [INFERENCE]
	virtual const FileSystemStatistics* GetFilesystemStatistics() = 0;
	virtual IFileHandle* OpenEx(const char* pFileName, const char* pOptions, unsigned flags = 0, const char* pathID = nullptr, char** ppResolvedFileName = nullptr) = 0;
	virtual int64 ReadEx(void* pOutput, int64 nDestBytes, int64 nBytes, IFileHandle* file) = 0;
	virtual int64 ReadFileEx(const char* pFileName, const char* pathID, void** ppBuffer, bool bNullTerminate = false, bool bOptimalAlloc = false, int64 nMaxBytes = 0, int64 nStartingByte = 0, FSAllocFunc_t pfnAlloc = nullptr) = 0;
	virtual FileNameHandle_t FindFileName(const char* pFileName) = 0;
	virtual void SetupPreloadData() = 0; // 80
	virtual void DiscardPreloadData() = 0;
	// Unique names preserve target order without a compiler overload reorder.
	virtual bool LoadKeyValuesInto(KeyValues& head, int preloadType, const char* pFileName, const char* pathID = nullptr) = 0;
	virtual KeyValues* LoadKeyValues(int preloadType, const char* pFileName, const char* pathID = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncWrite(const char* pFileName, const void* pSrc, int64 nSrcBytes, bool bFreeMemory, bool bAppend = false, FSAsyncControl_t* pControl = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncWriteFile(const char* pFileName, const CUtlBuffer* pSrc, int64 nSrcBytes, bool bFreeMemory, bool bAppend = false, FSAsyncControl_t* pControl = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncReadMultipleCreditAlloc(const FileAsyncRequest_t* pRequests, int nRequests, const char* pCreditFile, int nCreditLine, FSAsyncControl_t* phControls = nullptr) = 0;
	virtual FSAsyncStatus_t AsyncReadMultipleWithRefCount(int nNativeOperation, bool bNativeFlag, int nNativeMode, void* pNativeData, void* pNativeContext, FSAsyncControl_t* pControl) = 0; // [INFERENCE]
	virtual bool GetFileTypeForFullPath(const char* pFullPath, wchar_t* pDest, size_t nDestBytes) = 0;
	virtual bool ReadToBuffer(IFileHandle* file, CUtlBuffer& buffer, int64 nMaxBytes = 0, FSAllocFunc_t pfnAlloc = nullptr) = 0;
	virtual bool GetOptimalIOConstraints(IFileHandle* file, uint64* pOffsetAlign, uint64* pSizeAlign, uint64* pBufferAlign) = 0; // 90
	virtual void* AllocOptimalReadBuffer(IFileHandle* file, uint64 nSize = 0, uint64 nOffset = 0) = 0;
	virtual void FreeOptimalReadBuffer(void* pBuffer) = 0;
	virtual bool IsDVDHosted() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsInstallAllowed() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void NotifyInstallComplete() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetInstallProgress() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsVPKCacheEnabled() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsVPKCacheReady() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void SetVPKCacheModeClient() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void SetVPKCacheModeServer() = 0; // 100 [INFERENCE] receiver-only behavioral subset
	virtual void ResetVPKCache() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsVPKCacheAvailable() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsFileCacheLoaded() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual int CreateFileCache() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetFileCacheSize() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetFileCacheReadSize() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual int FindFileCacheEntry() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetFileCacheBytesLoaded() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void DestroyFileCache() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void BeginMapAccess() = 0; // 110
	virtual void EndMapAccess() = 0;
	virtual uint64 GetDVDReadSize() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetDVDSeekCount() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual void ResetDVDStatistics() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsDVDFileCached() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool FullPathToRelativePathEx(const char* pFullPath, const char* pathID, char* pDest, int64 nMaxLen) = 0;
	virtual int GetPathIndex(FileNameHandle_t handle) = 0;
	virtual long GetPathTime(const char* pPath, const char* pathID) = 0;
	virtual int GetDVDMode() = 0;
	virtual void EnableWhitelistFileTracking(bool bEnable) = 0; // 120
	virtual void RegisterFileWhitelist(IFileList* pWantCRCList, IFileList* pAllowFromDiskList, IFileList** ppFilesToReload) = 0;
	virtual void MarkAllCRCsUnverified() = 0;
	virtual void CacheFileCRCs(const char* pPathName, int cacheType, IFileList* pFilter) = 0;
	virtual int CheckCachedFileCRC(const char* pathID, const char* pRelativeFileName, uint32* pCRC) = 0;
	virtual int GetUnverifiedCRCFiles(CUnverifiedCRCFile* pFiles, int nMaxFiles) = 0;
	virtual int GetWhitelistSpewFlags() = 0;
	virtual void SetWhitelistSpewFlags(int flags) = 0;
	virtual void InstallDirtyDiskReportFunc(FSDirtyDiskReportFunc_t pfnReport) = 0;
	virtual bool IsBufferingEnabled() = 0; // [INFERENCE]
	virtual bool IsReadBufferingEnabled() = 0; // 130 [INFERENCE]
	virtual bool IsAsyncReadEnabled() = 0; // [INFERENCE]
	virtual bool IsAsyncWriteEnabled() = 0; // [INFERENCE]
	virtual int64 GetSearchPathID(char* pDest, uint64 nMaxLen) = 0;
	virtual bool IsSearchPathLoggingEnabled() = 0; // [INFERENCE]
	virtual FSDirtyDiskReportFunc_t GetDirtyDiskReportFunc() = 0;
	virtual bool AddVPKFile(const char* pPath, void** ppArchive, bool bUnknown1, int nUnknown2, bool bUnknown3) = 0;
	virtual void RemoveVPKFile(const char* pPath) = 0;
	virtual void GetVPKFileNames(CUtlVector<CUtlString>& outNames) = 0;
	virtual void RemoveAllMapSearchPaths() = 0;
	virtual void RemoveAllVPKSearchPaths() = 0; // 140 [INFERENCE] receiver-only behavioral subset
	virtual bool GetStringFromKVPool(uint32 poolKey, uint32 key, char* pDest, int64 nMaxLen) = 0;
	virtual bool IsFileAccessLoggingEnabled() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetFileAccessLogSize() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsFileAccessLoggingComplete() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetFileAccessLogCount() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsFileAccessLogReady() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsFileAccessClassRegistered() = 0; // [INFERENCE] receiver-only behavioral subset
	virtual bool IsFileAccessClassEnabled(int accessClass) = 0; // [INFERENCE]
	virtual void SetIODelayAlarm(float flSeconds) = 0; // [INFERENCE]
	virtual bool IsIODelayAlarmActive() = 0; // 150 [INFERENCE] receiver-only behavioral subset
	virtual uint64 GetIODelayAlarmCount() = 0; // [INFERENCE] receiver-only behavioral subset

	FSAsyncStatus_t AsyncRead( const FileAsyncRequest_t &request, FSAsyncControl_t *phControl = NULL ) { return AsyncReadMultiple( &request, 1, phControl ); }
	FSAsyncStatus_t AsyncReadCreditAlloc( const FileAsyncRequest_t &request, const char *pszFile, int line, FSAsyncControl_t *phControl = NULL ) { return AsyncReadMultipleCreditAlloc( &request, 1, pszFile, line, phControl ); }
	inline uint64 GetOptimalReadSize( IFileHandle *hFile, uint64 nLogicalSize );
protected:
	IFileSystem() = delete;
	~IFileSystem() = default;
};
static_assert(sizeof(IFileSystem) == 16);

//-----------------------------------------------------------------------------
// Memory file backing, which you can use to fake out the filesystem, caching data
// in memory and have it associated with a file
//-----------------------------------------------------------------------------
class CMemoryFileBacking : public CRefCounted<CRefCountServiceMT>
{
public:
	// malloc and free in headers with our janky memdbg system. What could go wrong. Except everything.
	// (this free can't skip memdbg if paired malloc used memdbg)
#include <tier0/memdbgon.h>
	CMemoryFileBacking( IFileSystem* pFS ) : m_pFS( pFS ), m_nRegistered( 0 ), m_pFileName( NULL ), m_pData( NULL ), m_nLength( 0 ) { }
	~CMemoryFileBacking() { free( (char*) m_pFileName ); if ( m_pData ) m_pFS->FreeOptimalReadBuffer( (char*) m_pData ); }
#include <tier0/memdbgoff.h>

	IFileSystem* m_pFS;
	int m_nRegistered;
	const char* m_pFileName;
	const char* m_pData;
	int m_nLength;

private:
	CMemoryFileBacking( const CMemoryFileBacking& ); // not defined
	CMemoryFileBacking& operator=( const CMemoryFileBacking& ); // not defined
};

//-----------------------------------------------------------------------------

#if defined( _X360 ) && !defined( _RETAIL )
extern char g_szXboxProfileLastFileOpened[MAX_PATH];
#define SetLastProfileFileRead( s ) Q_strncpy( g_szXboxProfileLastFileOpened, sizeof( g_szXboxProfileLastFileOpened), pFileName )
#define GetLastProfileFileRead() (&g_szXboxProfileLastFileOpened[0])
#else
#define SetLastProfileFileRead( s ) ((void)0)
#define GetLastProfileFileRead() NULL
#endif

#if defined( _X360 ) && defined( _BASETSD_H_ )
class CXboxDiskCacheSetter
{
public:
	CXboxDiskCacheSetter( SIZE_T newSize )
	{
		m_oldSize = XGetFileCacheSize();
		XSetFileCacheSize( newSize );
	}

	~CXboxDiskCacheSetter()
	{
		XSetFileCacheSize( m_oldSize );
	}
private:
	SIZE_T m_oldSize;
};
#define DISK_INTENSIVE() CXboxDiskCacheSetter cacheSetter( 1024*1024 )
#else
#define DISK_INTENSIVE() ((void)0)
#endif

//-----------------------------------------------------------------------------
inline uint64 IFileSystem::GetOptimalReadSize( IFileHandle *hFile, uint64 nLogicalSize )
{
	uint64 align;
	if ( GetOptimalIOConstraints( hFile, &align, NULL, NULL ) )
		return AlignValue( nLogicalSize, align );
	else
		return nLogicalSize;
}


//-----------------------------------------------------------------------------


//-----------------------------------------------------------------------------
// Async memory tracking
//-----------------------------------------------------------------------------

#if defined(USE_MEM_DEBUG)
#define AsyncRead( a, b ) AsyncReadCreditAlloc( a, __FILE__, __LINE__, b )
#define AsyncReadMutiple( a, b, c ) AsyncReadMultipleCreditAlloc( a, b, __FILE__, __LINE__, c )
#endif


#endif // FILESYSTEM_H
