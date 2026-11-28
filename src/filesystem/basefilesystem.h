#pragma once
#include "tier0/platform.h"
#include "filesystem.h"
#include "filesystem/ifilehandle.h"
#include "tier1/utlstring.h"
#include "tier2/tier2.h"
#include <string>
#include <vector>
#include <string_view>
#include <stdarg.h>

struct _stat64i32;
struct _WIN32_FIND_DATAA;
struct CFileOpenInfo;

class CBaseFileSystem : public IFileSystem
{
public:
	//--------------------------------------------------------
	// Purpose: Static methods used for hooking.
	//--------------------------------------------------------
	using IFileSystem::RelativePathToFullPath;
	using IFileSystem::LoadModule;
	using IFileSystem::AsyncReadMultiple;
	using IFileSystem::FindNext;
	using IFileSystem::FindIsDirectory;
	using IFileSystem::FindClose;
	using IFileSystem::FindFirstEx;
	using IFileSystem::OpenEx;
	using IFileSystem::AddVPKFile;

	// Explicit-receiver hook bodies are not virtual dispatch thunks.
	static const char* RelativePathToFullPath(CBaseFileSystem* thisp, const char* pFileName, const char* pPathID, char* pLocalPath, size_t localPathBufferSize, int pathFilter, int* pPathType);
	static CSysModule* LoadModule(CBaseFileSystem* thisp, const char* pFileName, const char* pPathID, bool bValidatedDllOnly);
	static FSAsyncStatus_t AsyncReadMultiple(CBaseFileSystem* thisp, const FileAsyncRequest_t* pRequests, int nRequests, FSAsyncControl_t* phControls);
	static const char* FindNext(CBaseFileSystem* thisp, FileFindHandle_t handle);
	static bool FindIsDirectory(CBaseFileSystem* thisp, FileFindHandle_t handle);
	static void FindClose(CBaseFileSystem* thisp, FileFindHandle_t handle);
	static const char* FindFirstEx(CBaseFileSystem* thisp, const char* pWildCard, const char* pPathID, FileFindHandle_t* pHandle);
	static IFileHandle* OpenEx(CBaseFileSystem* thisp, const char* pFileName, const char* pOptions, unsigned flags, const char* pathID, char** ppszResolvedFilename);
	static bool AddVPKFile(CBaseFileSystem* thisp, const char* pszPath, void** ppUnknown, bool bUnknown1, int nUnknown2, bool bUnknown3);

	// SDK callback adapters for the Miles GAME streams, not native virtuals.
	static int32 MilesFileOpen(const char* pPath, void** ppHandle, int64* pSize);
	static int32 MilesFileClose(void** ppHandle);
	static int32 MilesFileSeek(void** ppHandle, int64 nOffset);
	static size_t MilesFileRead(void** ppHandle, void* pBuffer, size_t nBytes);

	// SDK helper name, not a virtual/native symbol. 0x2DBF0 is absent from
	// both complete native tables; the native helper owns the lock and copy.
	void CompleteDecodedRead(const FileAsyncRequest_t& request, FileAsyncChunkList_t* pChunks, FSAsyncStatus_t status);
	void HandleOpenRegularFile(CFileOpenInfo* pInfo, bool bIsAbsolutePath);

	//---------------------------------------------------------------------------------
	// Purpose: reads a string until its null terminator
	// Input  : *pFile -
	// Output : string
	//---------------------------------------------------------------------------------
	CUtlString ReadString(IFileHandle* pFile)
	{
		CUtlString result;
		char c = '\0';

		do
		{
			if (Read(&c, sizeof(char), pFile) != sizeof(char))
				break;

			if (c)
				result += c;

		} while (c);

		return result;
	}

public:
	//----------------------------------------------------------------------------
	// Purpose: Functions implementing basic file system behavior.
	//----------------------------------------------------------------------------
	virtual FileSystemStdioHandle_t* FS_fopen(const char* filename, const char* options, unsigned flags, int64* size, FileSystemStdioOpenState_t* pNativeOpenState) = 0;
	virtual void FS_setbufsize(FileSystemStdioHandle_t* fp, uint64 nBytes) = 0;
	virtual void FS_fclose(FileSystemStdioHandle_t* fp) = 0;
	virtual void FS_fseek(FileSystemStdioHandle_t* fp, int64 pos, int seekType) = 0;
	virtual int64 FS_ftell(FileSystemStdioHandle_t* fp) = 0;
	virtual int FS_feof(FileSystemStdioHandle_t* fp) = 0;
	virtual uint64 FS_fread(void* dest, uint64 destSize, uint64 size, FileSystemStdioHandle_t* fp) = 0;
	virtual uint64 FS_fwrite(const void* src, uint64 size, FileSystemStdioHandle_t* fp) = 0;
	virtual bool FS_setmode(FileSystemStdioHandle_t* fp, int mode) = 0;
	virtual uint64 FS_vfprintf(FileSystemStdioHandle_t* fp, const char* fmt, va_list list) = 0;
	virtual int FS_ferror(FileSystemStdioHandle_t* fp) = 0;
	virtual int FS_fflush(FileSystemStdioHandle_t* fp) = 0;
	virtual char* FS_fgets(char* dest, int64 destSize, FileSystemStdioHandle_t* fp) = 0;
	virtual int FS_stat(const char* path, struct _stat64i32* buf) = 0;
	virtual int FS_chmod(const char* path, int pmode) = 0;
	virtual void* FS_FindFirstFile(const char* findname, _WIN32_FIND_DATAA* dat) = 0;
	virtual bool FS_FindNextFile(void* handle, _WIN32_FIND_DATAA* dat) = 0;
	virtual bool FS_FindClose(void* handle) = 0;
	virtual int FS_GetSectorSize(FileSystemStdioHandle_t*) = 0;
protected:
	CBaseFileSystem() = delete;
	~CBaseFileSystem() = default;
};

static_assert(sizeof(CBaseFileSystem) == sizeof(IFileSystem));

class CFileSystem_Stdio : public CBaseFileSystem
{
public:
	using IAppSystem::Init;
	static int Init(CFileSystem_Stdio* thisp);
	virtual IFileSystemTFO* GetPackedFileSet() = 0; // 171 [INFERENCE]
protected:
	CFileSystem_Stdio() = delete;
	~CFileSystem_Stdio() = default;
};

// True for an open mode that only reads ('r' without 'w', 'a' or '+').
bool FileSystem_IsReadOnlyOpen(const char* pszOptions);

// '<root>\r1delta\' in the system code page; empty until the filesystem
// initialized.
const std::string& FileSystem_GetModRoot();

// Native/SDK R1 sources only; does not invoke converted-asset fallback.
bool FileSystem_NativeFileExists(const char* pszRelative);
bool FileSystem_NormalizeRelativePath(std::string_view svPath, std::string& svOut);

// Splits a search pattern into the normalized directory it lists and the
// name pattern. False when the search is not one the SDK adds content to:
// absolute, with a path ID other than GAME or MOD, or with wildcards in the
// directory part.
bool FileSystem_SplitWildcard(const char* pszWildCard, const char* pszPathID, std::string& svDirectory, std::string& svPattern);

inline IFileHandle*(*v_CBaseFileSystem__OpenEx)(CBaseFileSystem* thisp, const char* pszFileName, const char* pszOptions, unsigned int nFlags, const char* pszPathID, char** ppszResolvedFileName);
inline void(*v_CBaseFileSystem__Close)(IBaseFileSystem* thisp, IFileHandle* pFile);
inline int64(*v_CBaseFileSystem__Size)(IBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID);
inline bool(*v_CBaseFileSystem__FileExists)(IBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID);
inline const char*(*v_CBaseFileSystem__RelativePathToFullPath)(CBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID, char* pszDest, size_t nMaxLen, int nPathFilter, int* pPathType);
inline const char*(*v_CBaseFileSystem__FindFirstEx)(CBaseFileSystem* thisp, const char* pszWildCard, const char* pszPathID, FileFindHandle_t* pHandle);
inline const char*(*v_CBaseFileSystem__FindNext)(CBaseFileSystem* thisp, FileFindHandle_t hFind);
inline bool(*v_CBaseFileSystem__FindIsDirectory)(CBaseFileSystem* thisp, FileFindHandle_t hFind);
inline void(*v_CBaseFileSystem__FindClose)(CBaseFileSystem* thisp, FileFindHandle_t hFind);
inline bool(*v_CBaseFileSystem__AddVPKFile)(CBaseFileSystem* thisp, const char* pszPath, void** ppUnknown, bool bUnknown1, int nUnknown2, bool bUnknown3);
inline CSysModule*(*v_CBaseFileSystem__LoadModule)(CBaseFileSystem* thisp, const char* pszFileName, const char* pszPathID, bool bValidatedDllOnly);
inline FSAsyncStatus_t(*v_CBaseFileSystem__AsyncReadMultiple)(CBaseFileSystem* thisp, const FileAsyncRequest_t* pRequests, int nRequests, FSAsyncControl_t* phControls);

// Case-insensitively unique, sorted file names from the unified search path.
void FileSystem_FindFilesSorted(IFileSystem* pFileSystem, const char* pszWildCard, const char* pszPathID, std::vector<std::string>& vecFiles);
