//=============================================================================//
//
// Purpose: Release of D3D11 objects the material system leaks.
//
// InitDevice creates the primary vertex buffer, the tonemap histogram vertex
// buffer, two tonemap constant buffers and three D3D11_QUERY_EVENT queries;
// device creation queries an IDXGIDevice and takes the IDXGIFactory of its
// adapter. The engine never releases any of them: the tonemap shutdown
// memsets its state block (dropping the vertex buffer handle and both
// constant buffer pointers), the device resource shutdown destroys only the
// index buffer pool, and the final disconnect releases only the immediate
// context and the device. These references prevent the driver from finishing teardown.
// The full-screen render target helper also drops the creation reference of
// its stack-local texture after exporting views.
//
// The Coherent UI GT renderer backend (renoir::Dx11Backend) holds device
// children until the module's static destructor deletes it under the loader
// lock (FreeLibrary of the material system). Its release is then the device's
// last, so the driver destroys the device inside DLL_PROCESS_DETACH and waits
// for its worker threads, which cannot exit while the loader lock is held
// (hang), or d3d11.dll is unloaded under a driver thread still returning
// into it (access violation in the unloaded module). The backend is deleted
// at the final disconnect instead, while the main thread holds no lock.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/graphics_flight_recorder.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11_resources.h"

#include <typeinfo>

//-----------------------------------------------------------------------------
// Purpose: destroys a pooled vertex buffer through the engine's pool so its
//          slot and memory accounting stay consistent for a device re-init
//-----------------------------------------------------------------------------
static void ShaderDeviceResources_DestroyVertexBuffer(ShaderVertexBufferPoolHandle_t* const pHandle)
{
	// The destroy clears the index, so a repeated shutdown cannot release twice.
	if (pHandle->m_nPoolIndex)
		v_DestroyVertexBuffer(pHandle);
}

//-----------------------------------------------------------------------------
// Purpose: takes a COM pointer out of an engine slot and releases it
//-----------------------------------------------------------------------------
static void ShaderDeviceResources_ReleaseSlot(IUnknown** const ppSlot)
{
	IUnknown* const pObject = static_cast<IUnknown*>(InterlockedExchangePointer(reinterpret_cast<void* volatile*>(ppSlot), nullptr));

	if (pObject)
		pObject->Release();
}

//-----------------------------------------------------------------------------
// Purpose: deletes the Coherent renderer backend, the last owner of children
//          of the device besides the engine itself
//-----------------------------------------------------------------------------
static void ShaderDeviceResources_DeleteUIGTRendererBackend()
{
	if (typeid(*g_pUIGTMgr) != typeid(UIGTMgr))
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "UIGTMgr instance at %p is not a UIGTMgr\n", static_cast<void*>(g_pUIGTMgr));

	renoir::Dx11Backend* const pBackend = g_pUIGTMgr->RendererBackend();

	if (!pBackend)
		return;

	if (typeid(*pBackend) != typeid(renoir::Dx11Backend))
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "UIGTMgr renderer backend %p is not a renoir::Dx11Backend\n", pBackend);

	// Cleared first, as UIGTMgr::Init does before it deletes a replaced backend.
	g_pUIGTMgr->RendererBackend() = nullptr;
	delete pBackend;
}

//-----------------------------------------------------------------------------
// Purpose: releases the four buffers the device resource shutdown drops
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDevice_ShutdownDeviceResources, "materialsystem_dx11.dll + 0x61D00 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 E8 ?? ?? ?? ??",
	[](auto& hook) -> void*
{
	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::DeviceShutdownBegin);

	// Before the engine body: its tonemap shutdown zeroes these slots.
	ShaderDeviceResources_DestroyVertexBuffer(g_pPrimaryVertexBuffer);
	ShaderDeviceResources_DestroyVertexBuffer(g_pTonemapVertexBuffer);
	ShaderDeviceResources_ReleaseSlot(g_ppTonemapParameterBuffer);
	ShaderDeviceResources_ReleaseSlot(g_ppTonemapScaleBuffer);

	void* const pResult = hook.Original();

	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::DeviceShutdownEnd);
	return pResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: releases the queries, the DXGI interfaces and the Coherent
//          renderer backend before the engine releases the device
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDeviceMgr_ReleaseDevice, "materialsystem_dx11.dll + 0x5CAF0 : 40 56 48 83 EC 20 8B 0D ?? ?? ?? ?? 33 F6 85 C9 0F 84 96 00 00 00",
	[](auto& hook) -> void*
{
	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::DeviceDisconnectBegin);

	ShaderDeviceResources_ReleaseSlot(g_ppFrameQuery);

	for (size_t i = 0; i < FRAME_QUERY_PAIR_COUNT; i++)
		ShaderDeviceResources_ReleaseSlot(&g_ppFrameQueryPair[i]);

	ShaderDeviceResources_ReleaseSlot(g_ppDXGIDevice);
	ShaderDeviceResources_ReleaseSlot(g_ppDXGIFactory);
	ShaderDeviceResources_DeleteUIGTRendererBackend();

	// Flush deferred object destruction while the context and device still live,
	// rather than accumulating driver work inside DestroyDriverInstance.
	if (ID3D11DeviceContext* const pContext = ShaderDevice_GetImmediateContext())
	{
		pContext->ClearState();
		pContext->Flush();
	}

	void* const pResult = hook.Original();

	GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::DeviceDisconnectEnd);
	return pResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: drop the texture creation reference abandoned by the native helper;
//          its exported views keep the texture alive for their own lifetimes
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShaderDevice_CreateFullScreenRenderTarget,
	"materialsystem_dx11.dll + 0x6A9A0 : 4C 8B DC 48 81 EC 98 00 00 00 80 BC 24 C8 00 00 00 00 B8 02",
	[](auto& hook, int nFormat, int nWidth, int nHeight, int64 nUnused,
		int nMipCount, char bExportViews, char bSrgbView, int nFlags,
		ID3D11ShaderResourceView** ppView, ID3D11ShaderResourceView** ppSecondView) -> ID3D11RenderTargetView*
{
	ID3D11RenderTargetView* const pTargetView = hook.Original(nFormat, nWidth, nHeight, nUnused,
		nMipCount, bExportViews, bSrgbView, nFlags, ppView, ppSecondView);
	if (pTargetView)
	{
		ID3D11Resource* pTexture = nullptr;
		pTargetView->GetResource(&pTexture);
		if (pTexture)
		{
			pTexture->Release(); // GetResource reference
			pTexture->Release(); // native creation reference
		}
	}
	return pTargetView;
}, [] { return !IsDedicated(); });


///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("materialsystem_dx11.dll", VShaderDeviceDx11ResourcesBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_MaterialSystemDll, 0x60370, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 0F B7 79 0E").GetPtr(v_DestroyVertexBuffer);
	g_pPrimaryVertexBuffer = g_MaterialSystemDll.Offset(0x29C218).RCast<ShaderVertexBufferPoolHandle_t*>();
	g_pTonemapVertexBuffer = g_MaterialSystemDll.Offset(0x38EC38).RCast<ShaderVertexBufferPoolHandle_t*>();
	g_ppTonemapParameterBuffer = g_MaterialSystemDll.Offset(0x38EC58).RCast<IUnknown**>();
	g_ppTonemapScaleBuffer = g_MaterialSystemDll.Offset(0x38EC60).RCast<IUnknown**>();
	g_ppFrameQuery = g_MaterialSystemDll.Offset(0x2AF198).RCast<IUnknown**>();
	g_ppFrameQueryPair = g_MaterialSystemDll.Offset(0x2AF218).RCast<IUnknown**>();
	g_ppDXGIDevice = g_MaterialSystemDll.Offset(0x1C1D98).RCast<IUnknown**>();
	g_ppDXGIFactory = g_MaterialSystemDll.Offset(0x1C1D90).RCast<IUnknown**>();
	g_pUIGTMgr = g_MaterialSystemDll.Offset(0x2A9630).RCast<UIGTMgr*>();
	LogFunAdr("DestroyVertexBuffer", v_DestroyVertexBuffer);
	LogVarAdr("g_pPrimaryVertexBuffer", g_pPrimaryVertexBuffer);
	LogVarAdr("g_pTonemapVertexBuffer", g_pTonemapVertexBuffer);
	LogVarAdr("g_ppTonemapParameterBuffer", g_ppTonemapParameterBuffer);
	LogVarAdr("g_ppTonemapScaleBuffer", g_ppTonemapScaleBuffer);
	LogVarAdr("g_ppFrameQuery", g_ppFrameQuery);
	LogVarAdr("g_ppFrameQueryPair", g_ppFrameQueryPair);
	LogVarAdr("g_ppDXGIDevice", g_ppDXGIDevice);
	LogVarAdr("g_ppDXGIFactory", g_ppDXGIFactory);
	LogVarAdr("g_pUIGTMgr", g_pUIGTMgr);
});

