/*	see copyright notice in squirrel.h */
#ifndef _SQFUNCPROTO_H_
#define _SQFUNCPROTO_H_

#include "sqobject.h"

struct SQLocalVarInfo
{
	SQObjectPtr _name;
	SQUnsignedInteger _start_op;
	SQUnsignedInteger _end_op;
	SQUnsignedInteger _pos;
};
static_assert(sizeof(SQLocalVarInfo) == 0x20);

struct SQLineInfo
{
	SQInteger _line;
	SQInteger _op;
};

struct SQInstruction
{
	char _data[16];
};

struct SQFunctionProto : public SQRefCounted
{
	SQObjectPtr _sourcename;
	SQObjectPtr _name;
	char pad_0038[8];
	SQInteger _nlocalvarinfos;
	SQLocalVarInfo* _localvarinfos;
	SQInteger _nlineinfos;
	SQLineInfo* _lineinfos;
	char pad_0060[48];
	SQInteger _noutervalues;
	void* _outervalues;
	char pad_00A0[32];
	SQInstruction _instructions[1];
};
static_assert(offsetof(SQFunctionProto, _sourcename) == 0x18);
static_assert(offsetof(SQFunctionProto, _name) == 0x28);
static_assert(offsetof(SQFunctionProto, _lineinfos) == 0x58);
static_assert(offsetof(SQFunctionProto, _instructions) == 0xC0);

#endif // _SQFUNCPROTO_H_
