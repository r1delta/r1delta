#ifndef SQSTRING_H
#define SQSTRING_H
#include "squirrel.h"
#include "sqobject.h"
#include "sqstate.h"

struct SQString : public SQRefCounted
{
	SQSharedState* _sharedstate;
	SQString* _next;
	SQInteger _len;
	SQHash _hash;
	SQChar _val[1];

};
static_assert(offsetof(SQString, _len) == 0x28);
static_assert(offsetof(SQString, _val) == 0x38);

#endif // SQSTRING_H