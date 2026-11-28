/*
	see copyright notice in squirrel.h
*/
#include "core/stdafx.h"
#include "sqclass.h"
#include "security/message_policy.h"
#include "security/guard.h"
static constexpr const char* SEC_SQCLASS_NEWSLOT = "sqclass_newslot";

// The upper eight member-index bits encode the member kind.
bool SQClass::NewSlot(void* pSharedState, void* pKey, void* pValue, bool bStatic)
{
	const uint32 nDefaultValues = _defaultvalues.size();
	const uint32 nMethods = _methods.size();

	if (!SecSq_ClassHasRoom(nDefaultValues, nMethods) && !Sec_GuardDisabled(SEC_SQCLASS_NEWSLOT))
	{
		Sec_Refused(SEC_SQCLASS_NEWSLOT, "class with %u fields and %u methods is full", nDefaultValues, nMethods);
		return false;
	}

	return SQClass__NewSlot(this, pSharedState, pKey, pValue, bStatic);
}

//---------------------------------------------------------------------------------
// Purpose: releases the class and the member values of an instance
//
// The game's function reads the member count through the instance's class
// before it tests the class pointer, so an instance that already dropped its
// class (finalized by the garbage collector and then again when its last
// reference goes away) makes it read through a null pointer. Such an instance
// has nothing left to release.
//---------------------------------------------------------------------------------
void SQInstance::Finalize(SQInstance* pInstance)
{
	if (!pInstance->_class)
	{
		DevWarning(eDLL_T::COMMON, "Script instance %p was finalized twice\n", static_cast<void*>(pInstance));
		return;
	}

	v_SQInstance__Finalize(pInstance);
}

DECLARE_HOOK(SquirrelClass_SQInstance__Finalize, "launcher.dll + 0x5BAF0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B 41 38 48 8B D9 8B 78 48", &v_SQInstance__Finalize, &SQInstance::Finalize);

DECLARE_HOOK(VSecSqClass_SQClass__NewSlot, "launcher.dll + 0x5B250 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 70", &SQClass__NewSlot, &SQClass::NewSlot);
