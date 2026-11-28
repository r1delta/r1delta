//=============================================================================//
//
// Purpose: Engine frame points of the GPU low-latency SDKs.
//
// Per frame: Host_RunFrame starts the simulation (Reflex simulation start),
// _Host_RunFrame_Render ends it and starts render submission, the swap chain
// present closes the frame (materialsystem/shaderapidx11/shaderdevicedx11.h). The SDK
// sleep runs once per completed engine frame at the next message pump, right
// before the pump polls the input system, which is where both SDKs want it.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

#include <algorithm>

#include "tier0/icommandline.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "geforce/gpu_latency.h"
#include "geforce/reflex.h"
#include "radeon/antilag.h"
#include "inputsystem/InputEnums.h"
#include "inputsystem/ButtonCode.h"

// InputEvent_t: m_nType at index 0, m_nData (button code) at index 2.
constexpr size_t INPUTEVENT_TYPE_INDEX = 0;
constexpr size_t INPUTEVENT_DATA_INDEX = 2;

static ConVar* s_pFpsMaxLowLatency = nullptr;
static ConVar* s_pFpsMax = nullptr;

// Set when an engine frame completed; the next message pump runs the SDK
// sleep once.
static std::atomic<bool> s_bLowLatencyPending = false;

//-----------------------------------------------------------------------------
// Purpose: the desktop refresh rate, 0 when unknown
//-----------------------------------------------------------------------------
static float GpuLatency_DesktopRefreshRate()
{
	DEVMODEW mode = {};
	mode.dmSize = sizeof(mode);

	if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) || mode.dmDisplayFrequency <= 1)
		return 0.0f;

	return static_cast<float>(mode.dmDisplayFrequency);
}

float GpuLatency_GetFrameRateLimit()
{
	if (!s_pFpsMaxLowLatency)
		return 0.0f;

	const float flRequested = s_pFpsMaxLowLatency->GetFloat();

	if (!std::isfinite(flRequested))
		return 0.0f;

	if (flRequested == -1.0f)
	{
		if (!s_pFpsMax)
			s_pFpsMax = g_pCVar->FindVar("fps_max");

		return (s_pFpsMax && s_pFpsMax->GetFloat() == 0.0f) ? GpuLatency_DesktopRefreshRate() : 0.0f;
	}

	if (flRequested <= 0.0f)
		return 0.0f;

	return std::min(flRequested, GPU_LATENCY_MAX_FPS);
}

//-----------------------------------------------------------------------------
// Purpose: arms the SDK sleep after the native engine frame completes
//-----------------------------------------------------------------------------
void GpuLatency_OnFrameComplete()
{
	s_bLowLatencyPending.store(true, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: the SDK sleep, once per completed frame, before input is polled
//-----------------------------------------------------------------------------
void GpuLatency_BeforeMessagePump()
{
	if (!s_bLowLatencyPending.exchange(false, std::memory_order_acq_rel))
		return;

	AntiLag_BeforeInputPoll();
	Reflex_Sleep();
}


//-----------------------------------------------------------------------------
// Purpose: Reflex trigger flash marker on a left mouse press
//-----------------------------------------------------------------------------
void GpuLatency_OnInputEvent(const int* pEvent)
{
	if (pEvent)
	{
		const int nType = pEvent[INPUTEVENT_TYPE_INDEX];

		if ((nType == IE_ButtonPressed || nType == IE_ButtonDoubleClicked) && pEvent[INPUTEVENT_DATA_INDEX] == MOUSE_LEFT)
			Reflex_OnTriggerFlash();
	}

}

static void GpuLatency_OnDeviceReady(ID3D11Device* const pDevice)
{
	Reflex_OnDeviceReady(pDevice);
	AntiLag_OnDeviceReady(pDevice);
}

static void GpuLatency_OnDeviceShutdown()
{
	AntiLag_OnDeviceShutdown();
	Reflex_OnDeviceShutdown();
}


ON_DLL_LOAD_CLIENT("engine.dll", VGpuLatencyPatches, [](CModule&)
{
	// GPU latency SDKs are client only. The launch flag is read from the raw
	// process command line: this runs while engine.dll is being mapped.
	if (CommandLine_HasRawParm(GetCommandLineA(), GPU_LATENCY_DISABLE_PARM))
		return;

	s_pFpsMaxLowLatency = new ConVar("fps_max_low_latency", "0", FCVAR_CLIENTDLL | FCVAR_RELEASE,
		"Frame rate limiter shared by supported low-latency SDKs. -1 uses desktop refresh when fps_max is unlimited; 0 disables the SDK limiter.",
		true, -1.0f, true, GPU_LATENCY_MAX_FPS);

	Reflex_RegisterConVars();
	AntiLag_RegisterConVars();

	ShaderDevice_AddReadyCallback(&GpuLatency_OnDeviceReady);
	ShaderDevice_AddShutdownCallback(&GpuLatency_OnDeviceShutdown);
	ShaderDevice_AddPresentCallbacks(&Reflex_PresentBegin, &Reflex_PresentEnd);
});
