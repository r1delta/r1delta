//=============================================================================//
// Purpose: Native client full-frame framebuffer texture lookup.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/rendertexture.h"

static ITexture*(*v_GetFullFrameFrameBufferTexture)(int nIndex);

ITexture* GetFullFrameFrameBufferTexture(int nIndex)
{
	return v_GetFullFrameFrameBufferTexture(nIndex);
}

ON_DLL_LOAD_CLIENT("client.dll", VRenderTextureBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x27A0D0, "40 53 48 81 EC 20 01 00 00 48 63 C1 48 8D 15 1D 5F D8 FF").GetPtr(v_GetFullFrameFrameBufferTexture);
	LogFunAdr("GetFullFrameFrameBufferTexture", v_GetFullFrameFrameBufferTexture);
});
