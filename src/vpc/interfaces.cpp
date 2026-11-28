//===========================================================================//
//
// Purpose: Access to the interface factories the game modules export.
//
//===========================================================================//

#include "core/stdafx.h"
#include "vpc/interfaces.h"

//---------------------------------------------------------------------------------
// Purpose: get the interface factory of a game module
// Input  : &module - 
//---------------------------------------------------------------------------------
CreateInterfaceFn Sys_GetFactory(const CModule& module)
{
	return module.GetExportedSymbol("CreateInterface").RCast<CreateInterfaceFn>();
}

//---------------------------------------------------------------------------------
// Purpose: get an interface by name from a game module
// Input  : &module - 
//          *pName  - 
//---------------------------------------------------------------------------------
void* Sys_GetInterface(const CModule& module, const char* const pName)
{
	const CreateInterfaceFn createInterface = Sys_GetFactory(module);
	void* const pInterface = createInterface ? createInterface(pName, nullptr) : nullptr;

	if (!pInterface)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%s does not provide the interface '%s'\n",
			module.GetModuleName().c_str(), pName);
	}

	return pInterface;
}
