/*	see copyright notice in squirrel.h */
#ifndef _SQVM_H_
#define _SQVM_H_

#include "tier0/platform.h"
#include "squirrel.h"
#include "sqstate.h"
struct SQInstruction;
enum CmpOP : int;
enum SQMetaMethod : int;
#include "sqobject.h"
#define MAX_NATIVE_CALLS 100
#define MIN_STACK_OVERHEAD 10

class CSquirrelVM;
struct SQInstruction;

//-----------------------------------------------------------------------------
// The three script VMs of the game. The values are the context argument of
// CScriptManager::CreateVM and CSquirrelVM::GetContext.
//-----------------------------------------------------------------------------
enum class SQCONTEXT : int
{
	SERVER = 0,
	CLIENT,
	UI,

	// The enums below are not a context.
	COUNT,
	NONE = COUNT
};

// Names the game gives the contexts (SQSharedState::_contextname).
const SQChar* SQVM_GetContextName(const SQCONTEXT context);

// Logging contexts of script output and of native code working on a VM.
inline eDLL_T SQVM_GetScriptLogContext(const SQCONTEXT context)
{
	return static_cast<eDLL_T>(static_cast<int>(eDLL_T::SCRIPT_SERVER) + static_cast<int>(context));
}
inline eDLL_T SQVM_GetNativeLogContext(const SQCONTEXT context)
{
	return static_cast<eDLL_T>(static_cast<int>(eDLL_T::SERVER) + static_cast<int>(context));
}
#define SQ_SUSPEND_FLAG -666
//base lib
void sq_base_register(HSQUIRRELVM v);

struct SQExceptionTrap{
	SQExceptionTrap() {}
	SQExceptionTrap(SQInteger ss, SQInteger stackbase,SQInstruction *ip, SQInteger ex_target){ _stacksize = ss; _stackbase = stackbase; _ip = ip; _extarget = ex_target;}
	SQExceptionTrap(const SQExceptionTrap &et) { (*this) = et;	}
	SQInteger _stackbase;
	SQInteger _stacksize;
	SQInstruction *_ip;
	SQInteger _extarget;
};



#define _INLINE 

#define STK(a) _stack._vals[_stackbase+(a)]
#define TARGET _stack._vals[_stackbase+arg0]

typedef sqvector<SQExceptionTrap> ExceptionsTraps;

struct SQVM : public CHAINABLE_OBJ
{
	struct VarArgs {
		VarArgs() { size = 0; base = 0; }
		unsigned short size;
		unsigned short base;
	};

	struct CallInfo{
		//CallInfo() { _generator._type = OT_NULL;}
		SQInstruction *_ip;
		SQObjectPtr *_literals;
		SQObjectPtr _closure;
		SQGenerator *_generator;
		SQInteger _etraps;
		SQInteger _prevstkbase;
		SQInteger _prevtop;
		SQInteger _target;
		SQInteger _ncalls;
		SQBool _root;
	};
	
typedef sqvector<CallInfo> CallInfoVec;
public:
	enum ExecutionType { ET_CALL, ET_RESUME_GENERATOR, ET_RESUME_VM, ET_RESUME_THROW_VM };
	SQVM() = delete;
	~SQVM();
	bool Init(SQVM *friendvm, SQInteger stacksize);
	bool Execute(SQObjectPtr &func, SQInteger target, SQInteger nargs, SQInteger stackbase, SQObjectPtr &outres, SQBool raiseerror, ExecutionType et = ET_CALL);
	//starts a native call return when the NATIVE closure returns
	bool CallNative(SQNativeClosure *nclosure, SQInteger nargs, SQInteger stackbase, SQObjectPtr &retval,bool &suspend);
	//starts a SQUIRREL call in the same "Execution loop"
	bool StartCall(SQClosure *closure, SQInteger target, SQInteger nargs, SQInteger stackbase, bool tailcall);
	bool CreateClassInstance(SQClass *theclass, SQObjectPtr &inst, SQObjectPtr &constructor);
	//call a generic closure pure SQUIRREL or NATIVE
	bool Call(SQObjectPtr &closure, SQInteger nparams, SQInteger stackbase, SQObjectPtr &outres,SQBool raiseerror);
	SQRESULT Suspend();

	void CallDebugHook(SQInteger type,SQInteger forcedline=0);
	void (CallErrorHandler)(SQObjectPtr &e);
	bool Get(const SQObjectPtr &self, const SQObjectPtr &key, SQObjectPtr &dest, bool raw, bool fetchroot);
	bool FallBackGet(const SQObjectPtr &self,const SQObjectPtr &key,SQObjectPtr &dest,bool raw);
	bool Set(const SQObjectPtr &self, const SQObjectPtr &key, const SQObjectPtr &val, bool fetchroot);
	bool NewSlot(const SQObjectPtr &self, const SQObjectPtr &key, const SQObjectPtr &val,bool bstatic);
	bool DeleteSlot(const SQObjectPtr &self, const SQObjectPtr &key, SQObjectPtr &res);
	bool Clone(const SQObjectPtr &self, SQObjectPtr &target);
	bool ObjCmp(const SQObjectPtr &o1, const SQObjectPtr &o2,SQInteger &res);
	bool StringCat(const SQObjectPtr &str, const SQObjectPtr &obj, SQObjectPtr &dest);
	bool IsEqual(SQObjectPtr &o1,SQObjectPtr &o2,bool &res);
	void ToString(const SQObjectPtr &o,SQObjectPtr &res);
	SQString *PrintObjVal(const SQObject &o);

 
	// Forward arguments directly to the native ellipsis without reformatting.
	template<typename... Args>
	void Raise_Error(const SQChar* pszFormat, Args... args);
	void Raise_Error(SQObjectPtr &desc);
	void Raise_IdxError(SQObject &o);
	void Raise_CompareError(const SQObject &o1, const SQObject &o2);
	void Raise_ParamTypeError(SQInteger nparam,SQInteger typemask,SQInteger type);

	void TypeOf(const SQObjectPtr &obj1, SQObjectPtr &dest);
	bool CallMetaMethod(SQDelegable *del, SQMetaMethod mm, SQInteger nparams, SQObjectPtr &outres);
	bool ArithMetaMethod(SQInteger op, const SQObjectPtr &o1, const SQObjectPtr &o2, SQObjectPtr &dest);
	bool Return(SQInteger _arg0, SQInteger _arg1, SQObjectPtr &retval);
	//new stuff
	_INLINE bool ARITH_OP(SQUnsignedInteger op,SQObjectPtr &trg,const SQObjectPtr &o1,const SQObjectPtr &o2);
	_INLINE bool BW_OP(SQUnsignedInteger op,SQObjectPtr &trg,const SQObjectPtr &o1,const SQObjectPtr &o2);
	_INLINE bool NEG_OP(SQObjectPtr &trg,const SQObjectPtr &o1);
	_INLINE bool CMP_OP(CmpOP op, const SQObjectPtr &o1,const SQObjectPtr &o2,SQObjectPtr &res);
	bool CLOSURE_OP(SQObjectPtr &target, SQFunctionProto *func);
	bool GETVARGV_OP(SQObjectPtr &target,SQObjectPtr &idx,CallInfo *ci);
	bool CLASS_OP(SQObjectPtr &target,SQInteger base,SQInteger attrs);
	bool GETPARENT_OP(SQObjectPtr &o,SQObjectPtr &target);
	//return true if the loop is finished
	bool FOREACH_OP(SQObjectPtr &o1,SQObjectPtr &o2,SQObjectPtr &o3,SQObjectPtr &o4,SQInteger arg_2,int exitpos,int &jump);
	bool DELEGATE_OP(SQObjectPtr &trg,SQObjectPtr &o1,SQObjectPtr &o2);
	_INLINE bool LOCAL_INC(SQInteger op,SQObjectPtr &target, SQObjectPtr &a, SQObjectPtr &incr);
	_INLINE bool PLOCAL_INC(SQInteger op,SQObjectPtr &target, SQObjectPtr &a, SQObjectPtr &incr);
	_INLINE bool DerefInc(SQInteger op,SQObjectPtr &target, SQObjectPtr &self, SQObjectPtr &key, SQObjectPtr &incr, bool postfix);
	void PopVarArgs(VarArgs &vargs);
	void ClearStack(SQInteger last_top);
#ifdef _DEBUG_DUMP
	void dumpstack(SQInteger stackbase=-1, bool dumpall = false);
#endif

#ifndef NO_GARBAGE_COLLECTOR
	void Mark(SQCollectable **chain);
#endif
	void Iterate( CSQStateIterator *pIterator );

	void Finalize();
	void Release();
////////////////////////////////////////////////////////////////////////////
	//stack functions for the api
	void Remove(SQInteger n);

	bool IsFalse(SQObjectPtr &o);
	
	void Pop() { Pop(1); }
	void Pop(SQInteger n);
	void Push(const SQObjectPtr &o);
	SQObjectPtr &Top() { return _stack[_top-1]; }
	SQObjectPtr &PopGet() { return _stack[--_top]; }
	SQObjectPtr &GetUp(SQInteger n) { return _stack[_top+n]; }
	SQObjectPtr &GetAt(SQInteger n) { return _stack[n]; }

	CSquirrelVM* GetScriptVM() const;
	const SQChar* GetContextName() const;
	SQCONTEXT GetContext() const;

    
	SQObjectPtrVec _stack;
	sqvector<void*> _vargsstack;
	SQInteger _top;
	SQInteger _stackbase;
	SQObjectPtr _roottable;
	SQObjectPtr _lasterror;
	SQObjectPtr _errorhandler;
	void *_debughook_line;
	void *_debughook_error;

	SQObjectPtr temp_reg;
	

	CallInfo* _callsstack;
	SQInteger _callsstacksize;
	SQInteger _alloccallsstacksize;
	sqvector<CallInfo>  _callstackdata;

	sqvector<void*> _etraps;
	CallInfo *ci;
	void *_foreignptr;
	//VMs sharing the same state
	SQSharedState *_sharedstate;
	SQInteger _nnativecalls;
	//suspend infos
	SQBool _suspended;
	SQInteger unk_00F8;
	SQBool _suspended_root;
	SQInteger _suspended_target;
	SQInteger _suspended_traps;
	SQInteger _suspend_varargs;
	SQBool _codethreadwait;
	SQObjectPtr _codeboundary;
};
static_assert(sizeof(SQVM::CallInfo) == 0x40);
static_assert(offsetof(SQVM, _stack) == 0x30);
static_assert(offsetof(SQVM, _top) == 0x50);
static_assert(offsetof(SQVM, _stackbase) == 0x54);
static_assert(offsetof(SQVM, _roottable) == 0x58);
static_assert(offsetof(SQVM, _lasterror) == 0x68);
static_assert(offsetof(SQVM, _callsstack) == 0xA8);
static_assert(offsetof(SQVM, _sharedstate) == 0xE8);
static_assert(offsetof(SQVM, _suspended) == 0xF4);
static_assert(sizeof(SQVM) == 0x120);

struct AutoDec{
	AutoDec(SQInteger *n) { _n = n; }
	~AutoDec() { (*_n)--; }
	SQInteger *_n;
};

inline SQObjectPtr &stack_get(HSQUIRRELVM v,SQInteger idx){return ((idx>=0)?(v->GetAt(idx+v->_stackbase-1)):(v->GetUp(idx)));}

#define _ss(_vm_) (_vm_)->_sharedstate

#ifndef NO_GARBAGE_COLLECTOR
#define _opt_ss(_vm_) (_vm_)->_sharedstate
#else
#define _opt_ss(_vm_) NULL
#endif


#define POP_CALLINFO(v){ \
	v->_callsstacksize--; \
	v->ci->_closure.Null(); \
	if(v->_callsstacksize)	\
		v->ci = &v->_callsstack[v->_callsstacksize-1] ; \
	else	\
		v->ci = NULL; \
}
//-----------------------------------------------------------------------------
// Script output and errors
//-----------------------------------------------------------------------------
// Receives everything a VM prints (script 'print', error reports), one call
// per print, on the thread that runs the VM.
typedef void(*ScriptPrintCallback_t)(const SQCONTEXT context, const SQChar* pszText);
void SQVM_AddPrintCallback(const ScriptPrintCallback_t pfnCallback);

enum class ScriptErrorType_t : int
{
	COMPILE = 0, // A script failed to compile.
	RUNTIME      // A running script raised an error or failed an assert.
};

struct ScriptErrorInfo_t
{
	SQCONTEXT m_Context;
	ScriptErrorType_t m_Type;

	// True when the game's policy ('fatal_script_errors', per context
	// overrides) treats this error as fatal.
	bool m_bFatal;

	// The error message. For compile errors also the script file (relative
	// to 'scripts/vscripts/'), line and column; null and 0 otherwise.
	const SQChar* m_pszMessage;
	const SQChar* m_pszSourceFile;
	SQInteger m_nLine;
	SQInteger m_nColumn;

	// Everything the game printed for this error: header, offending source
	// line, call stack, locals and diagnostic prints.
	const SQChar* m_pszReport;
};

// Called after the game reported a script error, on the thread that runs the
// VM. The strings are only valid during the call.
typedef void(*ScriptErrorCallback_t)(const ScriptErrorInfo_t& info);
void SQVM_AddErrorCallback(const ScriptErrorCallback_t pfnCallback);

// While at least one of these is alive on the calling thread, script errors
// are reported but never treated as fatal (interactive console code).
class CScriptNonFatalErrorScope
{
public:
	CScriptNonFatalErrorScope();
	~CScriptNonFatalErrorScope();

	CScriptNonFatalErrorScope(const CScriptNonFatalErrorScope&) = delete;
	CScriptNonFatalErrorScope& operator=(const CScriptNonFatalErrorScope&) = delete;
};

// Writes text that was held back for an unterminated line to the log.
void SQVM_FlushPrintBuffer(const SQCONTEXT context);

// Brackets the game's reporting of one script error: everything printed in
// between is logged as an error and collected for the error callbacks.
void SQVM_BeginErrorReport(const SQCONTEXT context);
void SQVM_EndErrorReport(HSQUIRRELVM v, const ScriptErrorType_t type, const SQChar* const pszMessage,
	const SQChar* const pszSourceFile, const SQInteger nLine, const SQInteger nColumn);
const char* SQVM_GetPendingErrorReport(const SQChar* pszContextName);

bool SQVM_ShouldErrorBeFatal(const SQChar* pszContextName);

/* ==== SQUIRREL ======================================================================================================================================================== */
inline void(*v_SQVM__Push)(HSQUIRRELVM v, const SQObjectPtr* o);
inline void(*v_SQVM__Pop)(HSQUIRRELVM v, SQInteger n);
inline void(*v_SQVM__Raise_Error)(HSQUIRRELVM v, const SQChar* pszFormat, ...);

template<typename... Args>
inline void SQVM::Raise_Error(const SQChar* pszFormat, Args... args)
{
	v_SQVM__Raise_Error(this, pszFormat, args...);
}

// The print functions the VM gets by context. As shipped they format the text
// and drop it, unless a fatal error report is being captured.
inline void(*v_Script_PrintFunc_Server)(HSQUIRRELVM v, const SQChar* fmt, ...);
inline void(*v_Script_PrintFunc_Client)(HSQUIRRELVM v, const SQChar* fmt, ...);
inline void(*v_Script_PrintFunc_UI)(HSQUIRRELVM v, const SQChar* fmt, ...);

// Decides from 'fatal_script_errors', 'fatal_script_errors_client' and
// 'fatal_script_errors_server' whether an error of a context is fatal.
inline bool(*v_SQVM_ShouldErrorBeFatal)(const SQChar* pszContextName);

#endif //_SQVM_H_
