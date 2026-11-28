/*	see copyright notice in squirrel.h */
#ifndef _SQSTATE_H_
#define _SQSTATE_H_

#include "tier0/platform.h"
#include "squirrel.h"
#include "squtils.h"
#include "sqobject.h"
struct SQString;
struct SQTable;
class CSquirrelVM;
class CSQStateIterator;
struct SQRegFunction;

#define SQ_DIAGPRINT_COUNT 64
#define SQ_DIAGPRINT_LENGTH 256
#define SQ_CONTEXT_NAME_SIZE 16
#define SQ_STATE_FLAG_DEBUGINFO 0x2
//max number of character for a printed number
#define NUMBER_MAX_CHAR 50

struct StringTable
{
	StringTable() = delete;
	~StringTable() = delete;
	SQString *Add(const SQChar *,SQInteger len);
	void Remove(SQString *);
private:
	void Resize(SQInteger size);
	void AllocNodes(SQInteger size);
	SQString **_strings;
	SQUnsignedInteger _numofslots;
	SQUnsignedInteger _slotused;
};

struct RefTable {
	struct RefNode {
		SQObjectPtr obj;
		SQUnsignedInteger refs;
		struct RefNode *next;
	};
	RefTable() = delete;
	~RefTable() = delete;
	void AddRef(SQObject &obj);
	SQBool Release(SQObject &obj);
#ifndef NO_GARBAGE_COLLECTOR
	void Mark(SQCollectable **chain);
#endif
	void Iterate( CSQStateIterator *pIterator );

	void Finalize();
private:
	RefNode *Get(SQObject &obj,SQHash &mainpos,RefNode **prev,bool add);
	RefNode *Add(SQHash mainpos,SQObject &obj);
	void Resize(SQUnsignedInteger size);
	void AllocNodes(SQUnsignedInteger size);
	SQUnsignedInteger _numofslots;
	SQUnsignedInteger _slotused;
	RefNode *_nodes;
	RefNode *_freelist;
	RefNode **_buckets;
};
static_assert(sizeof(RefTable) == 0x20);
static_assert(sizeof(RefTable::RefNode) == 0x20);

#define ADD_STRING(ss,str,len) ss->_stringtable->Add(str,len)
#define REMOVE_STRING(ss,bstr) ss->_stringtable->Remove(bstr)

struct SQObjectPtr;

class CSQStateIterator
{
public:
	// Simple objects
	virtual void PsuedoKey( const char *pszPsuedoKey ) = 0;
	virtual void Key( SQObjectPtr &key ) = 0;
	virtual void Value( SQObjectPtr &value ) = 0;

	virtual bool BeginContained() = 0;
	virtual void EndContained() = 0;
};

struct SQSharedState
{
	SQSharedState() = delete;
	~SQSharedState() = delete;
	void Init();
public:
	SQChar* GetScratchPad(SQInteger size);
	SQInteger GetMetaMethodIdxByName(const SQObjectPtr &name);
#ifndef NO_GARBAGE_COLLECTOR
	SQInteger CollectGarbage(SQVM *vm); 
	static void MarkObject(SQObjectPtr &o,SQCollectable **chain);
#endif
	
	void Iterate( SQVM *vm, CSQStateIterator *pIterator );
	static void IterateObject( CSQStateIterator *pIterator, SQObjectPtr &value, const char *pszName = NULL );

	CSquirrelVM* GetScriptVM() const { return _scriptvm; }
	const SQChar* GetContextName() const { return _contextname; }

	SQChar _diagprints[SQ_DIAGPRINT_COUNT][SQ_DIAGPRINT_LENGTH];
	SQInteger _diagprintindex;
	SQObjectPtrVec *_metamethods;
	SQObjectPtr _metamethodsmap;
	SQObjectPtrVec *_systemstrings;
	SQObjectPtrVec *_types;
	StringTable *_stringtable;
	RefTable _refs_table;
	SQObjectPtr _registry;
	SQObjectPtr _consts;
	SQObjectPtr _constructoridx;
	SQObjectPtr _gamecodevariables;
#ifndef NO_GARBAGE_COLLECTOR
	SQCollectable *_gc_chain;
#endif
	SQObjectPtr _root_vm;
	SQObjectPtr _table_default_delegate;
	static SQRegFunction _table_default_delegate_funcz[];
	SQObjectPtr _array_default_delegate;
	static SQRegFunction _array_default_delegate_funcz[];
	SQObjectPtr _string_default_delegate;
	static SQRegFunction _string_default_delegate_funcz[];
	SQObjectPtr _number_default_delegate;
	static SQRegFunction _number_default_delegate_funcz[];
	SQObjectPtr _generator_default_delegate;
	static SQRegFunction _generator_default_delegate_funcz[];
	SQObjectPtr _closure_default_delegate;
	static SQRegFunction _closure_default_delegate_funcz[];
	SQObjectPtr _thread_default_delegate;
	static SQRegFunction _thread_default_delegate_funcz[];
	SQObjectPtr _class_default_delegate;
	static SQRegFunction _class_default_delegate_funcz[];
	SQObjectPtr _instance_default_delegate;
	static SQRegFunction _instance_default_delegate_funcz[];
	SQObjectPtr _weakref_default_delegate;
	static SQRegFunction _weakref_default_delegate_funcz[];
	
	SQCOMPILERERROR _compilererrorhandler;
	SQPRINTFUNCTION _printfunc;
	SQUnsignedInteger _flags;
	CSquirrelVM *_scriptvm;
	SQInteger _gclockcount;
	SQChar _contextname[SQ_CONTEXT_NAME_SIZE];
	SQObjectPtr _threadfuncnames[5];
public:
	SQChar *_scratchpad;
	SQInteger _scratchpadsize;
};
static_assert(offsetof(SQSharedState, _diagprintindex) == 0x4000);
static_assert(offsetof(SQSharedState, _stringtable) == 0x4030);
static_assert(offsetof(SQSharedState, _refs_table) == 0x4038);
static_assert(offsetof(SQSharedState, _consts) == 0x4068);
static_assert(offsetof(SQSharedState, _gc_chain) == 0x4098);
static_assert(offsetof(SQSharedState, _compilererrorhandler) == 0x4150);
static_assert(offsetof(SQSharedState, _printfunc) == 0x4158);
static_assert(offsetof(SQSharedState, _scriptvm) == 0x4168);
static_assert(offsetof(SQSharedState, _contextname) == 0x4174);
static_assert(offsetof(SQSharedState, _scratchpad) == 0x41D8);
static_assert(sizeof(SQSharedState) == 0x41E8);

#define _sp(s) (_sharedstate->GetScratchPad(s))
#define _spval (_sharedstate->GetScratchPad(-1))

#define _table_ddel		_table(_sharedstate->_table_default_delegate) 
#define _array_ddel		_table(_sharedstate->_array_default_delegate) 
#define _string_ddel	_table(_sharedstate->_string_default_delegate) 
#define _number_ddel	_table(_sharedstate->_number_default_delegate) 
#define _generator_ddel	_table(_sharedstate->_generator_default_delegate) 
#define _closure_ddel	_table(_sharedstate->_closure_default_delegate) 
#define _thread_ddel	_table(_sharedstate->_thread_default_delegate) 
#define _class_ddel		_table(_sharedstate->_class_default_delegate) 
#define _instance_ddel	_table(_sharedstate->_instance_default_delegate) 
#define _weakref_ddel	_table(_sharedstate->_weakref_default_delegate) 

#ifdef SQUNICODE //rsl REAL STRING LEN
#define rsl(l) ((l)<<1)
#else
#define rsl(l) (l)
#endif


bool CompileTypemask(SQIntVec &res,const SQChar *typemask);

#if defined(VSCRIPT_DLL_EXPORT) || defined(VSQUIRREL_TEST)
#ifndef sq_vm_malloc
#define sq_vm_malloc malloc
#define sq_vm_realloc(p,oldsize,size) realloc(p, size)
#define sq_vm_free(p,size) free(p)
#endif
#else
void *sq_vm_malloc(SQUnsignedInteger size);
void *sq_vm_realloc(void *p,SQUnsignedInteger oldsize,SQUnsignedInteger size);
void sq_vm_free(void *p,SQUnsignedInteger size);
#endif
#endif //_SQSTATE_H_
