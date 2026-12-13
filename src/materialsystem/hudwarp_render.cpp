//=============================================================================//
//
// Purpose: Render-thread side of the GPU HUD warp.
//
// The markers travel through IMatRenderContext::BeginPIXEvent with reserved
// colors. With the queued material system the queued context copies the
// call into its command buffer and the render thread executes it on the
// CMatRenderContext in order with the HUD draws; without queuing the call
// goes to CMatRenderContext directly. Either way the hook below runs on the
// thread that issues the D3D11 calls at that point of the frame.
//
// Ported from TFORevive by Barnaby.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "mathlib/vmatrix.h"
#include "materialsystem/hudwarp_render.h"
#include "materialsystem/worldborder_glow.h"
#include "materialsystem/cmatrendercontext.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"

// BeginPIXEvent colors reserved for the markers (the stock function ignores
// the color and the name).
constexpr unsigned long HUDWARP_BEGIN_MARKER = 111111;
constexpr unsigned long HUDWARP_END_MARKER = 222222;
constexpr char HUDWARP_MARKER_NAME[] = "HUD";
constexpr char HUDWARP_END_MARKER_NAME[] = "";

typedef void (*BeginPIXEvent_t)(CMatRenderContext* thisptr, unsigned long nColor, const char* pszName);

static BeginPIXEvent_t s_pfnBeginPIXEvent = nullptr;

static std::atomic<CHudwarpProcess*> s_pHudwarpProcess = nullptr;

// Set between the execution of the begin and the end marker, on the thread
// that executes the queued HUD draws.
static std::atomic<bool> s_bRedirecting = false;

static SRWLOCK s_SettingsLock = SRWLOCK_INIT;
static HudwarpSettings_t s_Settings = { 0.0f, 1.0f, 0.0f, 1.0f, 1.0f };

bool HudwarpRender_IsAvailable()
{
	return s_pHudwarpProcess.load(std::memory_order_acquire) != nullptr;
}

bool HudwarpRender_IsRedirecting()
{
	return s_bRedirecting.load(std::memory_order_relaxed);
}

void HudwarpRender_SetSettings(const HudwarpSettings_t& settings)
{
	AcquireSRWLockExclusive(&s_SettingsLock);
	s_Settings = settings;
	ReleaseSRWLockExclusive(&s_SettingsLock);
}

static HudwarpSettings_t HudwarpRender_GetSettings()
{
	AcquireSRWLockShared(&s_SettingsLock);
	const HudwarpSettings_t settings = s_Settings;
	ReleaseSRWLockShared(&s_SettingsLock);
	return settings;
}

//-----------------------------------------------------------------------------
// Purpose: calls BeginPIXEvent on the calling thread's render context
//-----------------------------------------------------------------------------
static void HudwarpRender_QueueMarker(const unsigned long nColor, const char* const pszName)
{
	IMatRenderContext* const pRenderContext = g_pMaterialSystem->GetRenderContext();

	if (!pRenderContext)
		return;

	pRenderContext->BeginPIXEvent(nColor, pszName);
	pRenderContext->Release();
}

void HudwarpRender_QueueBegin()
{
	HudwarpRender_QueueMarker(HUDWARP_BEGIN_MARKER, HUDWARP_MARKER_NAME);
}

void HudwarpRender_QueueEnd()
{
	HudwarpRender_QueueMarker(HUDWARP_END_MARKER, HUDWARP_END_MARKER_NAME);
}

//-----------------------------------------------------------------------------
// Purpose: executes the markers; other PIX events go to the stock function
//-----------------------------------------------------------------------------
void CMatRenderContext::BeginPIXEvent(CMatRenderContext* pThis, unsigned long nColor, const char* pszName)
{
	if (nColor == HUDWARP_BEGIN_MARKER && pszName && strcmp(pszName, HUDWARP_MARKER_NAME) == 0)
	{
		if (CHudwarpProcess* const pProcess = s_pHudwarpProcess.load(std::memory_order_acquire))
		{
			if (pProcess->Begin())
			{
				const VMatrix matProjectionScale(
					HUDWARP_CONTENT_SCALE, 0.0f, 0.0f, 0.0f,
					0.0f, HUDWARP_CONTENT_SCALE, 0.0f, 0.0f,
					0.0f, 0.0f, 1.0f, 0.0f,
					0.0f, 0.0f, 0.0f, 1.0f);
				pThis->PushMatrixMult(MATERIAL_PROJECTION, matProjectionScale);
				s_bRedirecting.store(true, std::memory_order_relaxed);
			}
		}

		return;
	}

	if (nColor == HUDWARP_END_MARKER)
	{
		if (s_bRedirecting.exchange(false, std::memory_order_relaxed))
		{
			pThis->PopMatrix(MATERIAL_PROJECTION);

			if (CHudwarpProcess* const pProcess = s_pHudwarpProcess.load(std::memory_order_acquire))
				pProcess->Finish(HudwarpRender_GetSettings());
		}

		return;
	}

	if (WorldBorderGlow_ExecuteMarker(nColor, pszName))
		return;

	s_pfnBeginPIXEvent(pThis, nColor, pszName);
}

//-----------------------------------------------------------------------------
// Purpose: creates the warp process for a new device
//-----------------------------------------------------------------------------
static void HudwarpRender_OnDeviceReady(ID3D11Device* const pDevice)
{
	ID3D11DeviceContext* const pContext = ShaderDevice_GetImmediateContext();

	if (!pDevice || !pContext)
		return;

	CHudwarpProcess* const pProcess = new CHudwarpProcess(pDevice, pContext);

	if (!pProcess->IsValid())
	{
		Warning(eDLL_T::MS, "GPU HUD warp: shader or resource creation failed; using the CPU warp for this device\n");
		delete pProcess;
		return;
	}

	delete s_pHudwarpProcess.exchange(pProcess, std::memory_order_acq_rel);
}

//-----------------------------------------------------------------------------
// Purpose: releases the warp process before the device resources go away
//-----------------------------------------------------------------------------
static void HudwarpRender_OnDeviceShutdown()
{
	delete s_pHudwarpProcess.exchange(nullptr, std::memory_order_acq_rel);
}

///////////////////////////////////////////////////////////////////////////////
// This unique retail stub is `ret 0` followed by padding; Detours consumes
// the two checked INT3 bytes to form its five-byte entry patch. Adjacent
// render-context methods have separate stubs and are not intercepted.
DECLARE_HOOK(VHudwarpRender_BeginPIXEvent, "materialsystem_dx11.dll + 0xACE70 : C2 00 00 CC CC",
	&s_pfnBeginPIXEvent, static_cast<BeginPIXEvent_t>(&CMatRenderContext::BeginPIXEvent),
	[] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT_RELIESON("materialsystem_dx11.dll", VHudwarpRenderPatches, HookBinding_VHudwarpRender_BeginPIXEvent, [](CModule&)
{
	ShaderDevice_AddReadyCallback(&HudwarpRender_OnDeviceReady);
	ShaderDevice_AddShutdownCallback(&HudwarpRender_OnDeviceShutdown);
});
