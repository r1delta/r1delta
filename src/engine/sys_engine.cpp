#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "engine/host.h"
#include "windows/background_mode.h"

// 999.0f (0x4479C000) and 999.0 (0x408F380000000000), raising CEngine::FilterTime's
// stock 144 FPS cap to match original R1Delta (docs/FEATURES.md CON-01).
constexpr float FPS_MAX_CAP = 999.0f;

// MaterialSystem_Config_t::m_Flags offset and bits read by CEngine::FilterTime
// (engine.dll+0x1C8154..0x1C8164) and CShaderDeviceDx11::Present (materialsystem_dx11.dll+0x5CF6C).
constexpr ptrdiff_t MATCONFIG_FLAGS_OFFSET = 0x3C;
constexpr uint32 MATCONFIG_FLAG_WINDOWED = 1u << 0;
constexpr uint32 MATCONFIG_FLAG_NO_WAIT_FOR_VSYNC = 1u << 3;

static CMemory s_pFilterTimeCapFloat;
static CMemory s_pFilterTimeCapDouble;
static const uint8* const* g_ppMaterialSystemConfig = nullptr;
static const int* g_pnDesktopRefreshRate = nullptr;
static const uint8* g_pbSkipFilterTime = nullptr;

static ConVar* s_pMatVsyncConVar = nullptr;
static ConVar* s_pFpsMaxConVar = nullptr;
static ConVar* s_pFpsMaxVsyncConVar = nullptr;
static ConVar* s_pFpsMaxUseRefreshConVar = nullptr;

//-----------------------------------------------------------------------------
// Purpose: applies an effective FPS limit in CEngine::FilterTime when the
//          fullscreen VSync flag in g_config is out of sync with mat_vsync
//-----------------------------------------------------------------------------
static bool SysEngine_FilterTimeWithLimit(const float flDeltaTime, const float flTargetFps, float* const pflMinFrameTime)
{
	if (!(flTargetFps > 0.0f))
	{
		if (pflMinFrameTime)
			*pflMinFrameTime = 0.0f;
		return true;
	}

	const float flClampedFps = flTargetFps > FPS_MAX_CAP ? FPS_MAX_CAP : flTargetFps;
	const float flMinFrameTime = 1.0f / flClampedFps;
	if (pflMinFrameTime)
		*pflMinFrameTime = flMinFrameTime;

	if (g_pbSkipFilterTime && *g_pbSkipFilterTime != 0)
		return true;

	return flDeltaTime >= flMinFrameTime;
}

//-----------------------------------------------------------------------------
// Purpose: reconciles CEngine::FilterTime's VSync check with mat_vsync on the
//          client; Present reads mat_vsync directly while native FilterTime
//          reads g_config.m_Flags bit 3 (NO_WAIT_FOR_VSYNC), which stays stale
//          until mat_savechanges runs
//-----------------------------------------------------------------------------
DECLARE_HOOK(CEngine_FilterTime, "engine.dll + 0x1C80C0 : 40 53 48 83 EC 40 0F 29 74 24 30 49 8B D8 41 C7",
	[](auto& hook, void* pThis, float flDeltaTime, float* pflMinFrameTime) -> bool
{
	const uint8* const pMatConfig = g_ppMaterialSystemConfig ? *g_ppMaterialSystemConfig : nullptr;
	if (!pMatConfig || !g_pCVar)
		return hook.Original(pThis, flDeltaTime, pflMinFrameTime);

	const uint32 nFlags = *reinterpret_cast<const uint32*>(pMatConfig + MATCONFIG_FLAGS_OFFSET);
	if ((nFlags & MATCONFIG_FLAG_WINDOWED) != 0)
		return hook.Original(pThis, flDeltaTime, pflMinFrameTime);

	if (!s_pMatVsyncConVar)
		s_pMatVsyncConVar = g_pCVar->FindVar("mat_vsync");
	if (!s_pMatVsyncConVar)
		return hook.Original(pThis, flDeltaTime, pflMinFrameTime);

	const bool bConfigVsync = (nFlags & MATCONFIG_FLAG_NO_WAIT_FOR_VSYNC) == 0;
	const bool bEffectiveVsync = s_pMatVsyncConVar->GetInt() != 0;
	if (bConfigVsync == bEffectiveVsync)
		return hook.Original(pThis, flDeltaTime, pflMinFrameTime);

	// Run native FilterTime first so its multiplayer fps_max >= 30 floor still executes.
	hook.Original(pThis, flDeltaTime, pflMinFrameTime);

	if (!s_pFpsMaxConVar)
		s_pFpsMaxConVar = g_pCVar->FindVar("fps_max");
	if (!s_pFpsMaxVsyncConVar)
		s_pFpsMaxVsyncConVar = g_pCVar->FindVar("fps_max_vsync");
	if (!s_pFpsMaxUseRefreshConVar)
		s_pFpsMaxUseRefreshConVar = g_pCVar->FindVar("fps_max_use_refresh");

	const float flRefresh = g_pnDesktopRefreshRate ? static_cast<float>(*g_pnDesktopRefreshRate) : 0.0f;
	float flTargetFps = 0.0f;
	if (!bEffectiveVsync)
	{
		flTargetFps = s_pFpsMaxConVar ? s_pFpsMaxConVar->GetFloat() : 0.0f;
		if (flTargetFps == -1.0f)
			flTargetFps = flRefresh;
	}
	else
	{
		flTargetFps = (s_pFpsMaxUseRefreshConVar && s_pFpsMaxUseRefreshConVar->GetInt() != 0)
			? flRefresh
			: (s_pFpsMaxVsyncConVar ? s_pFpsMaxVsyncConVar->GetFloat() : 0.0f);
	}

	return SysEngine_FilterTimeWithLimit(flDeltaTime, flTargetFps, pflMinFrameTime);
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_DEDI_RELIESON("engine.dll", VSysEngineDedicatedPatches, HookBinding_CEngine_FilterTime, [](CModule& module)
{
	// The rejection path only spins WT_DoStuff/Sleep(0). Accept every frame;
	// the dedicated frontend sleeps to the host tick instead. The native out
	// parameter is consumed only when FilterTime returns false.
	module.Offset(0x1C80C0).Patch({ 0xB0, 0x01, 0xC3 });
});

ON_DLL_LOAD_CLIENT("engine.dll", VSysEngineFpsCapBindings, [](CModule& module)
{
	// Verify the g_config.m_Flags check (0x22ED078, +0x3C bits 0 and 3) and the
	// 144.0f/144.0 clamp instructions (0x5A7490, 0x5A73C0) inside CEngine::FilterTime.
	Module_CheckedRVA(module, 0x1C814D, "48 8B 05 24 4F 12 02 F6 40 3C 01 75 27 8B 40 3C C1 E8 03 F6 D0 A8 01 74 1B");
	Module_CheckedRVA(module, 0x1C81A3, "0F 2F 05 E6 F2 3D 00 76 0A F2 0F 10 0D 0C F2 3D 00 EB 03");

	s_pFilterTimeCapFloat = Module_CheckedRVA(module, 0x5A7490, "00 00 10 43");
	s_pFilterTimeCapDouble = Module_CheckedRVA(module, 0x5A73C0, "00 00 00 00 00 00 62 40");
	g_ppMaterialSystemConfig = module.Offset(0x22ED078).RCast<const uint8* const*>();
	g_pnDesktopRefreshRate = module.Offset(0x6DF1E4).RCast<const int*>();
	g_pbSkipFilterTime = module.Offset(0x22EF655).RCast<const uint8*>();

	LogConAdr("CEngine::FilterTime cap float", s_pFilterTimeCapFloat);
	LogConAdr("CEngine::FilterTime cap double", s_pFilterTimeCapDouble);
	LogVarAdr("g_ppMaterialSystemConfig", g_ppMaterialSystemConfig);
	LogVarAdr("g_pnDesktopRefreshRate", g_pnDesktopRefreshRate);
	LogVarAdr("g_pbSkipFilterTime", g_pbSkipFilterTime);
});

ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VSysEngineFpsCapPatches, VSysEngineFpsCapBindings, [](CModule&)
{
	// Both .rdata constants have a single xref each (0x1C81A3 and 0x1C81AC in
	// CEngine::FilterTime). Raise the stock 144 FPS cap to 999 FPS (CON-01).
	s_pFilterTimeCapFloat.Patch({ 0x00, 0xC0, 0x79, 0x44 }); // 144.0f -> 999.0f
	s_pFilterTimeCapDouble.Patch({ 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0x8F, 0x40 }); // 144.0 -> 999.0
});

ON_DLL_UNLOAD_CLIENT("engine.dll", VSysEngineFpsCapUnload, [](CModule&)
{
	s_pFpsMaxConVar = nullptr;
	s_pFpsMaxVsyncConVar = nullptr;
	s_pFpsMaxUseRefreshConVar = nullptr;
	g_ppMaterialSystemConfig = nullptr;
	g_pnDesktopRefreshRate = nullptr;
	g_pbSkipFilterTime = nullptr;
});

ON_DLL_UNLOAD_CLIENT("materialsystem_dx11.dll", VSysEngineMatVsyncUnload, [](CModule&)
{
	s_pMatVsyncConVar = nullptr;
});

static CMemory g_pNotFocusSleepCheck;

// Offset of the 'jle' (7E 22) from the start of the checked bytes: it skips
// the sleep when 'not_focus_sleep' is not positive. 'jmp' (EB) with the same
// displacement skips it always.
constexpr ptrdiff_t NOT_FOCUS_SLEEP_JLE_OFFSET = 0xC;
constexpr uint8 X86_JMP_SHORT_OPCODE = 0xEB;

// Seconds between two checks of the held settings.
constexpr double BACKGROUND_ENFORCE_INTERVAL = 1.0;

static double s_flNextEnforceTime = 0.0;

//-----------------------------------------------------------------------------
// Purpose: appends a parameter unless the command line has it already
//-----------------------------------------------------------------------------
static void BackgroundEngine_AppendParm(ICommandLine* const pCommandLine, const char* const pszParm, const char* const pszValue)
{
	if (!pCommandLine->FindParm(pszParm))
		pCommandLine->AppendParm(pszParm, pszValue);
}

//-----------------------------------------------------------------------------
// Purpose: appends the engine switches background mode implies
//-----------------------------------------------------------------------------
static void BackgroundEngine_AppendParms()
{
	ICommandLine* const pCommandLine = CommandLine();

	if (!pCommandLine)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Background mode: the game's command line does not exist when %s is mapped\n",
			g_EngineDll.GetModuleName().c_str());
	}

	// Silent unless R1DELTA_BACKGROUND_SOUND is set. When it is set, the
	// engine's own switch makes an inactive window the one that outputs
	// sound; without it an inactive window is muted.
	if (BackgroundMode_SoundEnabled())
		BackgroundEngine_AppendParm(pCommandLine, "+sound_flip_active_window_logic", "1");
	else
		BackgroundEngine_AppendParm(pCommandLine, "-nosound", nullptr);

	BackgroundEngine_AppendParm(pCommandLine, "-nomessagebox", nullptr);

	// A dedicated server has no window, mouse, controller or frame limit
	// of its own to hold.
	if (IsDedicated())
		return;

	char szFpsMax[32];
	sprintf_s(szFpsMax, "%g", BackgroundMode_GetFpsCap());

	BackgroundEngine_AppendParm(pCommandLine, "-nomouse", nullptr);
	BackgroundEngine_AppendParm(pCommandLine, "-nojoy", nullptr);
	BackgroundEngine_AppendParm(pCommandLine, "+cl_mouseenable", "0");
	BackgroundEngine_AppendParm(pCommandLine, "+cl_mouselook", "0");
	BackgroundEngine_AppendParm(pCommandLine, "+fps_max", szFpsMax);
	BackgroundEngine_AppendParm(pCommandLine, "+mat_vsync", "0");
}

//-----------------------------------------------------------------------------
// Purpose: queues a command that restores 'fps_max' or 'mat_vsync' when a cfg
//          file or the console changed it
// Input  : flRealTime - Plat_FloatTime() of this frame
//-----------------------------------------------------------------------------
static void BackgroundEngine_Frame(const double flRealTime)
{
	if (flRealTime < s_flNextEnforceTime)
		return;

	s_flNextEnforceTime = flRealTime + BACKGROUND_ENFORCE_INTERVAL;

	char szCommands[128];
	szCommands[0] = '\0';

	const float flFpsCap = BackgroundMode_GetFpsCap();
	const ConVar* const pFpsMax = g_pCVar->FindVar("fps_max");

	if (pFpsMax && pFpsMax->GetFloat() != flFpsCap)
		sprintf_s(szCommands, "fps_max %g\n", flFpsCap);

	const ConVar* const pMatVsync = g_pCVar->FindVar("mat_vsync");

	if (pMatVsync && pMatVsync->GetInt() != 0)
		strcat_s(szCommands, "mat_vsync 0\n");

	if (szCommands[0])
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, szCommands);
}

ON_DLL_LOAD("engine.dll", BackgroundEngineBindings, [](CModule&)
{
	g_pNotFocusSleepCheck = Module_CheckedRVA(g_EngineDll, 0x1C84BD, "48 8B 05 EC 68 51 00 8B 50 64 85 D2 7E 22");
	LogVarAdr("NotFocusSleepCheck", g_pNotFocusSleepCheck);
});

ON_DLL_LOAD_RELIESON("engine.dll", BackgroundEnginePatches, BackgroundEngineBindings, [](CModule&)
{
	if (!BackgroundMode_IsEnabled())
		return;

	// 7E 22 'jle' -> EB 22 'jmp' (the sleep is skipped as with not_focus_sleep 0).
	g_pNotFocusSleepCheck.Offset(NOT_FOCUS_SLEEP_JLE_OFFSET).Patch({ X86_JMP_SHORT_OPCODE });

	BackgroundEngine_AppendParms();

	if (!IsDedicated())
		Host_AddFrameCallback(&BackgroundEngine_Frame);
});
