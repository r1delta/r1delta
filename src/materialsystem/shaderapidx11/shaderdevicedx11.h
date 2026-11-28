//===========================================================================//
//
// Purpose: D3D11 device lifecycle of the material system: device ready,
//          device shutdown and frame present, as callbacks for the SDK's
//          rendering systems (GPU HUD warp, NVIDIA Reflex, AMD Anti-Lag 2,
//          graphics flight recorder), plus the GPU count clamp.
//
//===========================================================================//
#ifndef SHADERDEVICEDX11_H
#define SHADERDEVICEDX11_H

struct ID3D11Device;
struct ID3D11DeviceContext;

//-----------------------------------------------------------------------------
// Callback registration. Register from a hook context's Detour (client only);
// the lists are not locked and must be complete before the device exists.
//-----------------------------------------------------------------------------
typedef void (*ShaderDeviceReadyCallback_t)(ID3D11Device* pDevice);
typedef void (*ShaderDeviceCallback_t)(void);

// After CShaderDeviceDx11::InitDevice created the swap chain and every device
// resource the engine owns. Runs on the thread that initializes the device.
void ShaderDevice_AddReadyCallback(const ShaderDeviceReadyCallback_t pCallback);

// Before CShaderDeviceDx11::ShutdownDevice releases the swap chain and the
// device resources (mode change, device reset, exit), while the device and
// its immediate context are still alive.
void ShaderDevice_AddShutdownCallback(const ShaderDeviceCallback_t pCallback);

// After CShaderDeviceDx11::ShutdownDevice returned.
void ShaderDevice_AddShutdownCompleteCallback(const ShaderDeviceCallback_t pCallback);

// Around the swap chain Present of CShaderDeviceDx11::Present. Runs on the
// thread that issues the D3D11 calls (the render thread when the material
// system is queued).
void ShaderDevice_AddPresentCallbacks(const ShaderDeviceCallback_t pBefore, const ShaderDeviceCallback_t pAfter);

// The engine's D3D11 device and immediate context; null before device
// creation and after the final disconnect.
ID3D11Device* ShaderDevice_GetDevice();
ID3D11DeviceContext* ShaderDevice_GetImmediateContext();

// ID3D11Device* and ID3D11DeviceContext* the material system created.
inline ID3D11Device** g_ppD3DDevice;
inline ID3D11DeviceContext** g_ppD3DImmediateContext;

// Number of GPUs in the multi-GPU group; Present divides its frame ring index
// by it.
inline unsigned int* g_pnGPUCount;


#endif // SHADERDEVICEDX11_H
