//=============================================================================//
//
// Purpose: Filesystem asynchronous reads and native decoded-read completion.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/basefilesystem.h"
#include "codecs/sound_stream.h"

// SDK name for a native helper whose original symbol is not available.
static void(*s_pfnCompleteDecodedRead)(CBaseFileSystem* thisp, const FileAsyncRequest_t& request,
	FileAsyncChunkList_t* pChunks, FSAsyncStatus_t status);

//-----------------------------------------------------------------------------
// Purpose: gives SDK-owned sound streams to the decoder and preserves native
//          request batching, controls and ordinary reads for every other file
//-----------------------------------------------------------------------------
FSAsyncStatus_t CBaseFileSystem::AsyncReadMultiple(CBaseFileSystem* thisp, const FileAsyncRequest_t* const pRequests,
	const int nRequests, FSAsyncControl_t* const phControls)
{
	if (nRequests == 1 && pRequests && pRequests->bDecodeVorbis && pRequests->pfnDecodedCallback
		&& SoundStream_Read(thisp, *pRequests))
	{
		if (phControls)
			*phControls = nullptr;

		return FSASYNC_OK;
	}

	return v_CBaseFileSystem__AsyncReadMultiple(thisp, pRequests, nRequests, phControls);
}

//-----------------------------------------------------------------------------
// Purpose: uses the native completion's request copy and exception-safe lock
//          lifetime instead of exposing private filesystem-object storage
//-----------------------------------------------------------------------------
void CBaseFileSystem::CompleteDecodedRead(const FileAsyncRequest_t& request,
	FileAsyncChunkList_t* const pChunks, const FSAsyncStatus_t status)
{
	s_pfnCompleteDecodedRead(this, request, pChunks, status);
}

ON_DLL_LOAD("filesystem_stdio.dll", BaseFileSystemAsyncBindings, [](CModule&)
{
	Module_CheckedRVA(g_FileSystemDll, 0x2DBF0, "48 8B C4 57 48 81 EC A0 00 00 00").GetPtr(s_pfnCompleteDecodedRead);
});

DECLARE_HOOK(FileSystem_CBaseFileSystem__AsyncReadMultiple, "filesystem_stdio.dll + 0x2C7E0 : 48 83 EC 38 48 8B 01 4C 89 4C 24 28 45 33 C9 C7 44 24 20 00 00 00 00",
	&v_CBaseFileSystem__AsyncReadMultiple, static_cast<decltype(v_CBaseFileSystem__AsyncReadMultiple)>(&CBaseFileSystem::AsyncReadMultiple),
	[] { return !IsDedicated(); });
