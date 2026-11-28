//=============================================================================//
//
// Purpose: Squirrel VM
//
//=============================================================================//
#include "core/stdafx.h"
#include "squirrel.h"
#include "sqvm.h"
#include "sqarray.h"
#include "sqstate.h"
#include "sqstdaux.h"
#include "vscript/languages/squirrel/vsquirrel/vsquirrel.h"
#include "security/guard.h"
#include "tier0/icommandline.h"
#include <cmath>

// Size of the buffer the game's print functions format into.
constexpr size_t SQVM_PRINT_BUFFER_SIZE = 2048;

static const SQChar* const s_ContextNames[] = { "SERVER", "CLIENT", "UI" };

// Text of a line that did not end yet, by context.
static string s_PrintLine[static_cast<int>(SQCONTEXT::COUNT)];

// The error report that is being printed, by context.
static string s_ErrorReport[static_cast<int>(SQCONTEXT::COUNT)];
static bool s_bErrorReportActive[static_cast<int>(SQCONTEXT::COUNT)];

// Depth of CScriptNonFatalErrorScope on this thread.
static thread_local int s_nNonFatalErrorScopeDepth = 0;

static vector<ScriptPrintCallback_t>& SQVM_GetPrintCallbacks()
{
	static vector<ScriptPrintCallback_t> s_Callbacks;
	return s_Callbacks;
}

static vector<ScriptErrorCallback_t>& SQVM_GetErrorCallbacks()
{
	static vector<ScriptErrorCallback_t> s_Callbacks;
	return s_Callbacks;
}

//---------------------------------------------------------------------------------
// Purpose: gets the name the game gives a script context
//---------------------------------------------------------------------------------
const SQChar* SQVM_GetContextName(const SQCONTEXT context)
{
	Assert(context != SQCONTEXT::NONE);
	return s_ContextNames[static_cast<int>(context)];
}

//---------------------------------------------------------------------------------
// Purpose: adds a receiver for everything the VMs print
//---------------------------------------------------------------------------------
void SQVM_AddPrintCallback(const ScriptPrintCallback_t pfnCallback)
{
	SQVM_GetPrintCallbacks().push_back(pfnCallback);
}

//---------------------------------------------------------------------------------
// Purpose: adds a receiver for script error reports
//---------------------------------------------------------------------------------
void SQVM_AddErrorCallback(const ScriptErrorCallback_t pfnCallback)
{
	SQVM_GetErrorCallbacks().push_back(pfnCallback);
}

//---------------------------------------------------------------------------------
// Purpose: writes one finished line of script output to the log
//---------------------------------------------------------------------------------
static void SQVM_LogLine(const SQCONTEXT context, const char* const pszLine)
{
	const eDLL_T logContext = SQVM_GetScriptLogContext(context);

	if (s_bErrorReportActive[static_cast<int>(context)])
	{
		Error(logContext, 0, "%s\n", pszLine);
	}
	else
	{
		Msg(logContext, "%s\n", pszLine);
	}
}

//---------------------------------------------------------------------------------
// Purpose: writes text that was held back for an unterminated line to the log
//---------------------------------------------------------------------------------
void SQVM_FlushPrintBuffer(const SQCONTEXT context)
{
	string& svLine = s_PrintLine[static_cast<int>(context)];

	if (!svLine.empty())
	{
		SQVM_LogLine(context, svLine.c_str());
		svLine.clear();
	}
}

//---------------------------------------------------------------------------------
// Purpose: logs script output line by line; a script may print a line in
//          several pieces, and the log puts a prefix in front of every write
//---------------------------------------------------------------------------------
static void SQVM_LogText(const SQCONTEXT context, const char* pszText)
{
	string& svLine = s_PrintLine[static_cast<int>(context)];

	for (;;)
	{
		const char* const pszEnd = strchr(pszText, '\n');

		if (!pszEnd)
		{
			svLine.append(pszText);
			break;
		}

		svLine.append(pszText, pszEnd);
		SQVM_LogLine(context, svLine.c_str());
		svLine.clear();

		pszText = pszEnd + 1;
	}

	// A line the log cannot hold in one write is not worth holding back.
	if (svLine.size() >= SQVM_PRINT_BUFFER_SIZE)
	{
		SQVM_FlushPrintBuffer(context);
	}
}

//---------------------------------------------------------------------------------
// Purpose: the VM's print function; as shipped the text was formatted and then
//          dropped, so neither script 'print' nor script errors were visible
// Input  : context -
//          v -
//          pfnOriginal - the game's print function of the context
//          *fmt -
//          args -
//---------------------------------------------------------------------------------
static void SQVM_PrintFunc(const SQCONTEXT context, HSQUIRRELVM v,
	void(*const pfnOriginal)(HSQUIRRELVM, const SQChar*, ...), const SQChar* const fmt, va_list args)
{
	char szBuf[SQVM_PRINT_BUFFER_SIZE];

	if (vsnprintf(szBuf, sizeof(szBuf), fmt, args) < 0)
	{
		szBuf[0] = '\0';
	}

	// The game's function appends the text to the report it writes for a
	// fatal script error.
	pfnOriginal(v, "%s", szBuf);

	if (s_bErrorReportActive[static_cast<int>(context)])
	{
		s_ErrorReport[static_cast<int>(context)].append(szBuf);
	}

	SQVM_LogText(context, szBuf);

	for (const ScriptPrintCallback_t pfnCallback : SQVM_GetPrintCallbacks())
	{
		pfnCallback(context, szBuf);
	}
}

static void Script_PrintFunc_Server(HSQUIRRELVM v, const SQChar* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	SQVM_PrintFunc(SQCONTEXT::SERVER, v, v_Script_PrintFunc_Server, fmt, args);
	va_end(args);
}

static void Script_PrintFunc_Client(HSQUIRRELVM v, const SQChar* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	SQVM_PrintFunc(SQCONTEXT::CLIENT, v, v_Script_PrintFunc_Client, fmt, args);
	va_end(args);
}

static void Script_PrintFunc_UI(HSQUIRRELVM v, const SQChar* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	SQVM_PrintFunc(SQCONTEXT::UI, v, v_Script_PrintFunc_UI, fmt, args);
	va_end(args);
}

//---------------------------------------------------------------------------------
// Purpose: starts collecting what the game prints for one script error
//---------------------------------------------------------------------------------
void SQVM_BeginErrorReport(const SQCONTEXT context)
{
	SQVM_FlushPrintBuffer(context);

	s_ErrorReport[static_cast<int>(context)].clear();
	s_bErrorReportActive[static_cast<int>(context)] = true;
}

const char* SQVM_GetPendingErrorReport(const SQChar* pszContextName)
{
	SQCONTEXT ctx = SQCONTEXT::UI;
	if (pszContextName)
	{
		if (_stricmp(pszContextName, "SERVER") == 0)
			ctx = SQCONTEXT::SERVER;
		else if (_stricmp(pszContextName, "CLIENT") == 0)
			ctx = SQCONTEXT::CLIENT;
		else
			ctx = SQCONTEXT::UI;
	}
	SQVM_FlushPrintBuffer(ctx);
	return s_ErrorReport[static_cast<int>(ctx)].c_str();
}

//---------------------------------------------------------------------------------
// Purpose: ends the collection and hands the error to the subscribers
// Input  : v -
//          type -
//          *pszMessage -
//          *pszSourceFile - null for runtime errors
//          nLine -
//          nColumn -
//---------------------------------------------------------------------------------
void SQVM_EndErrorReport(HSQUIRRELVM v, const ScriptErrorType_t type, const SQChar* const pszMessage,
	const SQChar* const pszSourceFile, const SQInteger nLine, const SQInteger nColumn)
{
	const SQCONTEXT context = v->GetContext();

	SQVM_FlushPrintBuffer(context);
	s_bErrorReportActive[static_cast<int>(context)] = false;

	ScriptErrorInfo_t info;
	info.m_Context = context;
	info.m_Type = type;
	info.m_bFatal = SQVM_ShouldErrorBeFatal(v->GetContextName());
	info.m_pszMessage = pszMessage;
	info.m_pszSourceFile = pszSourceFile;
	info.m_nLine = nLine;
	info.m_nColumn = nColumn;
	info.m_pszReport = s_ErrorReport[static_cast<int>(context)].c_str();

	for (const ScriptErrorCallback_t pfnCallback : SQVM_GetErrorCallbacks())
	{
		pfnCallback(info);
	}
}

//---------------------------------------------------------------------------------
// Purpose: prints the compile error and context to the console
// Input  : v -
//			*pszError -
//			*pszFile -
//			nLine -
//			nColumn -
//---------------------------------------------------------------------------------
DECLARE_HOOK(SQVM_CompileError, "launcher.dll + 0x40F10 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20",
	[](auto& hook, HSQUIRRELVM v, const SQChar* pszError, const SQChar* pszFile, SQInteger nLine, SQInteger nColumn) -> void
{
	SQVM_BeginErrorReport(v->GetContext());

	// Prints the report through the VM's print function and applies the
	// fatal error policy.
	hook.Original(v, pszError, pszFile, nLine, nColumn);

	SQVM_EndErrorReport(v, ScriptErrorType_t::COMPILE, pszError, pszFile, nLine, nColumn);
});

//---------------------------------------------------------------------------------
// Purpose: decides whether a script error of a context is fatal
// Input  : *pszContextName - "SERVER", "CLIENT" or "UI"
//---------------------------------------------------------------------------------
bool SQVM_ShouldErrorBeFatal(const SQChar* pszContextName)
{
	if (s_nNonFatalErrorScopeDepth > 0)
	{
		return false;
	}

	return v_SQVM_ShouldErrorBeFatal(pszContextName);
}

//---------------------------------------------------------------------------------
CScriptNonFatalErrorScope::CScriptNonFatalErrorScope()
{
	++s_nNonFatalErrorScopeDepth;
}

CScriptNonFatalErrorScope::~CScriptNonFatalErrorScope()
{
	--s_nNonFatalErrorScopeDepth;
}

//---------------------------------------------------------------------------------
void SQVM::Push(const SQObjectPtr& o)
{
	v_SQVM__Push(this, &o);
}

void SQVM::Pop(const SQInteger n)
{
	v_SQVM__Pop(this, n);
}

CSquirrelVM* SQVM::GetScriptVM() const
{
	return _sharedstate->GetScriptVM();
}

const SQChar* SQVM::GetContextName() const
{
	return _sharedstate->GetContextName();
}

SQCONTEXT SQVM::GetContext() const
{
	return GetScriptVM()->GetContext();
}

static void(*v_SQObjectPtrVec_Resize)(SQObjectPtrVec* pVec, unsigned int nNewSize, const SQObjectPtr* pFill);

//---------------------------------------------------------------------------------
ON_DLL_LOAD("launcher.dll", SquirrelVMBindings, [](CModule&)
{
	Module_CheckedRVA(g_LauncherDll, 0x3A740, "44 8B 41 50 45 8B C8 49 C1 E1 04 4C 03 49 30 41 8D 40 01 89").GetPtr(v_SQVM__Push);
	Module_CheckedRVA(g_LauncherDll, 0x3A6C0, "85 D2 7E 79 57 48 83 EC 20 48 89 5C 24 30 48 8B F9 8B DA 0F").GetPtr(v_SQVM__Pop);
	Module_CheckedRVA(g_LauncherDll, 0x3AB00, "48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 55 56 57 41").GetPtr(v_SQVM__Raise_Error);
	Module_CheckedRVA(g_LauncherDll, 0x2FB30, "41 56 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40 48 89 74 24").GetPtr(v_SQObjectPtrVec_Resize);
	LogFunAdr("SQVM::Push", v_SQVM__Push);
	LogFunAdr("SQVM::Pop", v_SQVM__Pop);
	LogFunAdr("SQVM::Raise_Error", v_SQVM__Raise_Error);
	LogFunAdr("SQObjectPtrVec::resize", v_SQObjectPtrVec_Resize);
});

static constexpr SQInteger SQ_ARRAY_MAX_SIZE = 1 << 24;
static constexpr SQInteger SQ_STACK_MAX_SIZE = 1 << 20;

static bool SQVM_CheckArraySizeArg(HSQUIRRELVM v, const char* const pszContext)
{
	if (sq_gettop(v) < 2)
		return true;

	const SQObjectType eType = sq_gettype(v, 2);
	if (eType == OT_FLOAT)
	{
		SQFloat flSize = 0.0f;
		if (SQ_SUCCEEDED(sq_getfloat(v, 2, &flSize))
			&& (!std::isfinite(flSize) || flSize < 0.0f || flSize > static_cast<float>(SQ_ARRAY_MAX_SIZE)))
		{
			Sec_Refused("sq_array_bounds", "%s(%.1f) out of range [0, %d]", pszContext, flSize, SQ_ARRAY_MAX_SIZE);
			return false;
		}
		return true;
	}

	SQInteger nSize = 0;
	if (eType == OT_INTEGER && SQ_SUCCEEDED(sq_getinteger(v, 2, &nSize))
		&& (nSize < 0 || nSize > SQ_ARRAY_MAX_SIZE))
	{
		Sec_Refused("sq_array_bounds", "%s(%d) out of range [0, %d]", pszContext, nSize, SQ_ARRAY_MAX_SIZE);
		return false;
	}
	return true;
}

static bool SQVM_EnsureStackRoom(HSQUIRRELVM pTarget, const SQInteger nExtra)
{
	if (!pTarget || !v_SQObjectPtrVec_Resize || nExtra < 0 || nExtra > SQ_STACK_MAX_SIZE)
		return false;

	const int64 nNeeded = static_cast<int64>(pTarget->_top) + nExtra + MIN_STACK_OVERHEAD;
	if (nNeeded > SQ_STACK_MAX_SIZE)
		return false;

	if (nNeeded > static_cast<int64>(pTarget->_stack.size()))
	{
		SQObjectPtr nullObj;
		v_SQObjectPtrVec_Resize(&pTarget->_stack, static_cast<unsigned int>(nNeeded), &nullObj);
	}
	return true;
}

// Prevent 32-bit 16 * n heap allocation overflow in array(n) and array.resize(n).
DECLARE_HOOK(Squirrel_BaseArray,
	"launcher.dll + 0x64680 : 41 56 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50 48 89 6C 24",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_array_bounds") && !SQVM_CheckArraySizeArg(v, "array"))
		return sq_throwerror(v, _SC("array size out of range"));
	return hook.Original(v);
});

DECLARE_HOOK(Squirrel_ArrayResize,
	"launcher.dll + 0x657F0 : 48 8B C4 41 56 48 83 EC 40 48 C7 40 D8 FE FF FF FF 48 89 58 08 48 89 68",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_array_bounds") && !SQVM_CheckArraySizeArg(v, "array.resize"))
		return sq_throwerror(v, _SC("array size out of range"));
	return hook.Original(v);
});

// Prevent CVE-2026-3389 (empty regexp pattern) and uninitialized stack pointer
// dereference on non-string regexp() arguments.
DECLARE_HOOK(Squirrel_RegexpCtor,
	"launcher.dll + 0x5AA10 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48 48 8B D9 8B",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_regexp"))
	{
		const SQChar* pszPattern = nullptr;
		if (sq_gettop(v) < 2 || sq_gettype(v, 2) != OT_STRING
			|| SQ_FAILED(sq_getstring(v, 2, &pszPattern)) || !pszPattern || !pszPattern[0])
		{
			Sec_Refused("sq_regexp", "regexp() requires a non-empty string pattern");
			return sq_throwerror(v, _SC("regexp() requires a non-empty string pattern"));
		}
	}
	return hook.Original(v);
});

// Block unauthenticated Squirrel remote eval listener (ports 15100-15102) and
// ScriptDebugger.exe CreateProcess unless explicitly opted in on the command line.
DECLARE_HOOK(Squirrel_ConnectDebugger,
	"launcher.dll + 0x20B60 : 40 53 48 81 EC E0 00 00 00 48 8B 81 80 00 00 00 48 8B D9 83 78 64 00 75",
	[](auto& hook, void* pThis) -> bool
{
	if (!Sec_GuardDisabled("sq_debugger") && !CommandLine()->FindParm("-r1delta_allow_script_debugger"))
	{
		Sec_Refused("sq_debugger", "refused Squirrel script debugger listener");
		return false;
	}
	return hook.Original(pThis);
});

// Block CVE-2026-9541 closure bytecode deserialization path.
DECLARE_HOOK(Squirrel_ReadState,
	"launcher.dll + 0x25330 : 40 53 57 48 83 EC 48 F6 42 29 01 48 8B F9 48 8B CA 48 8B DA 48 8D 54 24",
	[](auto& hook, void* pThis, void* pBuf) -> bool
{
	if (Sec_GuardDisabled("sq_readstate"))
		return hook.Original(pThis, pBuf);
	Sec_Refused("sq_readstate", "blocked Squirrel ReadState bytecode deserialization");
	return false;
});

// Prevent CVE-2022-30292 stack heap-overflow + virtual Release() RCE in
// thread.call, thread.acall and closure.acall/pacall by growing/bounding _stack.
DECLARE_HOOK(Squirrel_ThreadCall,
	"launcher.dll + 0x67560 : 40 57 41 56 41 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 60",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_stack_overflow") && sq_gettop(v) >= 1 && sq_gettype(v, 1) == OT_THREAD)
	{
		HSQUIRRELVM const pThread = _thread(stack_get(v, 1));
		const SQInteger nParams = sq_gettop(v);
		if (!SQVM_EnsureStackRoom(pThread, nParams + 2) || !SQVM_EnsureStackRoom(v, 2))
		{
			Sec_Refused("sq_stack_overflow", "thread.call(%d args) exceeded stack limit", nParams);
			return sq_throwerror(v, _SC("stack overflow"));
		}
	}
	return hook.Original(v);
});

DECLARE_HOOK(Squirrel_ThreadACall,
	"launcher.dll + 0x677D0 : 41 54 41 56 41 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 60",
	[](auto& hook, HSQUIRRELVM v) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_stack_overflow") && sq_gettop(v) >= 2
		&& sq_gettype(v, 1) == OT_THREAD && sq_gettype(v, 2) == OT_ARRAY)
	{
		HSQUIRRELVM const pThread = _thread(stack_get(v, 1));
		const SQInteger nArgs = _array(stack_get(v, 2))->Size();
		if (!SQVM_EnsureStackRoom(pThread, nArgs + 4) || !SQVM_EnsureStackRoom(v, 2))
		{
			Sec_Refused("sq_stack_overflow", "thread.acall(%d args) exceeded stack limit", nArgs);
			return sq_throwerror(v, _SC("stack overflow"));
		}
	}
	return hook.Original(v);
});

DECLARE_HOOK(Squirrel_ClosureACallImpl,
	"launcher.dll + 0x66920 : 48 89 5C 24 10 48 89 6C 24 18 56 41 56 41 57 48 83 EC 20 4C 8B 49 30 48",
	[](auto& hook, HSQUIRRELVM v, SQBool bRaiseError) -> SQInteger
{
	if (!Sec_GuardDisabled("sq_stack_overflow") && sq_gettop(v) >= 2 && sq_gettype(v, 2) == OT_ARRAY)
	{
		const SQInteger nArgs = _array(stack_get(v, 2))->Size();
		if (!SQVM_EnsureStackRoom(v, nArgs + 4))
		{
			Sec_Refused("sq_stack_overflow", "closure.acall(%d args) exceeded stack limit", nArgs);
			return sq_throwerror(v, _SC("stack overflow"));
		}
	}
	return hook.Original(v, bRaiseError);
});

DECLARE_HOOK(SquirrelVM_Script_PrintFunc_Server, "launcher.dll + 0x254F0 : 48 8B C4 48 89 50 10 4C 89 40 18 4C 89 48 20 53 57 48 81 EC", &v_Script_PrintFunc_Server, Script_PrintFunc_Server);
DECLARE_HOOK(SquirrelVM_Script_PrintFunc_Client, "launcher.dll + 0x255E0 : 48 8B C4 48 89 50 10 4C 89 40 18 4C 89 48 20 53 57 48 81 EC", &v_Script_PrintFunc_Client, Script_PrintFunc_Client);
DECLARE_HOOK(SquirrelVM_Script_PrintFunc_UI, "launcher.dll + 0x256D0 : 48 8B C4 48 89 50 10 4C 89 40 18 4C 89 48 20 53 57 48 81 EC", &v_Script_PrintFunc_UI, Script_PrintFunc_UI);
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(SquirrelVM_SQVM_ShouldErrorBeFatal, "launcher.dll + 0x3FFF0 : 48 8B 05 B9 9C 0A 00 4C 8B C1 44 8B 48 64 33 C0 41 83 F9 FF", &v_SQVM_ShouldErrorBeFatal, SQVM_ShouldErrorBeFatal);
