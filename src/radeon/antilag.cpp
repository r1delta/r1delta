//===========================================================================//
//
// Purpose: AMD Anti-Lag 2 utilities
//
//===========================================================================//
#include "core/stdafx.h"
#include "antilag.h"
#include "tier1/convar.h"
#include "geforce/gpu_latency.h"
#include <d3d11.h>
#include <dxgi.h>
#include "radeon/ffx_antilag2_dx11.h"

static bool s_LowLatencySDKEnabled = false;

// This will be true if the call to 'AMD::AntiLag2DX11::Initialize' succeeds.
static std::atomic<bool> s_LowLatencyAvailable = false;

static AMD::AntiLag2DX11::Context s_LowLatencyContext = {};
static UINT s_AdapterVendorID = 0;
static constexpr UINT AMD_VENDOR_ID = 0x1002;
static SRWLOCK s_ContextLock = SRWLOCK_INIT;
static ID3D11Device* s_pAntiLagDevice = nullptr;
static bool s_bInitAttempted = false;
static HRESULT s_hrInitialization = S_OK;
static HRESULT s_hrLastUpdate = S_OK;
static ConVar* s_pAntiLagUseLowLatency = nullptr;

static void AntiLag_Log(const char* const pszFormat, ...)
{
	char szMessage[512];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf_s(szMessage, sizeof(szMessage), _TRUNCATE, pszFormat, args);
	va_end(args);
	OutputDebugStringA(szMessage);
}

//-----------------------------------------------------------------------------
// Purpose: enable/disable low latency SDK
// Input  : enable - 
//-----------------------------------------------------------------------------
void Radeon_EnableLowLatencySDK(const bool enable)
{
	s_LowLatencySDKEnabled = enable;
}

//-----------------------------------------------------------------------------
// Purpose: whether we should run the low latency SDK
//-----------------------------------------------------------------------------
bool Radeon_IsLowLatencySDKAvailable(void)
{
	// NOTE: don't check on s_LowLatencySDKEnabled here as this needs to be
	// provided to the driver itself.
	if (!s_LowLatencyAvailable)
		return false;

	// Only run on AMD display drivers; NVIDIA and Intel are not
	// supported by AMD Anti-Lag 2.
	return s_AdapterVendorID == AMD_VENDOR_ID;
}

//-----------------------------------------------------------------------------
// Purpose: initialize the low latency SDK
//-----------------------------------------------------------------------------
bool Radeon_InitLowLatencySDK(void)
{
	s_hrInitialization = AMD::AntiLag2DX11::Initialize(&s_LowLatencyContext);
	if (s_hrInitialization == S_OK)
		s_LowLatencyAvailable = true;

	return s_LowLatencyAvailable;
}

//-----------------------------------------------------------------------------
// Purpose: shutdown the low latency SDK
//-----------------------------------------------------------------------------
void Radeon_ShutdownLowLatencySDK()
{
	const ULONG nReferences = AMD::AntiLag2DX11::DeInitialize(&s_LowLatencyContext);
	s_LowLatencyAvailable = false;
	if (nReferences != 0)
		AntiLag_Log("[r1delta_antilag] driver interface retained %lu reference(s) during shutdown\n", nReferences);
}

//-----------------------------------------------------------------------------
// Purpose: runs a frame of the low latency sdk
// Input  : maxFPS              - 
//-----------------------------------------------------------------------------
void Radeon_RunLowLatencyFrame(const unsigned int maxFPS)
{
	Assert(Radeon_IsLowLatencySDKAvailable());
	const HRESULT hr = AMD::AntiLag2DX11::Update(&s_LowLatencyContext, s_LowLatencySDKEnabled, maxFPS);
	if (FAILED(hr) && hr != s_hrLastUpdate)
		AntiLag_Log("[r1delta_antilag] Anti-Lag 2 frame update failed: HRESULT=0x%08lX\n", static_cast<unsigned long>(hr));
	s_hrLastUpdate = hr;
}

static bool AntiLag_IsAmdDevice(ID3D11Device* const pDevice, UINT& nVendorId)
{
	nVendorId = 0;
	IDXGIDevice* pDXGIDevice = nullptr;
	if (FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pDXGIDevice))))
		return false;

	IDXGIAdapter* pAdapter = nullptr;
	const HRESULT hrAdapter = pDXGIDevice->GetAdapter(&pAdapter);
	pDXGIDevice->Release();
	if (FAILED(hrAdapter) || !pAdapter)
		return false;

	DXGI_ADAPTER_DESC desc = {};
	const HRESULT hrDesc = pAdapter->GetDesc(&desc);
	pAdapter->Release();
	if (FAILED(hrDesc))
		return false;

	nVendorId = desc.VendorId;
	return nVendorId == AMD_VENDOR_ID;
}

static void AntiLag_ResetContextLocked()
{
	s_LowLatencyAvailable = false;
	if (s_LowLatencyContext.m_pAntiLagAPI)
	{
		Radeon_EnableLowLatencySDK(false);
		AMD::AntiLag2DX11::Update(&s_LowLatencyContext, false, 0);
		Radeon_ShutdownLowLatencySDK();
	}
	s_pAntiLagDevice = nullptr;
	s_AdapterVendorID = 0;
	s_bInitAttempted = false;
	s_hrLastUpdate = S_OK;
}

void AntiLag_RegisterConVars()
{
	s_pAntiLagUseLowLatency = new ConVar("gfx_ffxUseLowLatency", "0", FCVAR_CLIENTDLL | FCVAR_RELEASE,
		"Enable AMD Radeon Anti-Lag 2 low-latency mode. Off by default and not saved in the profile.");
}

void AntiLag_OnDeviceReady(ID3D11Device* const pDevice)
{
	if (!pDevice)
		return;

	AcquireSRWLockExclusive(&s_ContextLock);
	if (s_pAntiLagDevice != pDevice)
		AntiLag_ResetContextLocked();
	if (s_bInitAttempted)
	{
		ReleaseSRWLockExclusive(&s_ContextLock);
		return;
	}

	s_pAntiLagDevice = pDevice;
	s_bInitAttempted = true;
	if (!AntiLag_IsAmdDevice(pDevice, s_AdapterVendorID))
	{
		AntiLag_Log("[r1delta_antilag] active adapter vendor 0x%04X; Anti-Lag 2 inactive\n", s_AdapterVendorID);
		ReleaseSRWLockExclusive(&s_ContextLock);
		return;
	}

	if (Radeon_InitLowLatencySDK())
		AntiLag_Log("[r1delta_antilag] AMD Radeon Anti-Lag 2 initialized\n");
	else
		AntiLag_Log("[r1delta_antilag] Anti-Lag 2 initialization failed: HRESULT=0x%08lX\n", static_cast<unsigned long>(s_hrInitialization));
	ReleaseSRWLockExclusive(&s_ContextLock);
}

void AntiLag_BeforeInputPoll()
{
	if (!s_LowLatencyAvailable.load(std::memory_order_acquire))
		return;

	AcquireSRWLockExclusive(&s_ContextLock);
	if (Radeon_IsLowLatencySDKAvailable())
	{
		Radeon_EnableLowLatencySDK(s_pAntiLagUseLowLatency->GetInt() != 0);
		Radeon_RunLowLatencyFrame(static_cast<unsigned int>(GpuLatency_GetFrameRateLimit()));
	}
	ReleaseSRWLockExclusive(&s_ContextLock);
}

void AntiLag_OnDeviceShutdown()
{
	AcquireSRWLockExclusive(&s_ContextLock);
	AntiLag_ResetContextLocked();
	ReleaseSRWLockExclusive(&s_ContextLock);
}
