#ifndef IVSCRIPT_H
#define IVSCRIPT_H
#include "vscript/languages/squirrel_re/include/squirrel.h"
#include "tier1/utlvector.h"
#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "appframework/IAppSystem.h"

#define VSCRIPT_INTERFACE_VERSION "VScriptManager009"

//---------------------------------------------------------
// Location of the scripts.
#define GAME_SCRIPT_PATH "scripts/vscripts/"
#define GAME_SCRIPT_AUTORUN_DIR "autorun"
#define GAME_SCRIPT_ROOT_SERVER "vscript_server.nut"
#define GAME_SCRIPT_ROOT_CLIENT "vscript_client.nut"
#define GAME_SCRIPT_ROOT_UI "vscript_ui.nut"

DECLARE_POINTER_HANDLE(HSCRIPT);
#define INVALID_HSCRIPT ((HSCRIPT)-1)

typedef int ScriptDataType_t;
typedef void* ScriptFunctionBindingStorageType_t;

//---------------------------------------------------------

enum ScriptStatus_t
{
	SCRIPT_ERROR = -1,
	SCRIPT_DONE,
	SCRIPT_RUNNING,
};
enum ScriptLanguage_t
{
	SL_NONE,
	SL_GAMEMONKEY,
	SL_SQUIRREL, // The only language accepted by this native manager.
	SL_LUA,
	SL_PYTHON,

	SL_DEFAULT = SL_SQUIRREL
};
enum class SQCONTEXT : int;

class IScriptVM;

// Source's IAppSystem-derived manager, with TFO's context/time arguments and
// active-execution accessor. It has no virtual destructor.
class IScriptManager : public IAppSystem
{
public:
	virtual IScriptVM* CreateVM(ScriptLanguage_t language, SQCONTEXT context, float flInitialTime) = 0;
	virtual void DestroyVM(IScriptVM* pVM) = 0;
	virtual IScriptVM* GetCurrentVM() = 0;
};

//---------------------------------------------------------

enum class ScriptFieldType_t : int16
{
	FIELD_VOID = 0,
	FIELD_FLOAT = 1,
	FIELD_VECTOR = 3,
	FIELD_INTEGER = 5,
	FIELD_BOOLEAN = 7,
	FIELD_CHARACTER = 9,

	FIELD_TYPEUNKNOWN = 32, // Return type of a binding before its type gets deduced.
	FIELD_CSTRING = 33,
	FIELD_HSCRIPT = 34,
	FIELD_VARIANT = 35,     // Parameters only.
	FIELD_SQUIRRELVM = 36,  // The single argument of a raw script function: the calling VM.
};

inline const char* ScriptFieldTypeName(const ScriptFieldType_t eType)
{
	switch (eType)
	{
	case ScriptFieldType_t::FIELD_VOID:	return "void";
	case ScriptFieldType_t::FIELD_FLOAT:	return "float";
	case ScriptFieldType_t::FIELD_CSTRING:	return "string";
	case ScriptFieldType_t::FIELD_VECTOR:	return "Vector";
	case ScriptFieldType_t::FIELD_INTEGER:	return "int";
	case ScriptFieldType_t::FIELD_BOOLEAN:	return "bool";
	case ScriptFieldType_t::FIELD_CHARACTER: return "char";
	case ScriptFieldType_t::FIELD_HSCRIPT:	return "handle";
	case ScriptFieldType_t::FIELD_VARIANT:	return "variant";
	default: return "<unknown>";
	}
}

//---------------------------------------------------------

struct ScriptFuncDescriptor_t
{
	void Init(const SQChar* scriptName, const SQChar* nativeName,
		const SQChar* description, const SQChar* returnType,
		const SQChar* parameters)
	{
		m_ScriptName = scriptName;
		m_NativeName = nativeName;
		m_Description = description;
		m_ReturnType = returnType;
		m_Parameters = parameters;
	}

	const SQChar* m_ScriptName;
	const SQChar* m_NativeName;
	const SQChar* m_Description;
	const SQChar* m_ReturnType;
	const SQChar* m_Parameters;
};

//---------------------------------------------------------

struct ScriptVariant_t;
typedef void* (*ScriptBindingFunc_t)(void* pFunction, void* pContext, ScriptVariant_t* pArguments, int nArguments, ScriptVariant_t* pReturn);

enum ScriptFuncBindingFlags_t
{
	SF_MEMBER_FUNC = 0x01, // The function is called on the native object of a script instance.

	// The function takes care of the script stack itself: the VM checks the
	// arguments against m_pszTypeMask and m_nParamsCheck and passes the VM
	// as the only argument; the integer in the return variant is what the
	// native closure returns to the VM (number of values pushed, or
	// SQ_ERROR).
	SF_RAW_FUNC = 0x02,
};

struct ScriptFunctionBinding_t
{
	const char* m_pszScriptName;       //0x0000
	const char* m_pszFunction;         //0x0008 name of the native function, not read by the VM
	const char* m_pszDescription;      //0x0010 a leading '@' keeps the function out of the script documentation

	const char* m_pszTypeMask;         //0x0018 SF_RAW_FUNC: squirrel type mask, 'this' first
	int m_nParamsCheck;                //0x0020 SF_RAW_FUNC: argument count with 'this', negative for "at least"

	const char* m_pszReturnTypeText;   //0x0028 documentation only
	const char* m_pszParametersText;   //0x0030 documentation only

	ScriptDataType_t m_ReturnType;     //0x0038
	CUtlVector<ScriptDataType_t> m_Parameters; //0x0040

	ScriptBindingFunc_t m_pfnBinding;  //0x0060
	ScriptFunctionBindingStorageType_t m_pFunction; //0x0068
	unsigned int m_flags;              //0x0070
};
static_assert(offsetof(ScriptFunctionBinding_t, m_pszTypeMask) == 0x18);
static_assert(offsetof(ScriptFunctionBinding_t, m_ReturnType) == 0x38);
static_assert(offsetof(ScriptFunctionBinding_t, m_Parameters) == 0x40);
static_assert(offsetof(ScriptFunctionBinding_t, m_pfnBinding) == 0x60);
static_assert(offsetof(ScriptFunctionBinding_t, m_flags) == 0x70);
static_assert(sizeof(ScriptFunctionBinding_t) == 0x78);

//---------------------------------------------------------

struct ScriptVariant_t
{
	enum SVFlags_t
	{
		SV_FREE = 0x01,
		SV_PERSIST = 0x02,
	};


	ScriptVariant_t() : m_hScript(nullptr), m_type(ScriptFieldType_t::FIELD_VOID), m_flags(0) {};
	ScriptVariant_t(int val) : m_hScript(nullptr), m_type(ScriptFieldType_t::FIELD_INTEGER), m_flags(0) { m_int = val; }
	ScriptVariant_t(float val) : m_hScript(nullptr), m_type(ScriptFieldType_t::FIELD_FLOAT), m_flags(0) { m_float = val; }
	ScriptVariant_t(char val) : m_hScript(nullptr), m_type(ScriptFieldType_t::FIELD_CHARACTER), m_flags(0) { m_char = val; }
	ScriptVariant_t(bool val) : m_hScript(nullptr), m_type(ScriptFieldType_t::FIELD_BOOLEAN), m_flags(0) { m_bool = val; }
	ScriptVariant_t(HSCRIPT val) : m_hScript(val), m_type(ScriptFieldType_t::FIELD_HSCRIPT), m_flags(0) {}

	ScriptVariant_t(const SQVector3D& val) : m_pVector(&val), m_type(ScriptFieldType_t::FIELD_VECTOR), m_flags(0) {};
	ScriptVariant_t(const SQVector3D* val) : m_pVector(val), m_type(ScriptFieldType_t::FIELD_VECTOR), m_flags(0) {};
	ScriptVariant_t(const char* val) : m_pszString(val), m_type(ScriptFieldType_t::FIELD_CSTRING), m_flags(0) {}

	bool IsNull() const { return (m_type == ScriptFieldType_t::FIELD_VOID); }

	operator int() const { Assert(m_type == ScriptFieldType_t::FIELD_INTEGER);	return m_int; }
	operator int64() const { Assert(m_type == ScriptFieldType_t::FIELD_INTEGER); return static_cast<int64>(m_int); }
	operator float() const { Assert(m_type == ScriptFieldType_t::FIELD_FLOAT);	return m_float; }
	operator const char* () const { Assert(m_type == ScriptFieldType_t::FIELD_CSTRING); return (m_pszString) ? m_pszString : ""; }
	operator const SQVector3D& () const { Assert(m_type == ScriptFieldType_t::FIELD_VECTOR); return *m_pVector; }
	operator char() const { Assert(m_type == ScriptFieldType_t::FIELD_CHARACTER); return m_char; }
	operator bool() const { Assert(m_type == ScriptFieldType_t::FIELD_BOOLEAN); return m_bool; }
	operator HSCRIPT() const { Assert(m_type == ScriptFieldType_t::FIELD_HSCRIPT);	return m_hScript; }


	void operator=(const int i) { m_type = ScriptFieldType_t::FIELD_INTEGER; m_int = i; }
	void operator=(const float f) { m_type = ScriptFieldType_t::FIELD_FLOAT; m_float = f; }
	void operator=(const SQVector3D& vec) { m_type = ScriptFieldType_t::FIELD_VECTOR; m_pVector = &vec; }
	void operator=(const SQVector3D* const vec) { m_type = ScriptFieldType_t::FIELD_VECTOR; m_pVector = vec; }
	void operator=(const char* const psz) { m_type = ScriptFieldType_t::FIELD_CSTRING; m_pszString = psz; }
	void operator=(const char c) { m_type = ScriptFieldType_t::FIELD_CHARACTER; m_char = c; }
	void operator=(const bool b) { m_type = ScriptFieldType_t::FIELD_BOOLEAN; m_bool = b; }
	void operator=(HSCRIPT h) { m_type = ScriptFieldType_t::FIELD_HSCRIPT; m_hScript = h; }


	template <typename T>
	T Get() const
	{
		T value;
		AssignTo(&value);
		return value;
	}

	bool AssignTo(float* const pDest) const
	{
		switch (m_type)
		{
		case ScriptFieldType_t::FIELD_VOID:		*pDest = 0; return false;
		case ScriptFieldType_t::FIELD_INTEGER:	*pDest = static_cast<float>(m_int); return true;
		case ScriptFieldType_t::FIELD_FLOAT:		*pDest = m_float; return true;
		case ScriptFieldType_t::FIELD_BOOLEAN:		*pDest = static_cast<float>(m_bool); return true;
		default:
			DevMsg(eDLL_T::ENGINE, "No conversion from %s to float now\n", ScriptFieldTypeName(m_type));
			return false;
		}
	}

	bool AssignTo(int* const pDest) const
	{
		switch (m_type)
		{
		case ScriptFieldType_t::FIELD_VOID:		*pDest = 0; return false;
		case ScriptFieldType_t::FIELD_INTEGER:	*pDest = m_int; return true;
		case ScriptFieldType_t::FIELD_FLOAT:		*pDest = static_cast<int>(m_float); return true;
		case ScriptFieldType_t::FIELD_BOOLEAN:		*pDest = m_bool; return true;
		default:
			DevMsg(eDLL_T::ENGINE, "No conversion from %s to int now\n", ScriptFieldTypeName(m_type));
			return false;
		}
	}

	bool AssignTo(bool* const pDest) const
	{
		switch (m_type)
		{
		case ScriptFieldType_t::FIELD_VOID:		*pDest = 0; return false;
		case ScriptFieldType_t::FIELD_INTEGER:	*pDest = m_int; return true;
		case ScriptFieldType_t::FIELD_FLOAT:		*pDest = m_float; return true;
		case ScriptFieldType_t::FIELD_BOOLEAN:		*pDest = m_bool; return true;
		default:
			DevMsg(eDLL_T::ENGINE, "No conversion from %s to bool now\n", ScriptFieldTypeName(m_type));
			return false;
		}
	}

	bool AssignTo(char** pDest) const
	{
		DevMsg(eDLL_T::ENGINE, "No free conversion of string or vector script variant right now\n");
		// If want to support this, probably need to malloc string and require free on other side [3/24/2008 tom]
		*pDest = const_cast<char*>("");
		return false;
	}


	union
	{
		int				m_int;
		float			m_float;
		const char* m_pszString;
		char			m_char;
		bool			m_bool;
		HSCRIPT         m_hScript;
		const SQVector3D* m_pVector;
		HSQUIRRELVM m_hVM;
	};

	ScriptFieldType_t m_type;
	int16				m_flags;
};
static_assert(sizeof(ScriptVariant_t) == 0x10);
static_assert(offsetof(ScriptVariant_t, m_type) == 0x8);
static_assert(offsetof(ScriptVariant_t, m_flags) == 0xA);
//---------------------------------------------------------

class IScriptInstanceHelper
{
public:
	// Maps the pointer stored for a script instance to the native object.
	virtual void* GetProxied(void* p) = 0;
	virtual bool ToString(void* p, char* pBuf, int bufSize) = 0;
};

struct ScriptClassDesc_t
{
	const char* m_pszScriptName;       //0x0000
	const char* m_pszClassname;        //0x0008
	const char* m_pszDescription;      //0x0010
	ScriptClassDesc_t* m_pBaseDesc;    //0x0018
	CUtlVector<ScriptFunctionBinding_t> m_FunctionBindings; //0x0020
	IScriptInstanceHelper* pHelper;    //0x0040
	ScriptClassDesc_t* m_pNextDesc;    //0x0048 the game DLLs chain all their descriptions here
};
static_assert(offsetof(ScriptClassDesc_t, m_pBaseDesc) == 0x18);
static_assert(offsetof(ScriptClassDesc_t, pHelper) == 0x40);
static_assert(offsetof(ScriptClassDesc_t, m_pNextDesc) == 0x48);

// What the user pointer of a script instance of a native class points at.
struct ScriptInstanceContext_t
{
	void* m_pInstance;          //0x0000 null once the native object is gone
	ScriptClassDesc_t* m_pDesc; //0x0008
	SQObject m_UniqueId;        //0x0010
};
static_assert(sizeof(ScriptInstanceContext_t) == 0x20);

// Source callback contract. TFO retains these slots but their native setters
// do nothing; its actual output/error routing is owned by the Squirrel VM.
enum ScriptErrorLevel_t
{
	SCRIPT_LEVEL_WARNING = 0,
	SCRIPT_LEVEL_ERROR
};
using ScriptOutputFunc_t = void (*)(const char* pszText);
using ScriptErrorFunc_t = bool (*)(ScriptErrorLevel_t level, const char* pszText);

class CUtlBuffer;
using ScriptThreadTickCallback_t = void (*)(IScriptVM* pVM);
using ScriptServerSignalCallback_t = bool (*)(const SQObject* pObject, const char* pszSignal);
using ScriptInstanceIsValidCallback_t = bool (*)(void* pInstance);

// Indices into CSquirrelVM's native interned-name array, in constructor order.
enum class ScriptName_t : int
{
	ACTIVATOR,
	BLOCKED_BY,
	BLOCKING,
	CALLER,
	CALLSTACK,
	END_SIGNALS,
	FILE,
	FUNCTION,
	INFLICTOR,
	LINE,
	NAME,
	OBJECT,
	ON_DAMAGED,
	ON_DEATH,
	ON_DESTROY,
	ON_END,
	ON_PRIMARY_ATTACK,
	RESUME_TIME,
	SELF,
	SIGNAL,
	SOURCE_CALLSTACK,
	THREAD,
	WAIT_FLAGS,
	WAIT_SIGNALS,
	VALUE,
	COUNT
};
constexpr size_t SCRIPT_NAME_COUNT = static_cast<size_t>(ScriptName_t::COUNT);

struct ScriptSignalEntry_t
{
	ScriptName_t name;
	ScriptVariant_t value;
};
static_assert(offsetof(ScriptSignalEntry_t, value) == 0x8);
static_assert(sizeof(ScriptSignalEntry_t) == 0x18);

#ifdef RegisterClass
#undef RegisterClass
#endif

// Source-derived interface in TFO native order; no virtual destructor.
// Native virtual names are deliberately unique: MSVC groups virtual overloads
// and would silently reorder a verbatim copy of Source's overload declarations.
class IScriptVM
{
public:
	virtual bool Init(SQCONTEXT context, float flInitialTime) = 0; // 0: launcher+0x1FE40
	virtual void Shutdown() = 0; // 1: launcher+0x208D0
	virtual int GetScriptId() = 0; // 2: launcher+0x1FCE0
	virtual size_t GetMemoryUsage() = 0; // 3: launcher+0x1FD00
	virtual void SetDebuggerAutoLaunch(bool bEnable) = 0; // 4: launcher+0x1FD10
	virtual bool GetDebuggerAutoLaunch() = 0; // 5: launcher+0x1FD20
	virtual SQCONTEXT GetContext() = 0; // 6: launcher+0x1FCF0
	virtual bool ConnectDebugger() = 0; // 7: launcher+0x20B60
	virtual void DisconnectDebugger() = 0; // 8: launcher+0x20CD0
	virtual bool IsDebuggerConnected() = 0; // 9: launcher+0x20D50
	virtual void CollectDiagnosticPrints() = 0; // 10: launcher+0x20D60
	virtual void AddDiagnosticPrint(const char* pszText) = 0; // 11: launcher+0x20DC0
	virtual ScriptLanguage_t GetLanguage() = 0; // 12: launcher+0x20AE0
	virtual const char* GetLanguageName() = 0; // 13: launcher+0x20AF0
	virtual void AddSearchPath(const char* pszSearchPath) = 0; // 14: launcher+0x20B00
	virtual HSQUIRRELVM GetSquirrelVM() = 0; // 15: launcher+0x20B10
	virtual void SetThreadCallbacks(ScriptThreadTickCallback_t pTick, ScriptServerSignalCallback_t pSignal, ScriptInstanceIsValidCallback_t pIsValid) = 0; // 16: launcher+0x20AB0
	virtual void RunThreadCallback() = 0; // 17: launcher+0x20AD0
	virtual bool Frame(float flSimTime, float flThreadTime, int nTick) = 0; // 18: launcher+0x207E0
	virtual void SetThreadTime(float flTime) = 0; // 19: launcher+0x20870
	virtual int GetTick() = 0; // 20: launcher+0x207D0
	virtual ScriptStatus_t Run(const char* pszCode, const char* pszSourceName, bool bWait) = 0; // 21: launcher+0x212D0
	virtual ScriptStatus_t RunFile(const char* pszPath, const char* pszSourceName, bool bWait) = 0; // 22: launcher+0x21050
	virtual HSCRIPT CompileScriptFile(const char* pszPath, const char* pszSourceName) = 0; // 23: launcher+0x21570
	virtual HSCRIPT CompileScript(const char* pszCode, const char* pszSourceName) = 0; // 24: launcher+0x21670
	virtual void ReleaseScript(HSCRIPT hScript) = 0; // 25: launcher+0x217A0
	virtual ScriptStatus_t RunCompiledScript(HSCRIPT hScript, HSCRIPT hScope, bool bWait) = 0; // 26: launcher+0x21810
	virtual ScriptStatus_t RunCompiledScriptRoot(HSCRIPT hScript, bool bWait) = 0; // 27: launcher+0x21840
	virtual HSCRIPT CreateScope(const char* pszName, HSCRIPT hParent) = 0; // 28: launcher+0x21870
	virtual void ReleaseScope(HSCRIPT hScope) = 0; // 29: launcher+0x21CC0
	virtual void RunThreadsFrame(float flTime) = 0; // 30: launcher+0x22090
	virtual HSCRIPT LookupFunction(const char* pszName, HSCRIPT hScope) = 0; // 31: launcher+0x223F0
	virtual HSCRIPT LookupClassFunction(const char* pszClassName, const char* pszFunctionName) = 0; // 32: launcher+0x22400
	virtual void ReleaseFunction(HSCRIPT hFunction) = 0; // 33: launcher+0x22410
	virtual ScriptStatus_t ExecuteFunction(HSCRIPT hFunction, const ScriptVariant_t* pArgs, int nArgs, ScriptVariant_t* pReturn, HSCRIPT hScope, bool bWait) = 0; // 34: launcher+0x22570
	virtual void RegisterFunction(ScriptFunctionBinding_t* pBinding) = 0; // 35: launcher+0x22900
	virtual bool RegisterClass(ScriptClassDesc_t* pDesc) = 0; // 36: launcher+0x229D0
	virtual void SetInstanceClassForValidityCheck(ScriptClassDesc_t* pDesc) = 0; // 37: launcher+0x22DD0
	virtual HSCRIPT RegisterInstance(ScriptClassDesc_t* pDesc, void* pInstance) = 0; // 38: launcher+0x230C0
	virtual void SetInstanceUniqeId(HSCRIPT hInstance, const char* pszId) = 0; // 39: launcher+0x23360
	virtual void RemoveInstance(HSCRIPT hInstance) = 0; // 40: launcher+0x23430
	virtual void InvalidateInstance(HSCRIPT hInstance) = 0; // 41: launcher+0x234C0
	virtual void SetInstanceValue(HSCRIPT hInstance, void* pInstance) = 0; // 42: launcher+0x234D0
	virtual void* GetInstanceValue(HSCRIPT hInstance, ScriptClassDesc_t* pExpectedType) = 0; // 43: launcher+0x234E0
	virtual bool GenerateUniqueKey(const char* pszRoot, char* pBuffer, int nBufferSize) = 0; // 44: launcher+0x23550
	virtual bool ValueExists(HSCRIPT hScope, const char* pszKey) = 0; // 45: launcher+0x23610
	virtual void CreateArray(ScriptVariant_t& value) = 0; // 46: launcher+0x24250
	virtual void CreateArrayTransient(ScriptVariant_t& value) = 0; // 47: launcher+0x24260
	virtual bool ArrayAppend(HSCRIPT hArray, const ScriptVariant_t& value) = 0; // 48: launcher+0x23A00
	virtual bool ArrayAppendString(HSCRIPT hArray, const char* pszValue) = 0; // 49: launcher+0x238D0
	virtual bool GetArrayValue(HSCRIPT hScope, int nIndex, ScriptVariant_t* pValue) = 0; // 50: launcher+0x23B20
	virtual bool SetArrayValue(HSCRIPT hScope, int nIndex, const ScriptVariant_t& value) = 0; // 51: launcher+0x23E80
	virtual bool SetValue(HSCRIPT hScope, const char* pszKey, const ScriptVariant_t& value) = 0; // 52: launcher+0x237B0
	virtual bool SetValueString(HSCRIPT hScope, const char* pszKey, const char* pszValue) = 0; // 53: launcher+0x236E0
	virtual void CreateTable(ScriptVariant_t& value) = 0; // 54: launcher+0x244C0
	virtual void CreateTableTransient(ScriptVariant_t& value) = 0; // 55: launcher+0x244D0
	virtual int GetNumTableEntries(HSCRIPT hScope) = 0; // 56: launcher+0x24BC0
	virtual int GetKeyValue(HSCRIPT hScope, int nIterator, ScriptVariant_t* pKey, ScriptVariant_t* pValue) = 0; // 57: launcher+0x24D30
	virtual bool GetValue(HSCRIPT hScope, const char* pszKey, ScriptVariant_t* pValue) = 0; // 58: launcher+0x24D40
	virtual void ReleaseValue(ScriptVariant_t& value) = 0; // 59: launcher+0x24EF0
	virtual bool ClearValue(HSCRIPT hScope, const char* pszKey) = 0; // 60: launcher+0x24DD0
	virtual bool ReadTableFromFile(ScriptVariant_t& table, const char* pszFile, const char* pszPathId) = 0; // 61: launcher+0x24920
	virtual bool WriteTableToFile(const ScriptVariant_t& table, const char* pszFile, const char* pszPathId) = 0; // 62: launcher+0x24AF0
	virtual bool DeserializeTable(ScriptVariant_t& table, CUtlBuffer* pBuffer, bool bUseStateObjectMap) = 0; // 63: launcher+0x24740
	virtual bool SerializeTable(const ScriptVariant_t& table, CUtlBuffer* pBuffer, bool bUseStateObjectMap, int nUnused) = 0; // 64: launcher+0x24A10
	virtual void AddGameCodeVariable(const ScriptVariant_t& value) = 0; // 65: launcher+0x244E0
	virtual void RemoveGameCodeVariable(const ScriptVariant_t& value) = 0; // 66: launcher+0x24560
	virtual void RegisterConstant(const char* pszName, SQInteger nValue) = 0; // 67: launcher+0x245E0
	virtual void WriteState(CUtlBuffer* pBuffer) = 0; // 68: launcher+0x25210
	virtual bool ReadState(CUtlBuffer* pBuffer) = 0; // 69: launcher+0x25330
	virtual void RemoveOrphanInstances() = 0; // 70: launcher+0x254C0
	virtual void DumpState() = 0; // 71: launcher+0x25070
	virtual int DumpStateToFile(const char* pszFile) = 0; // 72: launcher+0x25110
	virtual void SetOutputCallback(ScriptOutputFunc_t pCallback) = 0; // 73: launcher+0x254D0
	virtual void SetErrorCallback(ScriptErrorFunc_t pCallback) = 0; // 74: launcher+0x254E0
	virtual bool RaiseException(const char* pszText) = 0; // 75: launcher+0x24F60
	virtual bool HasPendingException() = 0; // 76: launcher+0x22480
	virtual void GetCallStack(char* pBuffer, size_t nBufferSize, size_t nMaxFrames) = 0; // 77: launcher+0x22490
	virtual bool SetErrorSuppression(bool bSuppress) = 0; // 78: launcher+0x25000
	virtual bool IsErrorSuppressionSupported() = 0; // 79: launcher+0x25010
	virtual bool IsExecutingScript() = 0; // 80: launcher+0x25020
	virtual void BeginExecution() = 0; // 81: launcher+0x25030
	virtual void EndExecution() = 0; // 82: launcher+0x25060
	virtual HSCRIPT ExecuteFunctionInThread(HSCRIPT hFunction, HSCRIPT hScope, HSCRIPT hArgument) = 0; // 83: launcher+0x27C50
	virtual void SignalWithData(HSCRIPT hTarget, ScriptName_t signal, HSCRIPT hActivator, const ScriptVariant_t& value, const ScriptSignalEntry_t* pEntries, int nEntries) = 0; // 84: launcher+0x27D60
	virtual void Signal(HSCRIPT hTarget, ScriptName_t signal) = 0; // 85: launcher+0x28370
	virtual void SignalByString(HSCRIPT hTarget, const char* pszSignal, HSCRIPT hActivator, HSCRIPT hCaller, const ScriptVariant_t& value) = 0; // 86: launcher+0x28440
	virtual bool AreObjectsEqual(HSCRIPT hLeft, HSCRIPT hRight) = 0; // 87: launcher+0x27880
	virtual HSCRIPT ReferenceObject(HSCRIPT hObject) = 0; // 88: launcher+0x278A0
	virtual void ReleaseObject(HSCRIPT hObject) = 0; // 89: launcher+0x27900
	virtual void SquirrelAddRef(HSQUIRRELVM vm, HSQOBJECT* pObject) = 0; // 90: launcher+0x28A10
	virtual SQRESULT SquirrelArrayAppend(HSQUIRRELVM vm, SQInteger idx) = 0; // 91: launcher+0x28A50
	virtual SQRESULT SquirrelGetNoError(HSQUIRRELVM vm, SQInteger idx) = 0; // 92: launcher+0x28A60
	virtual SQRESULT SquirrelGetBool(HSQUIRRELVM vm, SQInteger idx, SQBool* pValue) = 0; // 93: launcher+0x28A70
	virtual SQRESULT SquirrelGetFloat(HSQUIRRELVM vm, SQInteger idx, SQFloat* pValue) = 0; // 94: launcher+0x28AA0
	virtual SQRESULT SquirrelGetInteger(HSQUIRRELVM vm, SQInteger idx, SQInteger* pValue) = 0; // 95: launcher+0x28AF0
	virtual SQInteger SquirrelGetSize(HSQUIRRELVM vm, SQInteger idx) = 0; // 96: launcher+0x28B40
	virtual SQRESULT SquirrelGetStackObject(HSQUIRRELVM vm, SQInteger idx, HSQOBJECT* pObject) = 0; // 97: launcher+0x28BA0
	virtual SQRESULT SquirrelGetString(HSQUIRRELVM vm, SQInteger idx, const SQChar** pValue) = 0; // 98: launcher+0x28BD0
	virtual SQInteger SquirrelGetTop(HSQUIRRELVM vm) = 0; // 99: launcher+0x28BE0
	virtual SQObjectType SquirrelGetType(HSQUIRRELVM vm, SQInteger idx) = 0; // 100: launcher+0x28BF0
	virtual void SquirrelNewArray(HSQUIRRELVM vm, SQInteger size) = 0; // 101: launcher+0x28C20
	virtual SQRESULT SquirrelNewSlot(HSQUIRRELVM vm, SQInteger idx, SQBool bStatic) = 0; // 102: launcher+0x28C30
	virtual void SquirrelNewTable(HSQUIRRELVM vm) = 0; // 103: launcher+0x28C40
	virtual SQRESULT SquirrelNext(HSQUIRRELVM vm, SQInteger idx) = 0; // 104: launcher+0x28C50
	virtual void SquirrelPop(HSQUIRRELVM vm, SQInteger count) = 0; // 105: launcher+0x28C60
	virtual void SquirrelPopTop(HSQUIRRELVM vm) = 0; // 106: launcher+0x28C70
	virtual void SquirrelPush(HSQUIRRELVM vm, SQInteger idx) = 0; // 107: launcher+0x28CD0
	virtual void SquirrelPushBool(HSQUIRRELVM vm, SQBool value) = 0; // 108: launcher+0x28D40
	virtual void SquirrelPushString(HSQUIRRELVM vm, const SQChar* value, SQInteger length) = 0; // 109: launcher+0x28DB0
	virtual void SquirrelPushFloat(HSQUIRRELVM vm, SQFloat value) = 0; // 110: launcher+0x28DD0
	virtual void SquirrelPushInteger(HSQUIRRELVM vm, SQInteger value) = 0; // 111: launcher+0x28E40
	virtual void SquirrelPushNull(HSQUIRRELVM vm) = 0; // 112: launcher+0x28EB0
	virtual void SquirrelPushObject(HSQUIRRELVM vm, const HSQOBJECT& value) = 0; // 113: launcher+0x28F10
	virtual void SquirrelPushRootTable(HSQUIRRELVM vm) = 0; // 114: launcher+0x28FB0
	virtual SQBool SquirrelRelease(HSQUIRRELVM vm, HSQOBJECT* pObject) = 0; // 115: launcher+0x29000
	virtual void SquirrelResetObject(HSQOBJECT* pObject) = 0; // 116: launcher+0x29030
	virtual SQBool SquirrelToBool(const HSQOBJECT& value) = 0; // 117: launcher+0x29040
	virtual void SquirrelToString(HSQUIRRELVM vm, SQInteger idx) = 0; // 118: launcher+0x29050
	virtual SQVector3D* SquirrelGetVector(HSQUIRRELVM vm, SQInteger idx) = 0; // 119: launcher+0x29060
	virtual void SquirrelPushVector(HSQUIRRELVM vm, const SQVector3D* pVector, bool bCopy) = 0; // 120: launcher+0x29070
	virtual bool SquirrelIsIdle(HSQUIRRELVM vm) = 0; // 121: launcher+0x29090
};
static_assert(sizeof(IScriptVM) == sizeof(void*));

#endif // IVSCRIPT_H
