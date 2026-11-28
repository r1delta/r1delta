//=============================================================================//
// Purpose: Native VGUI label text methods.
//=============================================================================//
#include "core/stdafx.h"
#include "vgui_controls/Label.h"

static void(*vgui__Label__SetTextW)(void* thisptr, const wchar_t* pwszText, bool bClearUnlocalizedSymbol);
static void(*vgui__Label__SetText)(void* thisptr, const char* pszText, const char* const* ppFormatArgs, size_t nFormatArgs);

void vgui::Label::SetText(const wchar_t* pwszText, bool bClearUnlocalizedSymbol)
{
	vgui__Label__SetTextW(this, pwszText, bClearUnlocalizedSymbol);
}

void vgui::Label::SetText(const char* pszText, const char* const* ppFormatArgs, size_t nFormatArgs)
{
	vgui__Label__SetText(this, pszText, ppFormatArgs, nFormatArgs);
}

ON_DLL_LOAD_CLIENT("client.dll", VGuiLabelBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x6BBB40, "48 89 5C 24 10 56 48 83 EC 30 0F B6 81 D9 02 00 00 48 8B DA").GetPtr(vgui__Label__SetTextW);
	Module_CheckedRVA(g_ClientDll, 0x6BBA20, "48 89 5C 24 10 56 48 83 EC 20 48 8B F1 48 8B 89 68 02 00 00").GetPtr(vgui__Label__SetText);
	LogFunAdr("vgui::Label::SetText(wchar_t)", vgui__Label__SetTextW);
	LogFunAdr("vgui::Label::SetText", vgui__Label__SetText);
});
