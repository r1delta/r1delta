#include "core/stdafx.h"
#include "engine/staticpropmgr.h"

static CMemory g_pStaticPropDrawListNoMatchLod;
static CMemory g_pStaticPropBatchCubemapCompare;

//-----------------------------------------------------------------------------
// Purpose: on converted maps the static prop batch key is (model, skin): a
//          batch draws all its props with the cubemap of its first prop.
//          Converted maps carry more (model, skin, cubemap) groups than the
//          draw list's 1024 batches (mp_colony02 1032, Kings Canyon 1357),
//          and the saturated batch draws the remaining props with the wrong
//          model. Stock maps keep the stock key.
//-----------------------------------------------------------------------------
void StaticProp_ApplyBatchPolicy(const char* pszMap, const bool bConverted)
{
	static bool s_bPatched = false;
	if (bConverted == s_bPatched)
		return;

	if (bConverted)
	{
		// 'cmp r9d, [rsp+30h]' -> 'cmp eax, eax' (ZF set): the cubemap never
		// ends a batch; the 'jz same_batch' after it is kept.
		g_pStaticPropBatchCubemapCompare.Patch({ 0x3B, 0xC0, 0x90, 0x90, 0x90 });
	}
	else
	{
		g_pStaticPropBatchCubemapCompare.Patch({ 0x44, 0x3B, 0x4C, 0x24, 0x30 });
	}
	s_bPatched = bConverted;
	Msg(eDLL_T::ENGINE, "%s map %s: static prop batch key %s\n", bConverted ? "Converted" : "Stock", pszMap,
		bConverted ? "(model, skin)" : "(model, skin, cubemap) restored");
}


ON_DLL_LOAD("engine.dll", VStaticPropVisibleListBindings, [](CModule&)
{
	g_pStaticPropDrawListNoMatchLod = Module_CheckedRVA(g_EngineDll, 0x1BE1FE, "B9 FF 00 00 00 44 89 6C 24 20 45 8B EA");
	g_pStaticPropBatchCubemapCompare = Module_CheckedRVA(g_EngineDll, 0x1BE07A, "44 3B 4C 24 30 0F 84 20 01 00 00");
	LogVarAdr("g_pStaticPropDrawListNoMatchLod", g_pStaticPropDrawListNoMatchLod);
});

ON_DLL_LOAD_RELIESON("engine.dll", VSecRenderStaticPropPatches, (HookBinding_VSecRenderStaticProp_CStaticPropMgr__DistanceTest, VStaticPropVisibleListBindings), [](CModule&)
{
	// Empty switch-distance mask previously selected LOD 255. The later bsr
	// sets flags consumed by cmovnz, so xor ecx,ecx safely selects LOD zero.
	g_pStaticPropDrawListNoMatchLod.Patch({ 0x33, 0xC9, 0x90, 0x90, 0x90 });
});
