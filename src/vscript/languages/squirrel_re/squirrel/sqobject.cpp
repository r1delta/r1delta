#include "core/stdafx.h"
#include "sqobject.h"
#include "sqstring.h"

static const SQChar*(*v_IdType2Name)(SQObjectType type);

const SQChar* IdType2Name(const SQObjectType type)
{
	const SQChar* const pszName = v_IdType2Name(type);
	return pszName ? pszName : _SC("<unknown>");
}

SQRefCounted::~SQRefCounted()
{
	if (_weakref) {
		_weakref->_obj._type = OT_NULL;
		_weakref->_obj._unVal.pRefCounted = NULL;
	}
}

ON_DLL_LOAD("launcher.dll", SquirrelObjectBindings, [](CModule&)
{
	Module_CheckedRVA(g_LauncherDll, 0x42EC0, "81 E1 FF FF FF 00 81 F9 00 01 00 00 77 6B 74 61 FF C9 83 F9").GetPtr(v_IdType2Name);
	LogFunAdr("IdType2Name", v_IdType2Name);
});
