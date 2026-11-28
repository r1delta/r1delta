//=============================================================================//
//
// Purpose: Squirrel API interface to engine
//
// The launcher module only keeps the API functions its own code calls out of
// line, and several of those were compiled for one fixed stack index. The
// functions here are either thin calls into the module or work on the VM's
// objects directly, the way the module's inlined copies do.
//
//=============================================================================//

#include "core/stdafx.h"
#include "squirrel.h"
#include "sqvm.h"
#include "sqarray.h"
#include "sqstring.h"
#include "sqtable.h"
#include "sqclass.h"
#include "squserdata.h"

// Stack indices the specialised API functions of this build were compiled for.
constexpr SQInteger SQ_SET_COMPILED_INDEX = -3;
constexpr SQInteger SQ_DELETESLOT_COMPILED_INDEX = -2;
constexpr SQInteger SQ_CREATEINSTANCE_COMPILED_INDEX = -1;

//---------------------------------------------------------------------------------
SQInteger sq_gettop(HSQUIRRELVM v)
{
	return (v->_top - v->_stackbase);
}

//---------------------------------------------------------------------------------
void sq_settop(HSQUIRRELVM v, SQInteger newtop)
{
	v_sq_settop(v, newtop);
}

//---------------------------------------------------------------------------------
void sq_pop(HSQUIRRELVM v, SQInteger nelemstopop)
{
	Assert(sq_gettop(v) >= nelemstopop);
	v->Pop(nelemstopop);
}

//---------------------------------------------------------------------------------
void sq_poptop(HSQUIRRELVM v)
{
	Assert(sq_gettop(v) >= 1);
	v->Pop(1);
}

//---------------------------------------------------------------------------------
void sq_push(HSQUIRRELVM v, SQInteger idx)
{
	v_sq_push(v, idx);
}

//---------------------------------------------------------------------------------
void sq_remove(HSQUIRRELVM v, SQInteger idx)
{
	const SQInteger n = (idx >= 0) ? idx + v->_stackbase - 1 : v->_top + idx;
	const SQInteger last = v->_top - 1;

	for (SQInteger i = n; i < last; i++)
	{
		v->GetAt(i) = v->GetAt(i + 1);
	}

	v->GetAt(last).Null();
	v->_top--;
}

//---------------------------------------------------------------------------------
SQUserPointer sq_newuserdata(HSQUIRRELVM v, SQUnsignedInteger size)
{
	return v_sq_newuserdata(v, size);
}

//---------------------------------------------------------------------------------
void sq_newtable(HSQUIRRELVM v)
{
	v_sq_newtable(v);
}

//---------------------------------------------------------------------------------
void sq_newarray(HSQUIRRELVM v, SQInteger size)
{
	v_sq_newarray(v, size);
}

//---------------------------------------------------------------------------------
void sq_newclosure(HSQUIRRELVM v, SQFUNCTION func, SQUnsignedInteger nfreevars)
{
	v_sq_newclosure(v, func, nfreevars);
}

//---------------------------------------------------------------------------------
SQRESULT sq_setparamscheck(HSQUIRRELVM v, SQInteger nparamscheck, const SQChar* typemask)
{
	return v_sq_setparamscheck(v, nparamscheck, typemask);
}

//---------------------------------------------------------------------------------
// The module's copy always names the closure on top of the stack, so the
// closure is brought there first when another index is given.
//---------------------------------------------------------------------------------
SQRESULT sq_setnativeclosurename(HSQUIRRELVM v, SQInteger idx, const SQChar* name)
{
	if (idx == -1 || idx == sq_gettop(v))
	{
		return v_sq_setnativeclosurename(v, idx, name);
	}

	v_sq_push(v, idx);
	const SQRESULT result = v_sq_setnativeclosurename(v, -1, name);
	v->Pop(1);

	return result;
}

//---------------------------------------------------------------------------------
SQRESULT sq_createinstance(HSQUIRRELVM v, SQInteger idx)
{
	if (idx != SQ_CREATEINSTANCE_COMPILED_INDEX && idx != sq_gettop(v))
	{
		return v_sq_throwerror(v, _SC("sq_createinstance: this build only creates an instance of the class on top of the stack (index -1)"));
	}

	return v_sq_createinstance(v);
}

//---------------------------------------------------------------------------------
void sq_pushstring(HSQUIRRELVM v, const SQChar* s, SQInteger len)
{
	v_sq_pushstring(v, s, len);
}

//---------------------------------------------------------------------------------
void sq_pushfloat(HSQUIRRELVM v, SQFloat f)
{
	v_sq_pushfloat(v, f);
}

//---------------------------------------------------------------------------------
void sq_pushinteger(HSQUIRRELVM v, SQInteger n)
{
	v_sq_pushinteger(v, n);
}

//---------------------------------------------------------------------------------
void sq_pushbool(HSQUIRRELVM v, SQBool b)
{
	v_sq_pushbool(v, b);
}

//---------------------------------------------------------------------------------
void sq_pushuserpointer(HSQUIRRELVM v, SQUserPointer p)
{
	SQObjectPtr o;
	o._type = OT_USERPOINTER;
	o._unVal.pUserPointer = p;

	v->Push(o);
}

//---------------------------------------------------------------------------------
void sq_pushnull(HSQUIRRELVM v)
{
	v_sq_pushnull(v);
}

//---------------------------------------------------------------------------------
// Pushes an instance of the script class 'Vector' that owns a copy of 'w'.
//---------------------------------------------------------------------------------
void sq_pushvector(HSQUIRRELVM v, const SQVector3D* w)
{
	v_sq_pushvector(v, w, true);
}

//---------------------------------------------------------------------------------
SQObjectType sq_gettype(HSQUIRRELVM v, SQInteger idx)
{
	return sq_type(stack_get(v, idx));
}

//---------------------------------------------------------------------------------
SQInteger sq_getsize(HSQUIRRELVM v, SQInteger idx)
{
	const SQObjectPtr& o = stack_get(v, idx);

	switch (sq_type(o))
	{
	case OT_STRING:   return _string(o)->_len;
	case OT_TABLE:    return _table(o)->CountUsed();
	case OT_ARRAY:    return _array(o)->Size();
	case OT_USERDATA: return _userdata(o)->_size;
	default:
		v->Raise_Error(_SC("unexpected type %s"), IdType2Name(sq_type(o)));
		return SQ_ERROR;
	}
}

//---------------------------------------------------------------------------------
void sq_tostring(HSQUIRRELVM v, SQInteger idx)
{
	v_sq_tostring(v, idx);
}

//---------------------------------------------------------------------------------
SQRESULT sq_getstring(HSQUIRRELVM v, SQInteger idx, const SQChar** c)
{
	return v_sq_getstring(v, idx, c);
}

//---------------------------------------------------------------------------------
SQRESULT sq_getinteger(HSQUIRRELVM v, SQInteger idx, SQInteger* i)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (sq_isnumeric(o)) {
		*i = tointeger(o);
		return SQ_OK;
	}
	return SQ_ERROR;
}

//---------------------------------------------------------------------------------
SQRESULT sq_getfloat(HSQUIRRELVM v, SQInteger idx, SQFloat* f)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (sq_isnumeric(o)) {
		*f = tofloat(o);
		return SQ_OK;
	}
	return SQ_ERROR;
}

//---------------------------------------------------------------------------------
SQRESULT sq_getbool(HSQUIRRELVM v, SQInteger idx, SQBool* b)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (sq_isbool(o)) {
		*b = _bool(o);
		return SQ_OK;
	}
	return SQ_ERROR;
}

//---------------------------------------------------------------------------------
// Gives the vector of a 'Vector' instance; the memory belongs to the instance.
//---------------------------------------------------------------------------------
SQRESULT sq_getvector(HSQUIRRELVM v, SQInteger idx, const SQVector3D** w)
{
	const SQVector3D* const vec = v_sq_getvector(v, idx);

	if (!vec)
	{
		return SQ_ERROR;
	}

	*w = vec;
	return SQ_OK;
}

//---------------------------------------------------------------------------------
SQRESULT sq_getuserpointer(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (!sq_isuserpointer(o)) {
		v->Raise_Error(_SC("wrong argument type, expected '%s' got '%.50s'"), IdType2Name(OT_USERPOINTER), IdType2Name(sq_type(o)));
		return SQ_ERROR;
	}
	*p = _userpointer(o);
	return SQ_OK;
}

//---------------------------------------------------------------------------------
SQRESULT sq_getuserdata(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p, SQUserPointer* typetag)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (!sq_isuserdata(o)) {
		v->Raise_Error(_SC("wrong argument type, expected '%s' got '%.50s'"), IdType2Name(OT_USERDATA), IdType2Name(sq_type(o)));
		return SQ_ERROR;
	}
	*p = _userdataval(o);
	if (typetag) *typetag = _userdata(o)->_typetag;
	return SQ_OK;
}

//---------------------------------------------------------------------------------
SQRESULT sq_getinstanceup(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p, SQUserPointer typetag)
{
	const SQObjectPtr& o = stack_get(v, idx);
	if (!sq_isinstance(o)) return sq_throwerror(v, _SC("the object is not a class instance"));
	*p = _instance(o)->_userpointer;
	if (typetag != 0) {
		const SQClass* cl = _instance(o)->_class;
		do {
			if (cl->_typetag == typetag)
				return SQ_OK;
			cl = cl->_base;
		} while (cl != NULL);
		return sq_throwerror(v, _SC("invalid type tag"));
	}
	return SQ_OK;
}

//---------------------------------------------------------------------------------
void sq_pushroottable(HSQUIRRELVM v)
{
	v_sq_pushroottable(v);
}

//---------------------------------------------------------------------------------
void sq_pushconsttable(HSQUIRRELVM v)
{
	v->Push(_ss(v)->_consts);
}

//---------------------------------------------------------------------------------
// Note: the module's copy returns SQ_OK even when the VM refused to create the
// slot; only the argument checks produce SQ_ERROR.
//---------------------------------------------------------------------------------
SQRESULT sq_newslot(HSQUIRRELVM v, SQInteger idx, SQBool bstatic)
{
	return v_sq_newslot(v, idx, bstatic);
}

//---------------------------------------------------------------------------------
SQRESULT sq_deleteslot(HSQUIRRELVM v, SQInteger idx, SQBool pushval)
{
	if (pushval || (idx != SQ_DELETESLOT_COMPILED_INDEX && idx != sq_gettop(v) - 1))
	{
		return v_sq_throwerror(v, _SC("sq_deleteslot: this build only deletes from the table below the key (index -2) without pushing the value"));
	}

	return v_sq_deleteslot(v);
}

//---------------------------------------------------------------------------------
SQRESULT sq_set(HSQUIRRELVM v, SQInteger idx)
{
	if (idx != SQ_SET_COMPILED_INDEX && idx != sq_gettop(v) - 2)
	{
		return v_sq_throwerror(v, _SC("sq_set: this build only sets on the container below the key and value (index -3)"));
	}

	return v_sq_set(v);
}

//---------------------------------------------------------------------------------
SQRESULT sq_get(HSQUIRRELVM v, SQInteger idx)
{
	return v_sq_get(v, idx);
}

//---------------------------------------------------------------------------------
// Same as sq_get, but a missing key is not recorded as the VM's last error.
//---------------------------------------------------------------------------------
SQRESULT sq_get_noerr(HSQUIRRELVM v, SQInteger idx)
{
	return v_sq_get_noerr(v, idx);
}

//---------------------------------------------------------------------------------
// Raw lookup (no delegates or metamethods); a missing key pops the key and
// returns SQ_ERROR without recording an error.
//---------------------------------------------------------------------------------
SQRESULT sq_rawget_noerr(HSQUIRRELVM v, SQInteger idx)
{
	return v_sq_rawget_noerr(v, idx);
}

//---------------------------------------------------------------------------------
SQRESULT sq_arrayappend(HSQUIRRELVM v, SQInteger idx)
{
	return v_sq_arrayappend(v, idx);
}

//---------------------------------------------------------------------------------
// The iterator is the value on top of the stack and has to start as null. On
// SQ_OK the key and then the value were pushed above it.
//---------------------------------------------------------------------------------
SQRESULT sq_next(HSQUIRRELVM v, SQInteger idx)
{
	return v_sq_next(v, idx);
}

//---------------------------------------------------------------------------------
SQRESULT sq_call(HSQUIRRELVM v, SQInteger params, SQBool retval, SQBool raiseerror)
{
	return v_sq_call(v, params, retval, raiseerror);
}

//---------------------------------------------------------------------------------
SQRESULT sq_throwerror(HSQUIRRELVM v, const SQChar* err)
{
	return v_sq_throwerror(v, err);
}

//---------------------------------------------------------------------------------
SQRESULT sq_getstackobj(HSQUIRRELVM v, SQInteger idx, HSQOBJECT* po)
{
	*po = stack_get(v, idx);
	return SQ_OK;
}

//---------------------------------------------------------------------------------
void sq_pushobject(HSQUIRRELVM v, HSQOBJECT obj)
{
	v_sq_pushobject(v, &obj);
}

//---------------------------------------------------------------------------------
void sq_addref(HSQUIRRELVM v, HSQOBJECT* po)
{
	v_sq_addref(v, po);
}

//---------------------------------------------------------------------------------
SQBool sq_release(HSQUIRRELVM v, HSQOBJECT* po)
{
	if (!ISREFCOUNTED(sq_type(*po))) return SQTrue;
	return _ss(v)->_refs_table.Release(*po);
}

//---------------------------------------------------------------------------------
void sq_resetobject(HSQOBJECT* po)
{
	po->_unVal.raw = 0;
	po->_type = OT_NULL;
}

//---------------------------------------------------------------------------------
SQRESULT sq_compilebuffer(HSQUIRRELVM v, const SQChar* s, SQInteger size, const SQChar* sourcename, SQBool raiseerror)
{
	SQBufState buf;
	buf.buf = s;
	buf.ptr = 0;
	buf.size = size;

	return v_sq_compile(v, nullptr, &buf, sourcename, raiseerror);
}

ON_DLL_LOAD_RELIESON("launcher.dll", SquirrelAPIBindings, (SquirrelStateBindings, SquirrelObjectBindings), [](CModule&)
{
	Module_CheckedRVA(g_LauncherDll, 0x2BBE0, "48 8B C4 41 56 48 81 EC 40 03 00 00 48 C7 44 24 50 FE FF FF").GetPtr(v_sq_compile);
	Module_CheckedRVA(g_LauncherDll, 0x2BD90, "48 83 EC 38 F7 02 00 00 00 08 74 25 48 8B 89 E8 00 00 00 4C").GetPtr(v_sq_addref);
	Module_CheckedRVA(g_LauncherDll, 0x2BDD0, "8B 51 50 44 8B C2 49 C1 E0 04 4C 03 41 30 8D 42 01 89 41 50").GetPtr(v_sq_pushnull);
	Module_CheckedRVA(g_LauncherDll, 0x2BE30, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_pushstring);
	Module_CheckedRVA(g_LauncherDll, 0x2BF30, "48 83 EC 48 48 C7 44 24 20 FE FF FF FF 48 C7 44 24 30 00 00").GetPtr(v_sq_pushinteger);
	Module_CheckedRVA(g_LauncherDll, 0x2BF90, "48 83 EC 48 48 C7 44 24 20 FE FF FF FF 33 C0 48 89 44 24 30").GetPtr(v_sq_pushbool);
	Module_CheckedRVA(g_LauncherDll, 0x2C000, "48 83 EC 48 48 C7 44 24 20 FE FF FF FF 48 C7 44 24 30 00 00").GetPtr(v_sq_pushfloat);
	Module_CheckedRVA(g_LauncherDll, 0x2C070, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_newuserdata);
	Module_CheckedRVA(g_LauncherDll, 0x2C100, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_newtable);
	Module_CheckedRVA(g_LauncherDll, 0x2C200, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_newarray);
	Module_CheckedRVA(g_LauncherDll, 0x2C400, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_arrayappend);
	Module_CheckedRVA(g_LauncherDll, 0x2C7E0, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_newclosure);
	Module_CheckedRVA(g_LauncherDll, 0x2C900, "40 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50").GetPtr(v_sq_setnativeclosurename);
	Module_CheckedRVA(g_LauncherDll, 0x2C9C0, "40 56 41 56 48 83 EC 38 44 8B 49 50 44 8B F2 48 8B 41 30 41").GetPtr(v_sq_setparamscheck);
	Module_CheckedRVA(g_LauncherDll, 0x2CE00, "8B 51 50 4C 8B C1 44 8B CA 49 C1 E1 04 4C 03 49 30 8D 42 01").GetPtr(v_sq_pushroottable);
	Module_CheckedRVA(g_LauncherDll, 0x2D010, "4C 8B 51 30 4C 8B C9 85 D2 78 0A 44 8D 42 FF 44 03 41 54 EB").GetPtr(v_sq_push);
	Module_CheckedRVA(g_LauncherDll, 0x2D0B0, "40 53 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 8B D9 85 D2").GetPtr(v_sq_tostring);
	Module_CheckedRVA(g_LauncherDll, 0x2D170, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_getstring);
	Module_CheckedRVA(g_LauncherDll, 0x2D270, "40 57 48 83 EC 20 8B 41 50 48 8B F9 2B 41 54 3B C2 7E 0E 2B").GetPtr(v_sq_settop);
	Module_CheckedRVA(g_LauncherDll, 0x2D370, "40 53 48 83 EC 60 48 8B D9 45 8B D8 8B 49 50 8B C1 44 8B 53").GetPtr(v_sq_newslot);
	Module_CheckedRVA(g_LauncherDll, 0x2D4F0, "40 57 48 83 EC 60 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 70").GetPtr(v_sq_deleteslot);
	Module_CheckedRVA(g_LauncherDll, 0x2D780, "48 89 5C 24 08 57 48 83 EC 30 8B 51 50 48 8B D9 4C 8B 51 30").GetPtr(v_sq_set);
	Module_CheckedRVA(g_LauncherDll, 0x2DCC0, "48 8B C4 57 48 83 EC 70 48 C7 40 B8 FE FF FF FF 48 89 58 08").GetPtr(v_sq_get);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_LauncherDll, 0x2DEC0, "48 8B C4 57 48 83 EC 70 48 C7 40 B8 FE FF FF FF 48 89 58 08").GetPtr(v_sq_get_noerr);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_LauncherDll, 0x2E280, "40 53 48 83 EC 30 4C 8B 41 30 48 8B D9 85 D2 78 0A 44 8D 52").GetPtr(v_sq_rawget_noerr);
	Module_CheckedRVA(g_LauncherDll, 0x2E690, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_pushobject);
	Module_CheckedRVA(g_LauncherDll, 0x2E720, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_throwerror);
	Module_CheckedRVA(g_LauncherDll, 0x2E7B0, "4C 8B DC 57 41 56 41 57 48 83 EC 50 49 C7 43 C8 FE FF FF FF").GetPtr(v_sq_call);
	Module_CheckedRVA(g_LauncherDll, 0x2F150, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40").GetPtr(v_sq_createinstance);
	Module_CheckedRVA(g_LauncherDll, 0x2F440, "40 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 D9 48 81 EC").GetPtr(v_sq_next);
	Module_CheckedRVA(g_LauncherDll, 0x1F8F0, "48 83 EC 28 4C 8B C1 85 D2 78 07 8B 41 54 FF C8 EB 03 8B 41").GetPtr(v_sq_getvector);
	Module_CheckedRVA(g_LauncherDll, 0x29160, "41 56 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50").GetPtr(v_sq_pushvector);

	LogFunAdr("sq_compile", v_sq_compile);
	LogFunAdr("sq_addref", v_sq_addref);
	LogFunAdr("sq_pushnull", v_sq_pushnull);
	LogFunAdr("sq_pushstring", v_sq_pushstring);
	LogFunAdr("sq_pushinteger", v_sq_pushinteger);
	LogFunAdr("sq_pushbool", v_sq_pushbool);
	LogFunAdr("sq_pushfloat", v_sq_pushfloat);
	LogFunAdr("sq_newuserdata", v_sq_newuserdata);
	LogFunAdr("sq_newtable", v_sq_newtable);
	LogFunAdr("sq_newarray", v_sq_newarray);
	LogFunAdr("sq_arrayappend", v_sq_arrayappend);
	LogFunAdr("sq_newclosure", v_sq_newclosure);
	LogFunAdr("sq_setnativeclosurename", v_sq_setnativeclosurename);
	LogFunAdr("sq_setparamscheck", v_sq_setparamscheck);
	LogFunAdr("sq_pushroottable", v_sq_pushroottable);
	LogFunAdr("sq_push", v_sq_push);
	LogFunAdr("sq_tostring", v_sq_tostring);
	LogFunAdr("sq_getstring", v_sq_getstring);
	LogFunAdr("sq_settop", v_sq_settop);
	LogFunAdr("sq_newslot", v_sq_newslot);
	LogFunAdr("sq_deleteslot", v_sq_deleteslot);
	LogFunAdr("sq_set", v_sq_set);
	LogFunAdr("sq_get", v_sq_get);
	LogFunAdr("sq_get_noerr", v_sq_get_noerr);
	LogFunAdr("sq_rawget_noerr", v_sq_rawget_noerr);
	LogFunAdr("sq_pushobject", v_sq_pushobject);
	LogFunAdr("sq_throwerror", v_sq_throwerror);
	LogFunAdr("sq_call", v_sq_call);
	LogFunAdr("sq_createinstance", v_sq_createinstance);
	LogFunAdr("sq_next", v_sq_next);
	LogFunAdr("sq_getvector", v_sq_getvector);
	LogFunAdr("sq_pushvector", v_sq_pushvector);

});

