//=============================================================================//
//
// Purpose: The material system without a GPU (dedicated server). The
//          launcher group puts it in its own "no shader API" mode, which
//          creates no D3D11 device; these methods cover what that mode
//          leaves to a render context that does not exist.
//
// -----------------------------------------------------------------------------
// See docs/re/dedicated_host.md, section 7, items M2 and M3, and
// docs/re/dedicated_impl.md.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/materialsystem_nodx.h"
#include "materialsystem/cmaterialsystem.h"

// Permanent headless provider; native consumers neither own nor delete it.
static CDedicatedRenderContext s_NullRenderContext;

//-----------------------------------------------------------------------------
// Purpose: CMaterialSystem::GetRenderContext (slot 145). The stock method
//          returns null in the no shader API mode, and the engine calls the
//          result without a check in Host_Init, every _Host_RunFrame, map
//          load and shutdown.
//-----------------------------------------------------------------------------
IMatRenderContext* CMaterialSystem::GetRenderContext(CMaterialSystem* /*thisptr*/)
{
	return &s_NullRenderContext;
}

//-----------------------------------------------------------------------------
// Purpose: UncacheAllMaterials (slot 110) flushes the main thread's render
//          context and uncaches every material when search paths change
//          (engine.dll+0x178AD0). A dedicated host has no hardware context.
//-----------------------------------------------------------------------------
void CMaterialSystem::UncacheAllMaterials(CMaterialSystem* /*thisptr*/)
{
}

// Original entrypoints are resolved exclusively by their direct hook bindings.
static void(*s_pfnRefreshMaterials)(CMaterialSystem*);
static IMatRenderContext*(*s_pfnGetNullRenderContext)(CMaterialSystem*);

DECLARE_HOOK(VMaterialSystemNoDx_RefreshMaterials, "materialsystem_dx11.dll + 0x9D350 : 48 89 5C 24 08",
	&s_pfnRefreshMaterials, static_cast<void (*)(CMaterialSystem*)>(&CMaterialSystem::UncacheAllMaterials),
	[] { return IsDedicated(); });
DECLARE_HOOK(VMaterialSystemNoDx_GetRenderContext, "materialsystem_dx11.dll + 0x98D70 : 48 83 EC 28 83 3D 49 14 11 00 02",
	&s_pfnGetNullRenderContext, static_cast<IMatRenderContext* (*)(CMaterialSystem*)>(&CMaterialSystem::GetRenderContext),
	[] { return IsDedicated(); });
