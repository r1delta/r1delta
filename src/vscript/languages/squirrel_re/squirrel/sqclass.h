/*	see copyright notice in squirrel.h */
#ifndef _SQCLASS_H_
#define _SQCLASS_H_

#include "tier0/platform.h"
#include "vscript/languages/squirrel_re/include/sqobject.h"
#include "vscript/languages/squirrel_re/include/sqtable.h"

struct SQInstance;

struct SQClassMember {
	SQClassMember() {}
	SQClassMember(const SQClassMember& o) {
		val = o.val;
		attrs = o.attrs;
	}
	SQObjectPtr val;
	SQObjectPtr attrs;
};
static_assert(sizeof(SQClassMember) == 0x20);

typedef sqvector<SQClassMember> SQClassMemberVec;

#define MEMBER_TYPE_METHOD 0x01000000
#define MEMBER_TYPE_FIELD 0x02000000
#define MEMBER_MAX_COUNT 0x00FFFFFF

#define _ismethod(o) (_integer(o)&MEMBER_TYPE_METHOD)
#define _isfield(o) (_integer(o)&MEMBER_TYPE_FIELD)
#define _make_method_idx(i) ((SQInteger)(MEMBER_TYPE_METHOD|i))
#define _make_field_idx(i) ((SQInteger)(MEMBER_TYPE_FIELD|i))
#define _member_type(o) (_integer(o)&0xFF000000)
#define _member_idx(o) (_integer(o)&0x00FFFFFF)

#define SQ_VECTOR_TYPE_TAG (reinterpret_cast<SQUserPointer>(1ull))

struct SQClass : public CHAINABLE_OBJ
{
	// NOTE: when rebuilding NewSlot, implement the patch from commit:
	// https://github.com/albertodemichelis/squirrel/commit/23a0620658714b996d20da3d4dd1a0dcf9b0bd98

	bool NewSlot(void* pSharedState, void* pKey, void* pValue, bool bStatic);

	SQTable* _members;
	SQClass* _base;
	SQClassMemberVec _defaultvalues;
	SQClassMemberVec _methods;
	SQObjectPtrVec _metamethods;    //0x0060
	SQObjectPtr _attributes;        //0x0070
	SQUserPointer _typetag;         //0x0080
	SQRELEASEHOOK _hook;            //0x0088
	bool _locked;                  //0x0090
	SQInteger _udsize;              //0x0094
};
static_assert(offsetof(SQClass, _base) == 0x38);
static_assert(offsetof(SQClass, _defaultvalues) + offsetof(SQClassMemberVec, _size) == 72);
static_assert(offsetof(SQClass, _methods) + offsetof(SQClassMemberVec, _size) == 88);
static_assert(offsetof(SQClass, _typetag) == 0x80);
static_assert(sizeof(SQClass) == 0x98);
struct SQInstance : public SQDelegable
{
	// Explicit receiver avoids the inherited virtual Finalize dispatch thunk.
	static void Finalize(SQInstance* pInstance);
	SQClass* _class;            //0x0038
	SQUserPointer _userpointer; //0x0040
	SQRELEASEHOOK _hook;        //0x0048
	SQInteger _memsize;         //0x0050
	SQObjectPtr _values[1];     //0x0058
};
static_assert(offsetof(SQInstance, _class) == 0x38);
static_assert(offsetof(SQInstance, _userpointer) == 0x40);
static_assert(offsetof(SQInstance, _values) == 0x58);

inline void(*v_SQInstance__Finalize)(SQInstance* thisp);
// Native NewSlot uses shared-state/object references; the bound pointer keeps
// the established opaque ABI while the class reads verified sqvector fields.
inline bool(*SQClass__NewSlot)(SQClass*, void* pSharedState, void* pKey, void* pValue, bool bStatic);

#endif // _SQCLASS_H_
