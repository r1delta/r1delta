//=============================================================================//
//
// Purpose: Coherent UI GT view manager of the material system.
//
//=============================================================================//
#include "core/stdafx.h"
#include "materialsystem/uigtmgr.h"

//-----------------------------------------------------------------------------
// Purpose: the game shows VGUI menus and no Coherent pages, and the Coherent
//          render leaves device state behind that breaks VGUI's text and image
//          draws after it. The per-frame view update does nothing.
//-----------------------------------------------------------------------------
void UIGTMgr::Update(UIGTMgr* /*thisptr*/, void* /*pUnknown*/)
{
}

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VUIGTMgr_UIGTMgr__Update_Hook, "materialsystem_dx11.dll + 0xDCA40 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF", &UIGTMgr__Update,
	static_cast<decltype(UIGTMgr__Update)>(&UIGTMgr::Update));
