//===========================================================================//
//
// Purpose: NVIDIA Reflex utilities
//
//===========================================================================//
#include "core/stdafx.h"
#include "reflex.h"
#include "tier1/convar.h"
#include "geforce/gpu_latency.h"
#include "thirdparty/nvapi/pclstats.h"

PCLSTATS_DEFINE();

static decltype(&NvAPI_D3D_SetSleepMode) s_pfnSetSleepMode = nullptr;
static decltype(&NvAPI_D3D_Sleep) s_pfnSleep = nullptr;
static decltype(&NvAPI_D3D_SetLatencyMarker) s_pfnSetLatencyMarker = nullptr;
static std::once_flag s_NvApiInitOnce;
static std::atomic<bool> s_bNvApiReady = false;
static std::atomic<UINT> s_AdapterVendorID = 0;
static constexpr UINT NVIDIA_VENDOR_ID = 0x10DE;
static std::atomic<int> s_nMarkerErrorLogBudget = 4;

static void Reflex_Log(const char* const pszFormat, ...)
{
	char szMessage[512];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf_s(szMessage, sizeof(szMessage), _TRUNCATE, pszFormat, args);
	va_end(args);
	OutputDebugStringA(szMessage);
}

static std::atomic<bool> s_LowLatencySDKEnabled = false;

static std::atomic<bool> s_LowLatencyAvailable = false;

// If false, the system will call 'NvAPI_D3D_SetSleepMode' to update the parameters.
static std::atomic<bool> s_ReflexModeInfoUpToDate = false;

// This is 'NVAPI_OK' If the call to 'NvAPI_D3D_SetSleepMode' was successful.
// If not, the Low Latency SDK will not run.
static std::atomic<NvAPI_Status> s_ReflexModeUpdateStatus = NVAPI_ERROR;

// True if the PCL stats system was initialized.
bool g_PCLStatsAvailable = false;

//-----------------------------------------------------------------------------
// Purpose: enable/disable low latency SDK
// Input  : enable - 
//-----------------------------------------------------------------------------
void GeForce_EnableLowLatencySDK(const bool enable)
{
	s_LowLatencySDKEnabled = enable;
}

//-----------------------------------------------------------------------------
// Purpose: whether we should run the low latency SDK
//-----------------------------------------------------------------------------
bool GeForce_IsLowLatencySDKAvailable(void)
{
	if (!s_LowLatencySDKEnabled || !s_LowLatencyAvailable)
		return false;

	// Only run on NVIDIA display drivers; AMD and Intel are not
	// supported by NVIDIA Reflex.
	return s_AdapterVendorID == NVIDIA_VENDOR_ID;
}

//-----------------------------------------------------------------------------
// Purpose: initialize the low latency SDK
//-----------------------------------------------------------------------------
bool GeForce_InitLowLatencySDK(void)
{
	s_LowLatencyAvailable = s_bNvApiReady.load(std::memory_order_acquire);
	return s_LowLatencyAvailable;
}

//-----------------------------------------------------------------------------
// Purpose: shutdown the low latency SDK
//-----------------------------------------------------------------------------
void GeForce_ShutdownLowLatencySDK(void)
{
	s_LowLatencyAvailable = false;
}

//-----------------------------------------------------------------------------
// Purpose: mark the parameters as out-of-date; force update next frame
//-----------------------------------------------------------------------------
void GeForce_MarkLowLatencyParametersOutOfDate(void)
{
	s_ReflexModeInfoUpToDate = false;
}

//-----------------------------------------------------------------------------
// Purpose: mark the parameters as up-to-date
//-----------------------------------------------------------------------------
void GeForce_MarkLowLatencyParametersUpToDate(void)
{
	s_ReflexModeInfoUpToDate = true;
}

//-----------------------------------------------------------------------------
// Purpose: has the user requested any changes to the low latency parameters?
//-----------------------------------------------------------------------------
bool GeForce_HasPendingLowLatencyParameterUpdates(void)
{
	return s_ReflexModeInfoUpToDate == false;
}

//-----------------------------------------------------------------------------
// Purpose: returns whether the call to 'NvAPI_D3D_SetSleepMode' was successful
//-----------------------------------------------------------------------------
bool GeForce_ParameterUpdateWasSuccessful(void)
{
	return s_ReflexModeUpdateStatus == NvAPI_Status::NVAPI_OK;
}

//-----------------------------------------------------------------------------
// Purpose: updates the low latency parameters
// Input  : *device              - 
//          useLowLatencyMode    - 
//          useLowLatencyBoost   - 
//          useMarkersToOptimize - 
//          maxFramesPerSecond   - 
//-----------------------------------------------------------------------------
void GeForce_UpdateLowLatencyParameters(IUnknown* const device, const bool useLowLatencyMode,
	const bool useLowLatencyBoost, const bool useMarkersToOptimize,
	const float maxFramesPerSecond)
{
	Assert(device);
	Assert(std::isfinite(maxFramesPerSecond));

	NV_SET_SLEEP_MODE_PARAMS params = {};
	params.version = NV_SET_SLEEP_MODE_PARAMS_VER1;

	params.bLowLatencyMode = useLowLatencyMode;
	params.bLowLatencyBoost = useLowLatencyMode && useLowLatencyBoost;
	params.minimumIntervalUs = maxFramesPerSecond > 0
		? (NvU32)((1000.0f / maxFramesPerSecond) * 1000.0f)
		: 0;
	params.bUseMarkersToOptimize = useMarkersToOptimize;

	s_ReflexModeUpdateStatus = s_pfnSetSleepMode(device, &params);
	GeForce_MarkLowLatencyParametersUpToDate();
}

//-----------------------------------------------------------------------------
// Purpose: runs a frame of the low latency sdk
// Input  : *device              - 
//-----------------------------------------------------------------------------
void GeForce_RunLowLatencyFrame(IUnknown* const device)
{
	Assert(device);

	if (GeForce_ParameterUpdateWasSuccessful())
		s_pfnSleep(device);
}

//-----------------------------------------------------------------------------
// Purpose: sets the latency marker
// Input  : *device        - 
//          frameNumber    - 
//          markerType     - 
//-----------------------------------------------------------------------------
void GeForce_SetLatencyMarker(IUnknown* const device,
	const NV_LATENCY_MARKER_TYPE markerType, const NvU64 frameID)
{
	Assert(device);

	if (GeForce_ParameterUpdateWasSuccessful() && GeForce_IsLowLatencySDKAvailable())
	{
		NV_LATENCY_MARKER_PARAMS params = {};
		params.version = NV_LATENCY_MARKER_PARAMS_VER1;
		params.frameID = frameID;
		params.markerType = markerType;

		const NvAPI_Status status = s_pfnSetLatencyMarker(device, &params);
		if (status != NVAPI_OK && s_nMarkerErrorLogBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
			Reflex_Log("[r1delta_reflex] NvAPI_D3D_SetLatencyMarker failed: type=%d frame=%llu status=%d\n",
				static_cast<int>(markerType), static_cast<unsigned long long>(frameID), status);
	}

	if (g_PCLStatsAvailable)
	{
		// PCLStats runs separately and is supported on non-NVIDIA hardware.
		PCLSTATS_MARKER(markerType, frameID);
	}
}

static ConVar* s_pUseLowLatency = nullptr;
static ConVar* s_pUseLowLatencyBoost = nullptr;
static ConVar* s_pUseMarkersToOptimize = nullptr;
static std::atomic<ID3D11Device*> s_pDevice = nullptr;
static SRWLOCK s_ParameterLock = SRWLOCK_INIT;
static bool s_bHaveLastParameters = false;
static bool s_bLastLowLatency = false;
static bool s_bLastBoost = false;
static bool s_bLastMarkers = false;
static float s_flLastFrameRate = 0.0f;

constexpr size_t REFLEX_SUBMITTED_FRAME_CAPACITY = 64;
static std::atomic<uint64> s_nNextFrameId = 0;
static std::atomic<uint64> s_nActiveFrameId = 0;
static std::atomic<uint64> s_nLastSubmittedFrameId = 0;
static std::array<uint64, REFLEX_SUBMITTED_FRAME_CAPACITY> s_SubmittedFrames = {};
static std::atomic<uint64> s_nSubmittedWrite = 0;
static std::atomic<uint64> s_nSubmittedRead = 0;
static uint64 s_nPresentFrameId = 0;
static ID3D11Device* s_pPresentDevice = nullptr;

static void Reflex_InitNvApi()
{
	const HMODULE hNvApi = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!hNvApi)
	{
		Reflex_Log("[r1delta_reflex] nvapi64.dll unavailable; Reflex disabled\n");
		return;
	}

	typedef void* (__cdecl* NvApiQueryInterface_t)(NvU32);
	const auto pfnQueryInterface = reinterpret_cast<NvApiQueryInterface_t>(GetProcAddress(hNvApi, "nvapi_QueryInterface"));
	if (!pfnQueryInterface)
	{
		Reflex_Log("[r1delta_reflex] nvapi_QueryInterface unavailable; Reflex disabled\n");
		FreeLibrary(hNvApi);
		return;
	}

	const auto pfnInitialize = reinterpret_cast<decltype(&NvAPI_Initialize)>(pfnQueryInterface(0x0150E828));
	const auto pfnSetSleepMode = reinterpret_cast<decltype(s_pfnSetSleepMode)>(pfnQueryInterface(0xAC1CA9E0));
	const auto pfnSleep = reinterpret_cast<decltype(s_pfnSleep)>(pfnQueryInterface(0x852CD1D2));
	const auto pfnSetLatencyMarker = reinterpret_cast<decltype(s_pfnSetLatencyMarker)>(pfnQueryInterface(0xD9984C05));
	if (!pfnInitialize || !pfnSetSleepMode || !pfnSleep || !pfnSetLatencyMarker)
	{
		Reflex_Log("[r1delta_reflex] required NVAPI Reflex interfaces unavailable\n");
		FreeLibrary(hNvApi);
		return;
	}

	const NvAPI_Status status = pfnInitialize();
	if (status != NVAPI_OK)
	{
		Reflex_Log("[r1delta_reflex] NvAPI_Initialize failed: status=%d\n", status);
		FreeLibrary(hNvApi);
		return;
	}

	// Kept loaded for the process lifetime: unloading it from process detach
	// would call into the driver under the loader lock.
	s_pfnSetSleepMode = pfnSetSleepMode;
	s_pfnSleep = pfnSleep;
	s_pfnSetLatencyMarker = pfnSetLatencyMarker;
	s_bNvApiReady.store(true, std::memory_order_release);
	Reflex_Log("[r1delta_reflex] NVIDIA Reflex interfaces initialized\n");
}

static UINT Reflex_GetAdapterVendorID(ID3D11Device* const pDevice)
{
	IDXGIDevice* pDXGIDevice = nullptr;
	if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pDXGIDevice))))
		return 0;
	IDXGIAdapter* pAdapter = nullptr;
	const HRESULT hrAdapter = pDXGIDevice->GetAdapter(&pAdapter);
	pDXGIDevice->Release();
	if (FAILED(hrAdapter) || !pAdapter)
		return 0;
	DXGI_ADAPTER_DESC desc = {};
	const HRESULT hrDesc = pAdapter->GetDesc(&desc);
	pAdapter->Release();
	return SUCCEEDED(hrDesc) ? desc.VendorId : 0;
}

static bool Reflex_UpdateParameters(ID3D11Device* const pExpectedDevice)
{
	if (!pExpectedDevice || !s_bNvApiReady.load(std::memory_order_acquire))
		return false;
	AcquireSRWLockExclusive(&s_ParameterLock);
	if (s_pDevice.load(std::memory_order_acquire) != pExpectedDevice)
	{
		ReleaseSRWLockExclusive(&s_ParameterLock);
		return false;
	}

	const bool lowLatency = s_pUseLowLatency->GetInt() != 0;
	const bool boost = lowLatency && s_pUseLowLatencyBoost->GetInt() != 0;
	const bool markers = s_pUseMarkersToOptimize->GetInt() != 0;
	const float frameRate = GpuLatency_GetFrameRateLimit();
	const bool changed = !s_bHaveLastParameters || lowLatency != s_bLastLowLatency ||
		boost != s_bLastBoost || markers != s_bLastMarkers || frameRate != s_flLastFrameRate;
	if (changed || GeForce_HasPendingLowLatencyParameterUpdates())
	{
		const NvAPI_Status previous = s_ReflexModeUpdateStatus;
		GeForce_UpdateLowLatencyParameters(pExpectedDevice, lowLatency, boost, markers, frameRate);
		s_bLastLowLatency = lowLatency;
		s_bLastBoost = boost;
		s_bLastMarkers = markers;
		s_flLastFrameRate = frameRate;
		s_bHaveLastParameters = true;
		const NvAPI_Status status = s_ReflexModeUpdateStatus;
		if (status != NVAPI_OK && status != previous)
			Reflex_Log("[r1delta_reflex] NvAPI_D3D_SetSleepMode failed: status=%d\n", status);
	}
	ReleaseSRWLockExclusive(&s_ParameterLock);
	return GeForce_ParameterUpdateWasSuccessful();
}

static ID3D11Device* Reflex_GetMarkerDevice()
{
	ID3D11Device* const pDevice = s_pDevice.load(std::memory_order_acquire);
	if (!pDevice || !GeForce_IsLowLatencySDKAvailable() || !GeForce_ParameterUpdateWasSuccessful())
		return nullptr;
	return pDevice;
}

static void Reflex_PushSubmittedFrame(const uint64 nFrameId)
{
	const uint64 nWrite = s_nSubmittedWrite.load(std::memory_order_relaxed);
	const uint64 nRead = s_nSubmittedRead.load(std::memory_order_acquire);
	if (nWrite - nRead >= REFLEX_SUBMITTED_FRAME_CAPACITY)
	{
		Reflex_Log("[r1delta_reflex] render queue exceeded marker capacity; frame %llu untracked\n", static_cast<unsigned long long>(nFrameId));
		return;
	}
	s_SubmittedFrames[nWrite % REFLEX_SUBMITTED_FRAME_CAPACITY] = nFrameId;
	s_nSubmittedWrite.store(nWrite + 1, std::memory_order_release);
}

static uint64 Reflex_PopSubmittedFrame()
{
	const uint64 nRead = s_nSubmittedRead.load(std::memory_order_relaxed);
	const uint64 nWrite = s_nSubmittedWrite.load(std::memory_order_acquire);
	if (nRead == nWrite)
		return 0;
	const uint64 nFrameId = s_SubmittedFrames[nRead % REFLEX_SUBMITTED_FRAME_CAPACITY];
	s_nSubmittedRead.store(nRead + 1, std::memory_order_release);
	return nFrameId;
}

void Reflex_RegisterConVars()
{
	s_pUseLowLatency = new ConVar("gfx_nvnUseLowLatency", "0", FCVAR_CLIENTDLL | FCVAR_RELEASE,
		"Enable NVIDIA Reflex Low Latency mode. Off by default and not saved in the profile.");
	s_pUseLowLatencyBoost = new ConVar("gfx_nvnUseLowLatencyBoost", "0", FCVAR_CLIENTDLL | FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
		"Enable NVIDIA Reflex Low Latency Boost.");
	s_pUseMarkersToOptimize = new ConVar("gfx_nvnUseMarkersToOptimize", "0", FCVAR_CLIENTDLL | FCVAR_RELEASE,
		"Allow NVIDIA Reflex latency markers to optimize scheduling. Disabled by default because it can cause rubber-banding on some hardware.");
}

void Reflex_OnDeviceReady(ID3D11Device* const pDevice)
{
	if (!pDevice)
		return;
	std::call_once(s_NvApiInitOnce, &Reflex_InitNvApi);
	if (!s_bNvApiReady.load(std::memory_order_acquire))
		return;
	AcquireSRWLockExclusive(&s_ParameterLock);
	s_AdapterVendorID = Reflex_GetAdapterVendorID(pDevice);
	GeForce_EnableLowLatencySDK(true);
	GeForce_InitLowLatencySDK();
	s_pDevice.store(pDevice, std::memory_order_release);
	s_bHaveLastParameters = false;
	s_ReflexModeUpdateStatus = NVAPI_ERROR;
	GeForce_MarkLowLatencyParametersOutOfDate();
	ReleaseSRWLockExclusive(&s_ParameterLock);
}

void Reflex_OnDeviceShutdown()
{
	AcquireSRWLockExclusive(&s_ParameterLock);
	ID3D11Device* const pDevice = s_pDevice.exchange(nullptr, std::memory_order_acq_rel);
	if (pDevice && s_bNvApiReady.load(std::memory_order_acquire))
	{
		NV_SET_SLEEP_MODE_PARAMS parameters = {};
		parameters.version = NV_SET_SLEEP_MODE_PARAMS_VER1;
		s_pfnSetSleepMode(pDevice, &parameters);
	}
	GeForce_ShutdownLowLatencySDK();
	s_bHaveLastParameters = false;
	s_ReflexModeUpdateStatus = NVAPI_ERROR;
	GeForce_MarkLowLatencyParametersOutOfDate();
	ReleaseSRWLockExclusive(&s_ParameterLock);
	s_nActiveFrameId.store(0, std::memory_order_release);
	s_nLastSubmittedFrameId.store(0, std::memory_order_release);
	s_nSubmittedRead.store(s_nSubmittedWrite.load(std::memory_order_acquire), std::memory_order_release);
}

void Reflex_BeginSimulation()
{
	ID3D11Device* const pDevice = Reflex_GetMarkerDevice();
	if (!pDevice)
	{
		s_nActiveFrameId.store(0, std::memory_order_release);
		return;
	}
	const uint64 nFrameId = s_nNextFrameId.fetch_add(1, std::memory_order_acq_rel) + 1;
	s_nActiveFrameId.store(nFrameId, std::memory_order_release);
	GeForce_SetLatencyMarker(pDevice, SIMULATION_START, nFrameId);
}

void Reflex_EndSimulationAndBeginRenderSubmit()
{
	const uint64 nFrameId = s_nActiveFrameId.exchange(0, std::memory_order_acq_rel);
	if (!nFrameId)
		return;
	// _Host_RunFrame_Render can run more than once per frame; mark it once.
	if (s_nLastSubmittedFrameId.exchange(nFrameId, std::memory_order_acq_rel) == nFrameId)
		return;
	ID3D11Device* const pDevice = Reflex_GetMarkerDevice();
	if (!pDevice)
		return;
	GeForce_SetLatencyMarker(pDevice, SIMULATION_END, nFrameId);
	GeForce_SetLatencyMarker(pDevice, RENDERSUBMIT_START, nFrameId);
	Reflex_PushSubmittedFrame(nFrameId);
}

void Reflex_Sleep()
{
	ID3D11Device* const pDevice = s_pDevice.load(std::memory_order_acquire);
	if (Reflex_UpdateParameters(pDevice))
		GeForce_RunLowLatencyFrame(pDevice);
}

void Reflex_OnTriggerFlash()
{
	ID3D11Device* const pDevice = Reflex_GetMarkerDevice();
	if (pDevice)
		GeForce_SetLatencyMarker(pDevice, TRIGGER_FLASH, s_nNextFrameId.load(std::memory_order_acquire) + 1);
}

void Reflex_PresentBegin()
{
	s_nPresentFrameId = Reflex_PopSubmittedFrame();
	s_pPresentDevice = s_nPresentFrameId ? Reflex_GetMarkerDevice() : nullptr;
	if (s_pPresentDevice)
	{
		GeForce_SetLatencyMarker(s_pPresentDevice, RENDERSUBMIT_END, s_nPresentFrameId);
		GeForce_SetLatencyMarker(s_pPresentDevice, PRESENT_START, s_nPresentFrameId);
	}
}

void Reflex_PresentEnd()
{
	if (s_pPresentDevice)
		GeForce_SetLatencyMarker(s_pPresentDevice, PRESENT_END, s_nPresentFrameId);
	s_nPresentFrameId = 0;
	s_pPresentDevice = nullptr;
}
