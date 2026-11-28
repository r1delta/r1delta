//=============================================================================//
//
// Purpose: Serves the voice codec module from this DLL.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/dbg.h"
#include <windows.h>
#include "codecs/voice_opus.h"

//-----------------------------------------------------------------------------
// Purpose: provides a new module reference for CBaseFileSystem::LoadModule.
//          Voice_Deinit frees it again; it must only drop this reference.
//-----------------------------------------------------------------------------
CSysModule* VoiceCodec_LoadModule()
{
	HMODULE hModule = nullptr;

	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
		reinterpret_cast<LPCWSTR>(&VoiceCodec_LoadModule), &hModule))
	{
		Error(eDLL_T::AUDIO, 0, "Opus voice codec: cannot reference the SDK module (error %lu); voice chat is off\n", GetLastError());
		return nullptr;
	}

	return reinterpret_cast<CSysModule*>(hModule);
}

