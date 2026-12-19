//=============================================================================//
//
// Purpose: mimalloc redirect for TFO module CRT allocations.
//
// Every TFO module links a static UCRT whose malloc/calloc/realloc/recalloc/
// free/_msize call HeapAlloc on the process heap. Hook those seven CRT entry
// points in each fixed TFO module at load time and route them to mimalloc.
// Blocks allocated before the hook or by unhooked modules (SDK, tier0,
// third-party DLLs) stay on the real process heap: free/realloc/msize check
// mi_any_heap_contains and fall back to the Win32 process heap.
//
// Enabled by default; '-r1delta_nomimalloc' keeps the process heap and
// allocation tracing disables it.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/mimalloc_redirect.h"
#include "tier0/icommandline.h"
#include "tier0/callbacks.h"

#include <mimalloc.h>
#include <cerrno>

namespace MimallocRedirectImpl
{
	const char* const MIMALLOC_REDIRECT_DISABLE_FLAG = "-r1delta_nomimalloc";
	const char* const TRACE_FLAG = "-r1delta_alloc_trace";

	enum Entry
	{
		ENTRY_CALLOC,
		ENTRY_MALLOC,
		ENTRY_REALLOC,
		ENTRY_RECALLOC,
		ENTRY_FREE,
		ENTRY_MSIZE,
		ENTRY_EXPAND,
		ENTRY_COUNT
	};

	struct ModuleEntry
	{
		const char* pszName;
		uint32 rva[ENTRY_COUNT];
	};

	// TFO April 2017 CRT entry RVAs (docs/survey/load.md section 3, plus
	// vstdlib.dll and tier0.dll from their IDA databases).
	const ModuleEntry s_modules[] =
	{
		{ "engine.dll",            { 0x487868, 0x48509C, 0x4850FC, 0x496CC4, 0x48AA78, 0x492CDC, 0x492BEC } },
		{ "client.dll",            { 0x778D78, 0x776720, 0x776780, 0x7852AC, 0x77957C, 0x7753A4, 0x7752B4 } },
		{ "vgui2.dll",             { 0x044674, 0x044614, 0x046CC0, 0x04B778, 0x0445D4, 0x052A40, 0 } },
		{ "valve_avi.dll",         { 0x01AC08, 0x01ABA8, 0x01AC80, 0x01E814, 0x01AB68, 0x01AD04, 0 } },
		{ "vaudio_speex.dll",      { 0x0092DC, 0x00927C, 0x00B55C, 0x00CFB8, 0x00923C, 0x010680, 0 } },
		{ "inputsystem.dll",       { 0x0192C8, 0x019268, 0x019340, 0x01D058, 0x019228, 0x0200F0, 0 } },
		{ "localize.dll",          { 0x01B99C, 0x01B93C, 0x01BA14, 0x01F5DC, 0x01B8FC, 0x022670, 0 } },
		{ "vguimatsurface.dll",    { 0x0D8588, 0x0D5F38, 0x0D5F98, 0x0DE5A0, 0x0D8CA8, 0x0E49CC, 0 } },
		{ "filesystem_stdio.dll",  { 0x0E11C8, 0x0DE9FC, 0x0DEA5C, 0x0EC7A8, 0x0E1344, 0x0E6A64, 0 } },
		{ "datacache.dll",         { 0x03AE48, 0x03871C, 0x03877C, 0x041274, 0x03AF94, 0x03C568, 0 } },
		{ "materialsystem_dx11.dll", { 0x12CDA4, 0x12D654, 0x12D6B4, 0x13A048, 0x12FCC0, 0x137A00, 0 } },
		{ "studiorender.dll",      { 0x02C49C, 0x02C43C, 0x02C514, 0x030360, 0x02C3FC, 0x02C768, 0x02C678 } },
		{ "vphysics.dll",          { 0x10DBAC, 0x10DB4C, 0x10DC24, 0x1139F8, 0x10DB0C, 0x10E1F8, 0 } },
		{ "launcher.dll",          { 0x093C78, 0x091620, 0x091680, 0x09B208, 0x093DC4, 0x09FE1C, 0 } },
		{ "server_local.dll",      { 0x71E0BC, 0x71E99C, 0x71E9FC, 0x72B480, 0x721000, 0x724A6C, 0 } },
		{ "server.dll",            { 0x71E0BC, 0x71E99C, 0x71E9FC, 0x72B480, 0x721000, 0x724A6C, 0 } },
		{ "vstdlib.dll",           { 0x026550, 0x0264F0, 0x0265C8, 0x02A308, 0x0264B0, 0x01E950, 0 } },
		{ "tier0.dll",             { 0x02DB78, 0x02B424, 0x02B484, 0x036B08, 0x02DD68, 0x030FB8, 0 } },
	};

	// First 8 bytes of each UCRT entry (docs/survey/load.md).
	const uint8 s_prologues[ENTRY_COUNT][8] =
	{
		{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B }, // calloc
		{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B }, // malloc
		{ 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83 }, // realloc
		{ 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C }, // recalloc
		{ 0x48, 0x85, 0xC9, 0x74, 0x37, 0x53, 0x48, 0x83 }, // free
		{ 0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xC9, 0x75 }, // msize
		{ 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74 }, // expand
	};

	void* s_targets[ARRAYSIZE(s_modules)][ENTRY_COUNT] = {};
	HANDLE s_processHeap = nullptr;
	volatile LONG s_active = 0;

	void* __cdecl Hook_calloc(const size_t nCount, const size_t nSize)
	{
		if (nSize && nCount > SIZE_MAX / nSize)
			return nullptr;
		const size_t nTotal = nCount * nSize;
		return mi_zalloc(nTotal ? nTotal : 1);
	}

	void* __cdecl Hook_malloc(const size_t nSize)
	{
		return mi_malloc(nSize ? nSize : 1);
	}

	void* __cdecl Hook_realloc(void* const pMem, const size_t nSize)
	{
		if (!pMem)
			return Hook_malloc(nSize);
		if (!nSize)
		{
			MimallocRedirect_Free(pMem);
			return nullptr;
		}
		if (mi_any_heap_contains(pMem))
			return mi_realloc(pMem, nSize);
		return HeapReAlloc(s_processHeap, 0, pMem, nSize);
	}

	void* __cdecl Hook_recalloc(void* const pMem, const size_t nCount, const size_t nSize)
	{
		if (nSize && nCount > SIZE_MAX / nSize)
			return nullptr;
		const size_t nTotal = nCount * nSize;
		if (!pMem)
			return Hook_calloc(nCount, nSize);
		if (!nTotal)
		{
			MimallocRedirect_Free(pMem);
			return nullptr;
		}

		const bool bOwned = mi_any_heap_contains(pMem);
		const size_t nOldSize = bOwned ? mi_usable_size(pMem) : HeapSize(s_processHeap, 0, pMem);
		void* const pNew = bOwned ? mi_realloc(pMem, nTotal) : HeapReAlloc(s_processHeap, 0, pMem, nTotal);
		if (pNew && nOldSize != static_cast<size_t>(-1) && nTotal > nOldSize)
			memset(static_cast<uint8*>(pNew) + nOldSize, 0, nTotal - nOldSize);
		return pNew;
	}

	void __cdecl Hook_free(void* const pMem)
	{
		if (!pMem)
			return;
		if (mi_any_heap_contains(pMem))
			mi_free(pMem);
		else
			HeapFree(s_processHeap, 0, pMem);
	}

	size_t __cdecl Hook_msize(void* const pMem)
	{
		if (!pMem)
		{
			errno = EINVAL;
			return static_cast<size_t>(-1);
		}
		if (mi_any_heap_contains(pMem))
			return mi_usable_size(pMem);
		const size_t nSize = HeapSize(s_processHeap, 0, pMem);
		if (nSize == static_cast<size_t>(-1))
			errno = EINVAL;
		return nSize;
	}

	void* __cdecl Hook_expand(void* const pMem, const size_t /*nSize*/)
	{
		if (!pMem)
		{
			errno = EINVAL;
			return nullptr;
		}
		errno = ENOMEM;
		return nullptr;
	}

	const void* const s_replacements[ENTRY_COUNT] =
	{
		reinterpret_cast<const void*>(&Hook_calloc),
		reinterpret_cast<const void*>(&Hook_malloc),
		reinterpret_cast<const void*>(&Hook_realloc),
		reinterpret_cast<const void*>(&Hook_recalloc),
		reinterpret_cast<const void*>(&Hook_free),
		reinterpret_cast<const void*>(&Hook_msize),
		reinterpret_cast<const void*>(&Hook_expand),
	};

	const char* const s_entryNames[ENTRY_COUNT] =
	{
		"_calloc_base", "_malloc_base", "_realloc_base", "_recalloc_base",
		"_free_base", "_msize", "_expand_base"
	};

	void HookModule(CModule& module)
	{
		if (!s_active)
			return;

		const std::string svName = module.GetModuleName();
		for (size_t moduleIndex = 0; moduleIndex < ARRAYSIZE(s_modules); ++moduleIndex)
		{
			const ModuleEntry& entry = s_modules[moduleIndex];
			if (_stricmp(entry.pszName, svName.c_str()) != 0)
				continue;

			uint8* const pBase = reinterpret_cast<uint8*>(module.GetModuleBase());
			for (int i = 0; i < ENTRY_COUNT; ++i)
			{
				if (!entry.rva[i])
					continue;
				void* const pTarget = pBase + entry.rva[i];
				if (memcmp(pTarget, s_prologues[i], sizeof(s_prologues[i])) != 0)
				{
					Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE,
						"Mimalloc redirect: %s %s at +0x%X does not match the supported TFO build\n",
						entry.pszName, s_entryNames[i], entry.rva[i]);
				}
			}

			if (DetourTransactionBegin() != NO_ERROR)
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Mimalloc redirect: DetourTransactionBegin failed for %s\n", entry.pszName);
			DetourUpdateThread(GetCurrentThread());
			for (int i = 0; i < ENTRY_COUNT; ++i)
			{
				if (!entry.rva[i])
					continue;
				s_targets[moduleIndex][i] = pBase + entry.rva[i];
				const LONG nError = DetourAttach(&s_targets[moduleIndex][i], const_cast<void*>(s_replacements[i]));
				if (nError != NO_ERROR)
				{
					DetourTransactionAbort();
					Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE,
						"Mimalloc redirect: DetourAttach %s %s failed (error %ld)\n",
						entry.pszName, s_entryNames[i], nError);
				}
			}
			if (DetourTransactionCommit() != NO_ERROR)
			{
				DetourTransactionAbort();
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Mimalloc redirect: DetourTransactionCommit failed for %s\n", entry.pszName);
			}

			Msg(eDLL_T::COMMON, "Mimalloc redirect: hooked %s\n", entry.pszName);
			return;
		}
	}
}

bool MimallocRedirect_Owns(const void* const pMem)
{
	return pMem && mi_any_heap_contains(pMem);
}

void* MimallocRedirect_Realloc(void* const pMem, const size_t nSize)
{
	if (!pMem)
		return mi_malloc(nSize ? nSize : 1);
	if (!nSize)
	{
		mi_free(pMem);
		return nullptr;
	}
	void* pNew = nullptr;
	if (mi_any_heap_contains(pMem))
		pNew = mi_realloc(pMem, nSize);
	else
		pNew = HeapReAlloc(GetProcessHeap(), 0, pMem, nSize);
	if (!pNew)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Out of memory growing a game heap block to %zu bytes\n", nSize);
	return pNew;
}

void MimallocRedirect_Free(void* const pMem)
{
	if (!pMem)
		return;
	if (mi_any_heap_contains(pMem))
		mi_free(pMem);
	else
		HeapFree(GetProcessHeap(), 0, pMem);
}

size_t MimallocRedirect_GetSize(const void* const pMem)
{
	if (!pMem)
		return 0;
	if (mi_any_heap_contains(pMem))
		return mi_usable_size(pMem);
	return HeapSize(GetProcessHeap(), 0, pMem);
}

void MimallocRedirect_Init(const char* pszCmdLine)
{
	if (CommandLine_HasRawParm(pszCmdLine, MimallocRedirectImpl::MIMALLOC_REDIRECT_DISABLE_FLAG))
		return;

	if (CommandLine_HasRawParm(pszCmdLine, "-r1delta_alloc_trace"))
	{
		Msg(eDLL_T::COMMON, "Mimalloc redirect: disabled while allocation tracing is enabled\n");
		return;
	}

	MimallocRedirectImpl::s_processHeap = GetProcessHeap();
	InterlockedExchange(&MimallocRedirectImpl::s_active, 1);
	Msg(eDLL_T::COMMON, "Mimalloc redirect: TFO module CRT allocations use mimalloc\n");
}

// Register the fixed TFO module set; each callback hooks that module's CRT.
ON_DLL_LOAD("engine.dll", ZZMimallocEngine, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("client.dll", ZZMimallocClient, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("vgui2.dll", ZZMimallocVgui2, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("valve_avi.dll", ZZMimallocValveAvi, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("vaudio_speex.dll", ZZMimallocVaudioSpeex, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("inputsystem.dll", ZZMimallocInputsystem, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("localize.dll", ZZMimallocLocalize, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("vguimatsurface.dll", ZZMimallocVguimatsurface, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("filesystem_stdio.dll", ZZMimallocFilesystem, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("datacache.dll", ZZMimallocDatacache, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("materialsystem_dx11.dll", ZZMimallocMaterialsystem, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("studiorender.dll", ZZMimallocStudiorender, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("vphysics.dll", ZZMimallocVphysics, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("launcher.dll", ZZMimallocLauncher, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("server_local.dll", ZZMimallocServerLocal, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("server.dll", ZZMimallocServer, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("vstdlib.dll", ZZMimallocVstdlib, MimallocRedirectImpl::HookModule);
ON_DLL_LOAD("tier0.dll", ZZMimallocTier0, MimallocRedirectImpl::HookModule);
