//=============================================================================//
//
// Purpose: D3D11 device lifecycle callbacks and the GPU count clamp.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"

// GPU count Present needs at least: it is the divisor of the frame timing
// ring index.
constexpr unsigned int SHADERDEVICE_MIN_GPU_COUNT = 1;

//-----------------------------------------------------------------------------
// Purpose: callback lists; function-local so static initializers in other
//          translation units can register before this one is initialized
//-----------------------------------------------------------------------------
static std::vector<ShaderDeviceReadyCallback_t>& ShaderDevice_ReadyCallbacks()
{
	static std::vector<ShaderDeviceReadyCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<ShaderDeviceCallback_t>& ShaderDevice_ShutdownCallbacks()
{
	static std::vector<ShaderDeviceCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<ShaderDeviceCallback_t>& ShaderDevice_ShutdownCompleteCallbacks()
{
	static std::vector<ShaderDeviceCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<ShaderDeviceCallback_t>& ShaderDevice_PresentBeforeCallbacks()
{
	static std::vector<ShaderDeviceCallback_t> s_Callbacks;
	return s_Callbacks;
}

static std::vector<ShaderDeviceCallback_t>& ShaderDevice_PresentAfterCallbacks()
{
	static std::vector<ShaderDeviceCallback_t> s_Callbacks;
	return s_Callbacks;
}

void ShaderDevice_AddReadyCallback(const ShaderDeviceReadyCallback_t pCallback)
{
	Assert(pCallback);
	ShaderDevice_ReadyCallbacks().push_back(pCallback);
}

void ShaderDevice_AddShutdownCallback(const ShaderDeviceCallback_t pCallback)
{
	Assert(pCallback);
	ShaderDevice_ShutdownCallbacks().push_back(pCallback);
}

void ShaderDevice_AddShutdownCompleteCallback(const ShaderDeviceCallback_t pCallback)
{
	Assert(pCallback);
	ShaderDevice_ShutdownCompleteCallbacks().push_back(pCallback);
}

void ShaderDevice_AddPresentCallbacks(const ShaderDeviceCallback_t pBefore, const ShaderDeviceCallback_t pAfter)
{
	Assert(pBefore && pAfter);
	ShaderDevice_PresentBeforeCallbacks().push_back(pBefore);
	ShaderDevice_PresentAfterCallbacks().push_back(pAfter);
}

ID3D11Device* ShaderDevice_GetDevice()
{
	return g_ppD3DDevice ? *g_ppD3DDevice : nullptr;
}

ID3D11DeviceContext* ShaderDevice_GetImmediateContext()
{
	return g_ppD3DImmediateContext ? *g_ppD3DImmediateContext : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: runs the engine's device init, then the ready callbacks
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDevice_InitDevice, "materialsystem_dx11.dll + 0x5F250 : 4C 8B DC 49 89 5B 10 49 89 6B 18 49 89 73 20 57 48 83 EC 50",
	[](auto& hook, void* hWnd, int nAdapter, const void* pMode) -> bool
{
	const bool bResult = hook.Original(hWnd, nAdapter, pMode);

	if (bResult)
	{
		ID3D11Device* const pDevice = ShaderDevice_GetDevice();

		for (const ShaderDeviceReadyCallback_t pCallback : ShaderDevice_ReadyCallbacks())
			pCallback(pDevice);
	}

	return bResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: runs the shutdown callbacks, the engine's device shutdown, then
//          the shutdown complete callbacks
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDevice_ShutdownDevice, "materialsystem_dx11.dll + 0x5F5E0 : 40 53 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? FF 50 18",
	[](auto& hook) -> void*
{
	for (const ShaderDeviceCallback_t pCallback : ShaderDevice_ShutdownCallbacks())
		pCallback();

	void* const pResult = hook.Original();

	for (const ShaderDeviceCallback_t pCallback : ShaderDevice_ShutdownCompleteCallbacks())
		pCallback();

	return pResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: brackets the engine's present with the present callbacks
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDevice_Present, "materialsystem_dx11.dll + 0x5CF20 : 48 89 5C 24 08 48 89 74 24 10 57 48 81 EC 80 00 00 00",
	[](auto& hook) -> void*
{
	for (const ShaderDeviceCallback_t pCallback : ShaderDevice_PresentBeforeCallbacks())
		pCallback();

	void* const pResult = hook.Original();

	for (const ShaderDeviceCallback_t pCallback : ShaderDevice_PresentAfterCallbacks())
		pCallback();

	return pResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: keeps the GPU count at 1 or more. The AMD AGS path stores the
//          CrossFire GPU count unchanged when the driver reports 0 (it only
//          logs "GPU INIT : Crossfire Active Count 0"), and '-gpucount 0' is
//          stored as given; Present then divides by zero. The NVAPI path
//          already clamps 0 to 1.
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDeviceMgr_InitAdapterInfo, "materialsystem_dx11.dll + 0x5C140 : 40 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 20 FE FF FF",
	[](auto& hook) -> bool
{
	const bool bResult = hook.Original();

	if (*g_pnGPUCount < SHADERDEVICE_MIN_GPU_COUNT)
	{
		DevMsg(eDLL_T::MS, "GPU count reported as %u; using %u\n", *g_pnGPUCount, SHADERDEVICE_MIN_GPU_COUNT);
		*g_pnGPUCount = SHADERDEVICE_MIN_GPU_COUNT;
	}

	return bResult;
}, [] { return !IsDedicated(); });

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("materialsystem_dx11.dll", VShaderDeviceDx11Bindings, [](CModule&)
{
	g_ppD3DDevice = g_MaterialSystemDll.Offset(0x1C1D80).RCast<ID3D11Device**>();
	g_ppD3DImmediateContext = g_MaterialSystemDll.Offset(0x1C1D88).RCast<ID3D11DeviceContext**>();
	g_pnGPUCount = g_MaterialSystemDll.Offset(0x1D26A8).RCast<unsigned int*>();
	LogVarAdr("g_ppD3DDevice", g_ppD3DDevice);
	LogVarAdr("g_ppD3DImmediateContext", g_ppD3DImmediateContext);
	LogVarAdr("g_pnGPUCount", g_pnGPUCount);
});

