/*	see copyright notice in squirrel.h */
#ifndef _SQCLOSURE_H_
#define _SQCLOSURE_H_

#include "sqobject.h"

struct SQClosure : public SQCollectable
{
public:
	SQObjectPtr _env;
	SQObjectPtr _function;
	SQObjectPtrVec _outervalues;
	SQObjectPtrVec _defaultparams;
};
static_assert(offsetof(SQClosure, _function) == 0x40);
static_assert(sizeof(SQClosure) == 0x70);

struct SQNativeClosure : public CHAINABLE_OBJ
{
	SQInteger _nparamscheck;
	SQIntVec _typecheck;
	SQObjectPtrVec _outervalues;
	SQObjectPtr _env;
	SQFUNCTION _function;
	SQObjectPtr _name;
};
static_assert(offsetof(SQNativeClosure, _function) == 0x68);
static_assert(offsetof(SQNativeClosure, _name) == 0x70);
static_assert(sizeof(SQNativeClosure) == 0x80);

#endif //_SQCLOSURE_H_
