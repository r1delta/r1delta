/*	see copyright notice in squirrel.h */
#ifndef _SQUSERDATA_H_
#define _SQUSERDATA_H_

#include "tier0/platform.h"
#include "sqobject.h"
#include "sqstate.h"

#if defined(VSCRIPT_DLL_EXPORT) || defined(VSQUIRREL_TEST)
#include "tier0/memdbgon.h"
#undef new // allow placement new
#endif
struct SQUserData : SQDelegable
{
	SQUserData() = delete;
	~SQUserData();
#ifndef NO_GARBAGE_COLLECTOR
	void Mark(SQCollectable **chain);
	void Finalize();
#endif
	void Iterate( CSQStateIterator *pIterator );

	void Release();
		
	SQInteger _size;
	SQRELEASEHOOK _hook;
	SQUserPointer _typetag;
	SQChar _val[1];
};
static_assert(offsetof(SQUserData, _hook) == 0x40);
static_assert(offsetof(SQUserData, _val) == 0x50);

#if defined(VSCRIPT_DLL_EXPORT) || defined(VSQUIRREL_TEST)
#include "tier0/memdbgoff.h"
#endif
#endif //_SQUSERDATA_H_
