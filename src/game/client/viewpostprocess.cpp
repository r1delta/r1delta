//=============================================================================//
// Purpose: Native postprocessing entry and SDK post-pass integration.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/r2look_postfx.h"
#include "game/client/r2look_dof.h"

DECLARE_HOOK(DoEnginePostProcessing, "client.dll + 0x32EB60 : 48 8B C4 55 56 57 41 54 41 55 41 56 41 57 48 81 EC D0 00 00 00",
	[](auto& hook, const int* const pView) -> bool
{
	R2LookPostFx_PrepareNativePostPass();
	const bool bResult = hook.Original(pView);
	if (bResult)
	{
		R2LookDof_ApplyNativePostPass(pView);
		R2LookPostFx_ApplyNativePostPass(pView);
	}
	return bResult;
}, [] { return !IsDedicated(); });
