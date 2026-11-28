//=============================================================================//
//
// Purpose: Native game-window input dispatch integration.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "geforce/gpu_latency.h"

// CGame::DispatchInputEvent is owned by sys_mainwind.cpp in the private Valve source.
DECLARE_HOOK(Game_DispatchInputEvent, "engine.dll + 0x1CC760 : 40 53 48 83 EC 20 48 63 01 48 8B D9 3D D5 00 00 00",
	[](auto& hook, const int* pEvent) -> bool
{
	GpuLatency_OnInputEvent(pEvent);
	return hook.Original(pEvent);
}, [] { return !IsDedicated() && !CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM); });

// CGame::CreateGameWindow (engine.dll+0x1CD070) formats the hardcoded
// "TitanFall-Online" literal at +0x56D548 as the game window title instead of
// reading GameInfo.txt. Replace it with "R1Delta".
ON_DLL_LOAD_CLIENT("engine.dll", EngineWindowTitlePatch, [](CModule& module)
{
	Module_CheckedRVA(module, 0x56D548, "54 69 74 61 6E 46 61 6C 6C 2D 4F 6E 6C 69 6E 65 00")
		.Patch({ 'R', '1', 'D', 'e', 'l', 't', 'a', '\0' });
});
