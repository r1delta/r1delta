/*
Copyright (c) 2003-2009 Alberto Demichelis

This software is provided 'as-is', without any
express or implied warranty. In no event will the
authors be held liable for any damages arising from
the use of this software.

Permission is granted to anyone to use this software
for any purpose, including commercial applications,
and to alter it and redistribute it freely, subject
to the following restrictions:

		1. The origin of this software must not be
		misrepresented; you must not claim that
		you wrote the original software. If you
		use this software in a product, an
		acknowledgment in the product
		documentation would be appreciated but is
		not required.

		2. Altered source versions must be plainly
		marked as such, and must not be
		misrepresented as being the original
		software.

		3. This notice may not be removed or
		altered from any source distribution.

*/
#ifndef _SQUIRREL_H_
#define _SQUIRREL_H_

#include "tier0/platform.h"

// TFO uses Squirrel 2.2.3 object tags and native-owned Vector instances.
#define SQ_OK (0)
#define SQ_ERROR (-1)
#define SQ_FAILED(res) (res<0)
#define SQ_SUCCEEDED(res) (res>=0)

#define SQ_SUSPEND_FLAG -666
#define SQ_TAILCALL_FLAG -777
#define DONT_FALL_BACK 666
//#define EXISTS_FALL_BACK -1

#define GET_FLAG_RAW                0x00000001
#define GET_FLAG_DO_NOT_RAISE_ERROR 0x00000002

#define _SC(a) a

#define SQTrue  (1)
#define SQFalse (0)

typedef int32 SQInteger;
typedef uint32 SQUnsignedInteger;
typedef int16 SQShort;
typedef uint16 SQUnsignedShort;

typedef uint64 SQHash; /*should be the same size of a pointer*/

typedef float SQFloat;

typedef void* SQFunctor;
typedef void* SQUserPointer;
typedef void* SQEntity;

typedef SQUnsignedInteger SQBool;
typedef SQInteger SQRESULT;

typedef int ScriptDataType_t;

typedef struct SQVM* HSQUIRRELVM;

struct SQBufState;

typedef char SQChar;
struct SQString;
struct SQWeakRef;

#define SQOBJECT_REF_COUNTED 0x08000000
#define SQOBJECT_NUMERIC		0x04000000
#define SQOBJECT_DELEGABLE		0x02000000
#define SQOBJECT_CANBEFALSE		0x01000000

#define SQ_MATCHTYPEMASKSTRING (-99999)

#define _RT_MASK 0x00FFFFFF
#define _RAW_TYPE(type) (type&_RT_MASK)

#define _RT_NULL			0x00000001
#define _RT_INTEGER			0x00000002
#define _RT_FLOAT			0x00000004
#define _RT_BOOL			0x00000008
#define _RT_STRING			0x00000010
#define _RT_TABLE			0x00000020
#define _RT_ARRAY			0x00000040
#define _RT_USERDATA		0x00000080
#define _RT_CLOSURE			0x00000100
#define _RT_NATIVECLOSURE	0x00000200
#define _RT_GENERATOR		0x00000400
#define _RT_USERPOINTER		0x00000800
#define _RT_THREAD			0x00001000
#define _RT_FUNCPROTO		0x00002000
#define _RT_CLASS			0x00004000
#define _RT_INSTANCE		0x00008000
#define _RT_WEAKREF			0x00010000

typedef enum tagSQObjectType
{
	OT_NULL =			(_RT_NULL|SQOBJECT_CANBEFALSE),
	OT_INTEGER =		(_RT_INTEGER|SQOBJECT_NUMERIC|SQOBJECT_CANBEFALSE),
	OT_FLOAT =			(_RT_FLOAT|SQOBJECT_NUMERIC|SQOBJECT_CANBEFALSE),
	OT_BOOL =			(_RT_BOOL|SQOBJECT_CANBEFALSE),
	OT_STRING =			(_RT_STRING|SQOBJECT_REF_COUNTED),
	OT_TABLE =			(_RT_TABLE|SQOBJECT_REF_COUNTED|SQOBJECT_DELEGABLE),
	OT_ARRAY =			(_RT_ARRAY|SQOBJECT_REF_COUNTED),
	OT_USERDATA =		(_RT_USERDATA|SQOBJECT_REF_COUNTED|SQOBJECT_DELEGABLE),
	OT_CLOSURE =		(_RT_CLOSURE|SQOBJECT_REF_COUNTED),
	OT_NATIVECLOSURE =	(_RT_NATIVECLOSURE|SQOBJECT_REF_COUNTED),
	OT_GENERATOR =		(_RT_GENERATOR|SQOBJECT_REF_COUNTED),
	OT_USERPOINTER =	_RT_USERPOINTER,
	OT_THREAD =			(_RT_THREAD|SQOBJECT_REF_COUNTED) ,
	OT_FUNCPROTO =		(_RT_FUNCPROTO|SQOBJECT_REF_COUNTED), //internal usage only
	OT_CLASS =			(_RT_CLASS|SQOBJECT_REF_COUNTED),
	OT_WEAKREF =		(_RT_WEAKREF|SQOBJECT_REF_COUNTED),
	OT_INSTANCE =		(_RT_INSTANCE|SQOBJECT_REF_COUNTED|SQOBJECT_DELEGABLE),
} SQObjectType;

// does the type keep track of references?
#define ISREFCOUNTED(t) (t & SQOBJECT_REF_COUNTED)

typedef struct tagSQVector3D
{
	tagSQVector3D() = default;
	tagSQVector3D(const SQFloat ix, const SQFloat iy, const SQFloat iz)
	{
		Init(ix, iy, iz);
	}

	inline void Init(const SQFloat ix, const SQFloat iy, const SQFloat iz)
	{
		x = ix;
		y = iy;
		z = iz;
	}

	inline SQFloat Dot() const
	{
		return (x * x) + (y * y) + (z * z);
	}

	SQFloat x;
	SQFloat y;
	SQFloat z;
} SQVector3D;

typedef union tagSQObjectValue
{
	struct SQTable* pTable;
	struct SQArray* pArray;
	struct SQClosure* pClosure;
	struct SQGenerator* pGenerator;
	struct SQNativeClosure* pNativeClosure;
	struct SQString* pString;
	struct SQUserData* pUserData;
	SQInteger nInteger;
	SQFloat fFloat;
	SQUserPointer pUserPointer;
	struct SQFunctionProto* pFunctionProto;
	struct SQRefCounted* pRefCounted;
	struct SQDelegable* pDelegable;
	struct SQVM* pThread;
	struct SQClass* pClass;
	struct SQInstance* pInstance;
	struct SQWeakRef* pWeakRef;
	uint64 raw;
} SQObjectValue;

typedef struct tagSQObject
{
	SQObjectType _type;

	SQObjectValue _unVal;
} SQObject;
static_assert(sizeof(SQObject) == 0x10);
static_assert(offsetof(SQObject, _unVal) == 0x8);

typedef SQObject HSQOBJECT;

typedef struct tagSQStackInfos
{
	const SQChar* funcname;
	const SQChar* source;
	SQInteger line;
} SQStackInfos;

// State of the reader the compiler is fixed to: a text buffer and a cursor.
struct SQBufState
{
	const SQChar* buf;
	SQInteger ptr;
	SQInteger size;
};
static_assert(sizeof(SQBufState) == 0x10);

typedef SQInteger(*SQFUNCTION)(HSQUIRRELVM);
typedef SQInteger(*SQRELEASEHOOK)(SQUserPointer, SQInteger size);
typedef void(*SQCOMPILERERROR)(HSQUIRRELVM, const SQChar* /*desc*/, const SQChar* /*source*/, SQInteger /*line*/, SQInteger /*column*/);
typedef void(*SQPRINTFUNCTION)(HSQUIRRELVM, const SQChar*, ...);

///////////////////////////////////////////////////////////////////////////////
/*stack operations*/
SQInteger sq_gettop(HSQUIRRELVM v);
void sq_settop(HSQUIRRELVM v, SQInteger newtop);
void sq_pop(HSQUIRRELVM v, SQInteger nelemstopop);
void sq_poptop(HSQUIRRELVM v);
void sq_push(HSQUIRRELVM v, SQInteger idx);
void sq_remove(HSQUIRRELVM v, SQInteger idx);

/*object creation handling*/
SQUserPointer sq_newuserdata(HSQUIRRELVM v, SQUnsignedInteger size);
void sq_newtable(HSQUIRRELVM v);
void sq_newarray(HSQUIRRELVM v, SQInteger size);
void sq_newclosure(HSQUIRRELVM v, SQFUNCTION func, SQUnsignedInteger nfreevars);
SQRESULT sq_setparamscheck(HSQUIRRELVM v, SQInteger nparamscheck, const SQChar* typemask);
SQRESULT sq_setnativeclosurename(HSQUIRRELVM v, SQInteger idx, const SQChar* name);
SQRESULT sq_createinstance(HSQUIRRELVM v, SQInteger idx);
void sq_pushstring(HSQUIRRELVM v, const SQChar* string, SQInteger len);
void sq_pushfloat(HSQUIRRELVM v, SQFloat f);
void sq_pushinteger(HSQUIRRELVM v, SQInteger n);
void sq_pushbool(HSQUIRRELVM v, SQBool b);
void sq_pushuserpointer(HSQUIRRELVM v, SQUserPointer p);
void sq_pushnull(HSQUIRRELVM v);
void sq_pushvector(HSQUIRRELVM v, const SQVector3D* w);
SQObjectType sq_gettype(HSQUIRRELVM v, SQInteger idx);
SQInteger sq_getsize(HSQUIRRELVM v, SQInteger idx);
void sq_tostring(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_getstring(HSQUIRRELVM v, SQInteger idx, const SQChar** c);
SQRESULT sq_getinteger(HSQUIRRELVM v, SQInteger idx, SQInteger* i);
SQRESULT sq_getfloat(HSQUIRRELVM v, SQInteger idx, SQFloat* f);
SQRESULT sq_getbool(HSQUIRRELVM v, SQInteger idx, SQBool* b);
SQRESULT sq_getvector(HSQUIRRELVM v, SQInteger idx, const SQVector3D** w);
SQRESULT sq_getuserpointer(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p);
SQRESULT sq_getuserdata(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p, SQUserPointer* typetag);
SQRESULT sq_getinstanceup(HSQUIRRELVM v, SQInteger idx, SQUserPointer* p, SQUserPointer typetag);

/*object manipulation*/
void sq_pushroottable(HSQUIRRELVM v);
void sq_pushconsttable(HSQUIRRELVM v);
SQRESULT sq_newslot(HSQUIRRELVM v, SQInteger idx, SQBool bstatic);
SQRESULT sq_deleteslot(HSQUIRRELVM v, SQInteger idx, SQBool pushval);
SQRESULT sq_set(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_get(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_get_noerr(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_rawget_noerr(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_arrayappend(HSQUIRRELVM v, SQInteger idx);
SQRESULT sq_next(HSQUIRRELVM v, SQInteger idx);

/*calls*/
SQRESULT sq_call(HSQUIRRELVM v, SQInteger params, SQBool retval, SQBool raiseerror);
SQRESULT sq_throwerror(HSQUIRRELVM v, const SQChar* err);

/*raw object handling*/
SQRESULT sq_getstackobj(HSQUIRRELVM v, SQInteger idx, HSQOBJECT* po);
void sq_pushobject(HSQUIRRELVM v, HSQOBJECT obj);
void sq_addref(HSQUIRRELVM v, HSQOBJECT* po);
SQBool sq_release(HSQUIRRELVM v, HSQOBJECT* po);
void sq_resetobject(HSQOBJECT* po);

/*compiler*/
SQRESULT sq_compilebuffer(HSQUIRRELVM v, const SQChar* s, SQInteger size, const SQChar* sourcename, SQBool raiseerror);

/*UTILITY MACRO*/
#define sq_isnumeric(o) ((o)._type&SQOBJECT_NUMERIC)
#define sq_istable(o) ((o)._type==OT_TABLE)
#define sq_isarray(o) ((o)._type==OT_ARRAY)
#define sq_isfunction(o) ((o)._type==OT_FUNCPROTO)
#define sq_isclosure(o) ((o)._type==OT_CLOSURE)
#define sq_isgenerator(o) ((o)._type==OT_GENERATOR)
#define sq_isnativeclosure(o) ((o)._type==OT_NATIVECLOSURE)
#define sq_isstring(o) ((o)._type==OT_STRING)
#define sq_isinteger(o) ((o)._type==OT_INTEGER)
#define sq_isfloat(o) ((o)._type==OT_FLOAT)
#define sq_isuserpointer(o) ((o)._type==OT_USERPOINTER)
#define sq_isuserdata(o) ((o)._type==OT_USERDATA)
#define sq_isthread(o) ((o)._type==OT_THREAD)
#define sq_isnull(o) ((o)._type==OT_NULL)
#define sq_isclass(o) ((o)._type==OT_CLASS)
#define sq_isinstance(o) ((o)._type==OT_INSTANCE)
#define sq_isbool(o) ((o)._type==OT_BOOL)
#define sq_isweakref(o) ((o)._type==OT_WEAKREF)
#define sq_type(o) ((o)._type)

#define sq_pushstring_lit(v, s) sq_pushstring((v), (s), static_cast<SQInteger>(sizeof(s) - 1))

/* ==== SQUIRREL ======================================================================================================================================================== */
// Compiles the text held by a SQBufState and pushes the closure. The reader
// argument is not used by this build (the lexer always reads a SQBufState).
inline SQRESULT(*v_sq_compile)(HSQUIRRELVM v, void* unused, SQBufState* bufferstate, const SQChar* sourcename, SQBool raiseerror);
inline void(*v_sq_addref)(HSQUIRRELVM v, HSQOBJECT* po);
inline void(*v_sq_pushnull)(HSQUIRRELVM v);
inline void(*v_sq_pushstring)(HSQUIRRELVM v, const SQChar* string, SQInteger len);
inline void(*v_sq_pushinteger)(HSQUIRRELVM v, SQInteger val);
inline void(*v_sq_pushbool)(HSQUIRRELVM v, SQBool b);
inline void(*v_sq_pushfloat)(HSQUIRRELVM v, SQFloat val);
inline SQUserPointer(*v_sq_newuserdata)(HSQUIRRELVM v, SQUnsignedInteger size);
inline void(*v_sq_newtable)(HSQUIRRELVM v);
inline void(*v_sq_newarray)(HSQUIRRELVM v, SQInteger size);
inline SQRESULT(*v_sq_arrayappend)(HSQUIRRELVM v, SQInteger idx);
inline void(*v_sq_newclosure)(HSQUIRRELVM v, SQFUNCTION func, SQUnsignedInteger nfreevars);
// Names the native closure on top of the stack; the index argument is unused.
inline SQRESULT(*v_sq_setnativeclosurename)(HSQUIRRELVM v, SQInteger unused, const SQChar* name);
inline SQRESULT(*v_sq_setparamscheck)(HSQUIRRELVM v, SQInteger nparamscheck, const SQChar* typemask);
inline void(*v_sq_pushroottable)(HSQUIRRELVM v);
inline void(*v_sq_push)(HSQUIRRELVM v, SQInteger idx);
inline void(*v_sq_tostring)(HSQUIRRELVM v, SQInteger idx);
inline SQRESULT(*v_sq_getstring)(HSQUIRRELVM v, SQInteger idx, const SQChar** c);
inline void(*v_sq_settop)(HSQUIRRELVM v, SQInteger newtop);
inline SQRESULT(*v_sq_newslot)(HSQUIRRELVM v, SQInteger idx, SQBool bstatic);
// Compiled for the table at index -2, without pushing the removed value.
inline SQRESULT(*v_sq_deleteslot)(HSQUIRRELVM v);
// Compiled for the container at index -3.
inline SQRESULT(*v_sq_set)(HSQUIRRELVM v);
inline SQRESULT(*v_sq_get)(HSQUIRRELVM v, SQInteger idx);
inline SQRESULT(*v_sq_get_noerr)(HSQUIRRELVM v, SQInteger idx);
inline SQRESULT(*v_sq_rawget_noerr)(HSQUIRRELVM v, SQInteger idx);
inline void(*v_sq_pushobject)(HSQUIRRELVM v, HSQOBJECT* po);
inline SQRESULT(*v_sq_throwerror)(HSQUIRRELVM v, const SQChar* err);
inline SQRESULT(*v_sq_call)(HSQUIRRELVM v, SQInteger params, SQBool retval, SQBool raiseerror);
// Compiled for the class at index -1.
inline SQRESULT(*v_sq_createinstance)(HSQUIRRELVM v);
inline SQRESULT(*v_sq_next)(HSQUIRRELVM v, SQInteger idx);

// Returns the vector of a 'Vector' instance on the stack, or raises a script
// error and returns null.
inline SQVector3D*(*v_sq_getvector)(HSQUIRRELVM v, SQInteger idx);
// Pushes a new 'Vector' instance; a copy is owned and freed by the instance.
inline void(*v_sq_pushvector)(HSQUIRRELVM v, const SQVector3D* w, bool copy);

#endif // _SQUIRREL_H_
