//=============================================================================//
// Purpose: Native VGUI animation sequence entry.
//=============================================================================//
#include "core/stdafx.h"
#include "vgui_controls/AnimationController.h"

static bool(*vgui__AnimationController__StartAnimationSequence)(vgui::AnimationController* thisptr, vgui::Panel* pWithinParent, const char* pszSequenceName);

bool vgui::AnimationController::StartAnimationSequence(vgui::Panel* pWithinParent, const char* pszSequenceName)
{
	return vgui__AnimationController__StartAnimationSequence(this, pWithinParent, pszSequenceName);
}

ON_DLL_LOAD_CLIENT("client.dll", VGuiAnimationControllerBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x68F400, "48 89 5C 24 18 56 57 41 56 48 83 EC 20 80 B9 5B 02 00 00 00").GetPtr(vgui__AnimationController__StartAnimationSequence);
	LogFunAdr("vgui::AnimationController::StartAnimationSequence", vgui__AnimationController__StartAnimationSequence);
});
