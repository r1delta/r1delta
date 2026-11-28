//=============================================================================//
//
// Purpose: Pending shader-resource views hold a reference until the flush.
//
// The material system's shader-resource binders copy view pointers out of
// the texture handle table into a 16-slot pending array without AddRef, and
// the flush binds the array later in the same draw. A texture destroyed in
// between leaves a freed view in the array, and PSSetShaderResources then
// reads freed memory. Each pending view now holds a reference from the binder
// until the flush; a view that is already destroyed is replaced with null.
//
// -----------------------------------------------------------------------------
// See docs/re/security.md, REND-23.
//=============================================================================//
#include "core/stdafx.h"
#include <d3d11.h>
#include "materialsystem/shaderapidx11/gfxglobalsdx11.h"

constexpr int ZOMBIE_VIEW_LOG_BUDGET = 8;

static ID3D11ShaderResourceView* s_pHeldViews[PENDING_SHADER_RESOURCE_SLOTS];
static int s_nZombieViewLogBudget = ZOMBIE_VIEW_LOG_BUDGET;

//-----------------------------------------------------------------------------
// Purpose: access violations raised by calls through a destroyed view
//-----------------------------------------------------------------------------
static int AccessViolationFilter(const DWORD nExceptionCode)
{
	return nExceptionCode == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

//-----------------------------------------------------------------------------
// Purpose: releases a reference; a destroyed object faults and is skipped
//-----------------------------------------------------------------------------
static void ShaderResourceHold_Release(IUnknown* const pObject)
{
	__try
	{
		pObject->Release();
	}
	__except (AccessViolationFilter(GetExceptionCode()))
	{
	}
}

//-----------------------------------------------------------------------------
// Purpose: takes a reference on a view whose resource still exists
// Output : true if the view is now held
//-----------------------------------------------------------------------------
static bool TryHoldView(ID3D11ShaderResourceView* const pView)
{
	ID3D11Resource* pResource = nullptr;
	bool bHeld = false;
	bool bFaulted = false;

	__try
	{
		pView->AddRef();
		bHeld = true;
		pView->GetResource(&pResource);
	}
	__except (AccessViolationFilter(GetExceptionCode()))
	{
		bFaulted = true;
	}

	if (pResource)
		ShaderResourceHold_Release(pResource);

	if (bFaulted || !pResource)
	{
		if (bHeld)
			ShaderResourceHold_Release(pView);

		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: holds the view in a pending slot until the next flush
//-----------------------------------------------------------------------------
void ShaderResourceHold_Pending(const int nSlot)
{
	if (nSlot < 0 || static_cast<size_t>(nSlot) >= PENDING_SHADER_RESOURCE_SLOTS)
		return;

	ID3D11ShaderResourceView* const pView = g_ppPendingShaderResources[nSlot];
	ID3D11ShaderResourceView* const pPrevious = s_pHeldViews[nSlot];

	if (pView == pPrevious)
		return;

	ID3D11ShaderResourceView* pHeld = nullptr;

	if (pView)
	{
		if (TryHoldView(pView))
		{
			pHeld = pView;
		}
		else
		{
			g_ppPendingShaderResources[nSlot] = nullptr;

			if (s_nZombieViewLogBudget > 0)
			{
				--s_nZombieViewLogBudget;
				DevWarning(eDLL_T::MS, "R1Delta: materialsystem_dx11 rejected zombie shader resource slot=%llu view=%p\n",
					static_cast<unsigned long long>(nSlot), static_cast<void*>(pView));
			}
		}
	}

	s_pHeldViews[nSlot] = pHeld;

	if (pPrevious)
		ShaderResourceHold_Release(pPrevious);
}
//-----------------------------------------------------------------------------
// Purpose: drops every held view once the device context has bound them
//-----------------------------------------------------------------------------
static void ShaderResourceHold_ReleaseAll(void)
{
	for (ID3D11ShaderResourceView*& pHeld : s_pHeldViews)
	{
		if (pHeld)
		{
			ShaderResourceHold_Release(pHeld);
			pHeld = nullptr;
		}
	}
}
//-----------------------------------------------------------------------------
// Purpose: pending-slot flushes; the context holds its own references after
//          the bind, and the pending array is cleared
//-----------------------------------------------------------------------------
DECLARE_HOOK(FlushPendingPixelShaderResources, "materialsystem_dx11.dll + 0x613C0 : 40 53 48 83 EC 20 8B 0D 74 2C 16 00 39 0D 72 2C 16 00 0F 47",
	[](auto& hook) -> int64
{
	const int64 nResult = hook.Original();
	ShaderResourceHold_ReleaseAll();

	return nResult;
});

DECLARE_HOOK(FlushPendingComputeShaderResources, "materialsystem_dx11.dll + 0x61460 : 40 53 48 83 EC 20 8B 0D D4 2B 16 00 4C 8D 0D 0D 2B 16 00 39",
	[](auto& hook) -> int64
{
	const int64 nResult = hook.Original();
	ShaderResourceHold_ReleaseAll();

	return nResult;
});

ON_DLL_LOAD("materialsystem_dx11.dll", VShaderResourceHoldBindings, [](CModule&)
{
	g_ppPendingShaderResources = g_MaterialSystemDll.Offset(0x1C3F80).RCast<ID3D11ShaderResourceView**>();
	LogVarAdr("g_ppPendingShaderResources", g_ppPendingShaderResources);
});
