//=============================================================================//
//
// Purpose: Native script manager lifecycle hooks; VM execution stays in TFO
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/scriptmanager.h"
#include "vscript/vscript.h"
#include "vscript/languages/squirrel/vsquirrel/vsquirrel.h"

//---------------------------------------------------------------------------------
// Purpose: records the context VM only after native initialization and built-in
//          RandomFloat/RandomInt registration have completed
//---------------------------------------------------------------------------------
IScriptVM* CScriptManager::CreateVM(CScriptManager* pManager, ScriptLanguage_t language,
	SQCONTEXT context, float flInitialTime)
{
	IScriptVM* const pVM = v_CScriptManager__CreateVM(pManager, language, context, flInitialTime);

	if (pVM)
	{
		Script_OnVMCreated(static_cast<CSquirrelVM*>(pVM));
	}

	return pVM;
}

//---------------------------------------------------------------------------------
// Purpose: forgets the context VM before native shutdown destroys its storage
//---------------------------------------------------------------------------------
void CScriptManager::DestroyVM(CScriptManager* pManager, IScriptVM* pVM)
{
	if (pVM)
	{
		Script_OnVMDestroyed(static_cast<CSquirrelVM*>(pVM));
	}

	v_CScriptManager__DestroyVM(pManager, pVM);
}

DECLARE_HOOK(Squirrel_CScriptManager__CreateVM, "launcher.dll + 0x1C2A0 : 40 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50", &v_CScriptManager__CreateVM,
	static_cast<decltype(v_CScriptManager__CreateVM)>(&CScriptManager::CreateVM));
DECLARE_HOOK(Squirrel_CScriptManager__DestroyVM, "launcher.dll + 0x1C550 : 48 85 D2 0F 84 80 00 00 00 53 48 83 EC 30 48 C7 44 24 20 FE FF FF FF", &v_CScriptManager__DestroyVM,
	static_cast<decltype(v_CScriptManager__DestroyVM)>(&CScriptManager::DestroyVM));
