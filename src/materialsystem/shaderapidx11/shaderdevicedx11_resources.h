//===========================================================================//
//
// Purpose: Release of D3D11 objects the material system creates and never
//          releases (device resource shutdown and final disconnect), and of
//          the Coherent renderer backend it deletes only when the module unloads.
//
//===========================================================================//
#ifndef SHADERDEVICEDX11_RESOURCES_H
#define SHADERDEVICEDX11_RESOURCES_H

#include "tier0/platform.h"

#include <unknwn.h>
#include "materialsystem/uigtmgr.h"


// 16-byte handle of the material system's vertex buffer pool.
struct ShaderVertexBufferPoolHandle_t
{
	void*    m_pReserved;
	uint32 m_nVertexCount;
	uint16 m_nVertexSize;
	uint16 m_nPoolIndex; // pool slot + 2; 0 when the handle owns nothing
};
static_assert(sizeof(ShaderVertexBufferPoolHandle_t) == 0x10);
static_assert(offsetof(ShaderVertexBufferPoolHandle_t, m_nPoolIndex) == 0xE);

// Vertex buffer pool destroy: releases the pooled buffer, returns its slot
// and clears the handle's pool index.
inline void(*v_DestroyVertexBuffer)(ShaderVertexBufferPoolHandle_t* pHandle);

// Vertex buffer pool handles, created by InitDevice: the primary
// vertex buffer of the device resources and the tonemap histogram quad.
inline ShaderVertexBufferPoolHandle_t* g_pPrimaryVertexBuffer;
inline ShaderVertexBufferPoolHandle_t* g_pTonemapVertexBuffer;

// Tonemap constant buffers (ID3D11Buffer*).
inline IUnknown** g_ppTonemapParameterBuffer;
inline IUnknown** g_ppTonemapScaleBuffer;

// D3D11_QUERY_EVENT queries created by InitDevice (one, then a pair).
inline IUnknown** g_ppFrameQuery;
inline IUnknown** g_ppFrameQueryPair;
constexpr size_t FRAME_QUERY_PAIR_COUNT = 2;

// IDXGIDevice queried from the D3D11 device, and the IDXGIFactory taken from
// its adapter, both at device creation.
inline IUnknown** g_ppDXGIDevice;
inline IUnknown** g_ppDXGIFactory;

// The material system's Coherent UI GT view manager (one static instance).
// UIGTMgr::Init (vtable slot 2, 0xDA7F0, run at the end of
// CShaderDeviceDx11::InitDevice) creates a renderer backend on the material
// system's device: renoir::Dx11Backend, 0x670 bytes, which holds state
// objects, shaders, buffers and a class linkage of that device. Init replaces
// a previous backend; UIGTMgr::Shutdown (slot 3, 0xDAAE0) keeps it, and only
// the static destructor (0xDA590, from the module's DLL_PROCESS_DETACH)
// deletes it.
// The canonical provider declaration owns the validated backend field.


inline UIGTMgr* g_pUIGTMgr;


#endif // SHADERDEVICEDX11_RESOURCES_H
