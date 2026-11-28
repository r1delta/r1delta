/*	see copyright notice in squirrel.h */
#ifndef _SQTABLE_H_
#define _SQTABLE_H_
/*
* The following code is based on Lua 4.0 (Copyright 1994-2002 Tecgraf, PUC-Rio.)
* http://www.lua.org/copyright.html#4
* http://www.lua.org/source/4.0.1/src_ltable.c.html
*/

#include "tier0/platform.h"
#include "sqobject.h"
#include "sqstring.h"

#if defined(VSCRIPT_DLL_EXPORT) || defined(VSQUIRREL_TEST)
#include "tier0/memdbgon.h"
#undef new // allow placement new
#endif

#define hashptr(p)  ((SQHash)(((SQInteger)((intp)p)) >> 3))

inline SQHash HashObj(const SQObjectPtr &key)
{
	switch(sq_type(key)) {
		case OT_STRING:		return _string(key)->_hash;
		case OT_FLOAT:		return (SQHash)((SQInteger)_float(key));
		case OT_BOOL: case OT_INTEGER:	return (SQHash)((SQInteger)_integer(key));
		default:			return hashptr(key._unVal.pRefCounted);
	}
}

struct SQTable : public SQDelegable 
{
	friend class CSquirrelVM;
public:
	struct _HashNode
	{
		_HashNode() { next = NULL; }
		SQObjectPtr val;
		SQObjectPtr key;
		_HashNode *next;
	};
	_HashNode *_firstfree;
	_HashNode *_nodes;
	SQInteger _numofnodes;
	SQInteger _usednodes;
	

	inline _HashNode *_Get(const SQObjectPtr &key,SQHash hash)
	{
		_HashNode *n = &_nodes[hash];
		do{
			if(_rawval(n->key) == _rawval(key) && sq_type(n->key) == sq_type(key)){
				return n;
			}
		}while((n = n->next));
		return NULL;
	}
	bool Get(const SQObjectPtr &key,SQObjectPtr &val)
	{
		if(sq_type(key) == OT_NULL)
			return false;
		_HashNode *n = _Get(key, HashObj(key) & (_numofnodes - 1));
		if (n) {
			val = _realval(n->val);
			return true;
		}
		return false;
	}
	
	SQInteger CountUsed() const { return _usednodes;}
	
};
static_assert(sizeof(SQTable::_HashNode) == 0x28);
static_assert(offsetof(SQTable, _nodes) == 0x40);
static_assert(sizeof(SQTable) == 0x50);

#define SQ_FOR_EACH_TABLE(tableName, iteratorName) \
	for (SQInteger iteratorName = 0; iteratorName < tableName->_numofnodes; iteratorName++)

#if defined(VSCRIPT_DLL_EXPORT) || defined(VSQUIRREL_TEST)
#include "tier0/memdbgoff.h"
#endif

#endif //_SQTABLE_H_
