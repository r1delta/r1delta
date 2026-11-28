//=============================================================================//
// Purpose: Native VGUI panel methods used by the client.
//=============================================================================//
#include "core/stdafx.h"
#include "vgui_controls/Panel.h"

static void*(*vgui__Panel__FindChildByName)(void* thisptr, const char* pszChildName, bool bRecurseDown);
static void(*vgui__Panel__RequestFocus)(void* thisptr, int nDirection);
static void(*vgui__Panel__SetMouseInputEnabled)(void* thisptr, bool bState);

vgui::Panel* vgui::Panel::FindChildByName(const char* pszChildName, bool bRecurseDown)
{
	return static_cast<vgui::Panel*>(vgui__Panel__FindChildByName(this, pszChildName, bRecurseDown));
}

void vgui::Panel::SetMouseInputEnabled(bool bState)
{
	vgui__Panel__SetMouseInputEnabled(this, bState);
}

void vgui::Panel::RequestFocus(int nDirection)
{
	vgui__Panel__RequestFocus(this, nDirection);
}

ON_DLL_LOAD_CLIENT("client.dll", VLoadingProgressBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x698720, "44 88 44 24 18 48 89 54 24 10 48 89 4C 24 08 53 55 48 83 EC 28").GetPtr(vgui__Panel__FindChildByName);
	Module_CheckedRVA(g_ClientDll, 0x69B8F0, "48 89 5C 24 08 57 48 83 EC 20 48 8B 19 48 8B F9 FF 13 45 33 C0").GetPtr(vgui__Panel__RequestFocus);
	Module_CheckedRVA(g_ClientDll, 0x6A14B0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B 1D ?? ?? ?? ?? 0F B6 F2").GetPtr(vgui__Panel__SetMouseInputEnabled);
	LogFunAdr("vgui::Panel::FindChildByName", vgui__Panel__FindChildByName);
	LogFunAdr("vgui::Panel::RequestFocus", vgui__Panel__RequestFocus);
	LogFunAdr("vgui::Panel::SetMouseInputEnabled", vgui__Panel__SetMouseInputEnabled);
});
