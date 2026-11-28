//========== Copyright © 2008, Valve Corporation, All rights reserved. ========
//
// Purpose:
//
//=============================================================================

#ifndef VSQUIRREL_H
#define VSQUIRREL_H

#if defined( _WIN32 )
#pragma once
#endif

#include "tier0/platform.h"
#include "vscript/languages/squirrel_re/include/squirrel.h"
#include "vscript/languages/squirrel_re/include/sqstate.h"
#include "vscript/languages/squirrel_re/include/sqvm.h"
#include "vscript/ivscript.h"

class IConVar;
class ConVar;
struct SQClass;
struct SquirrelDebugger;

constexpr size_t SQUIRRELVM_OBJECT_SIZE = 0x348;

// Native container layouts, not the ABI of the current Source templates. TFO
// widens the allocator counts to 64 bits but hashes the low 32 bits of class
// descriptor pointers. Names are recovered from their Source container roles.
struct SquirrelClassMapNode_t
{
	uint32 descriptorKey;
	SQClass* pClass;
	SquirrelClassMapNode_t* pPrevious;
	SquirrelClassMapNode_t* pNext;
};
struct SquirrelClassMapBlock_t
{
	SquirrelClassMapBlock_t* pNext;
	int64 nElements;
	// The allocation's nodes immediately follow this header.
};
struct SquirrelClassMapList_t
{
	SquirrelClassMapBlock_t* pBlocks;
	int64 nAllocationCount;
	int64 nGrowSize;
	SquirrelClassMapNode_t* pHead;
	SquirrelClassMapNode_t* pTail;
	SquirrelClassMapNode_t* pFirstFree;
	int64 nElementCount;
	int64 nAllocated;
	SquirrelClassMapBlock_t* pLastAllocationBlock;
	int64 nLastAllocationIndex;
	SquirrelClassMapNode_t* pDebugElements;
};
struct SquirrelClassMap_t
{
	uint32 bucketMask;
	CUtlVector<SquirrelClassMapNode_t*> buckets;
	SquirrelClassMapList_t nodes;
};
struct SquirrelStateObjectEntry_t
{
	uint64 originalId;
	void* pRestoredObject;
};
struct SquirrelStateObjectNode_t
{
	uint16 left;
	uint16 right;
	uint16 parent;
	uint16 tag;
	SquirrelStateObjectEntry_t value;
};
struct SquirrelStateObjectMap_t
{
	bool (*pLess)(const SquirrelStateObjectEntry_t&, const SquirrelStateObjectEntry_t&);
	SquirrelStateObjectNode_t* pMemory;
	int64 nAllocationCount;
	int64 nGrowSize;
	uint16 root;
	uint16 nElements;
	uint16 firstFree;
	uint16 lastAllocated;
	SquirrelStateObjectNode_t* pDebugElements;
};
struct SquirrelDeveloperConVarRef_t
{
	IConVar* pInterface;
	ConVar* pConVar;
};
struct SquirrelLineDebugHook_t
{
	bool bEnabled;
	SquirrelDebugger* pContext;
	void (*pCallback)(SquirrelDebugger*, HSQUIRRELVM, int nEvent, const char* pszSource, int nLine);
};
struct SquirrelErrorDebugHook_t
{
	bool bEnabled;
	SquirrelDebugger* pContext;
	void (*pCallback)(SquirrelDebugger*, HSQUIRRELVM, const char* pszError);
};
static_assert(sizeof(SquirrelClassMapNode_t) == 0x20);
static_assert(offsetof(SquirrelClassMapNode_t, pClass) == 0x8);
static_assert(sizeof(SquirrelClassMapBlock_t) == 0x10);
static_assert(sizeof(SquirrelClassMapList_t) == 0x58);
static_assert(offsetof(SquirrelClassMapList_t, pHead) == 0x18);
static_assert(offsetof(SquirrelClassMapList_t, pLastAllocationBlock) == 0x40);
static_assert(sizeof(SquirrelClassMap_t) == 0x80);
static_assert(offsetof(SquirrelClassMap_t, buckets) == 0x8);
static_assert(offsetof(SquirrelClassMap_t, nodes) == 0x28);
static_assert(sizeof(SquirrelStateObjectEntry_t) == 0x10);
static_assert(sizeof(SquirrelStateObjectNode_t) == 0x18);
static_assert(sizeof(SquirrelStateObjectMap_t) == 0x30);
static_assert(offsetof(SquirrelStateObjectMap_t, root) == 0x20);
static_assert(offsetof(SquirrelStateObjectMap_t, pDebugElements) == 0x28);
static_assert(sizeof(SquirrelDeveloperConVarRef_t) == 0x10);
static_assert(sizeof(SquirrelLineDebugHook_t) == 0x18);
static_assert(sizeof(SquirrelErrorDebugHook_t) == 0x18);

// Native-owned implementation of IScriptVM, launcher+0xBDD58 (122 slots).
// Source SDK supplies the public semantic baseline, not this private class.
// Overrides deliberately have no SDK bodies: calls dispatch through the native
// vtable. Do not mark this class final or instantiate/delete it in SDK code.
// All virtual names are unique: MSVC groups virtual overloads in the vtable.
class CSquirrelVM : public IScriptVM
{
public:
	CSquirrelVM() = delete;
	CSquirrelVM(const CSquirrelVM&) = delete;
	CSquirrelVM(CSquirrelVM&&) = delete;
	CSquirrelVM& operator=(const CSquirrelVM&) = delete;
	CSquirrelVM& operator=(CSquirrelVM&&) = delete;
	~CSquirrelVM() = delete;

	bool Init(SQCONTEXT context, float flInitialTime) override; // 0, 0x1FE40
	void Shutdown() override; // 1, 0x208D0
	int GetScriptId() override; // 2, 0x1FCE0
	size_t GetMemoryUsage() override; // 3, 0x1FD00
	void SetDebuggerAutoLaunch(bool bEnable) override; // 4, 0x1FD10
	bool GetDebuggerAutoLaunch() override; // 5, 0x1FD20
	SQCONTEXT GetContext() override; // 6, 0x1FCF0
	bool ConnectDebugger() override; // 7, 0x20B60
	void DisconnectDebugger() override; // 8, 0x20CD0
	bool IsDebuggerConnected() override; // 9, 0x20D50
	void CollectDiagnosticPrints() override; // 10, local diagnostic-ring snapshot, 0x20D60
	void AddDiagnosticPrint(const char* pszText) override; // 11, 0x20DC0
	ScriptLanguage_t GetLanguage() override; // 12, 0x20AE0
	const char* GetLanguageName() override; // 13, 0x20AF0
	void AddSearchPath(const char* pszSearchPath) override; // 14, native no-op 0x20B00
	HSQUIRRELVM GetSquirrelVM() override; // 15, 0x20B10
	void SetThreadCallbacks(ScriptThreadTickCallback_t pTick, ScriptServerSignalCallback_t pSignal, ScriptInstanceIsValidCallback_t pIsValid) override; // 16, 0x20AB0
	void RunThreadCallback() override; // 17, 0x20AD0
	bool Frame(float flSimTime, float flThreadTime, int nTick) override; // 18, 0x207E0
	void SetThreadTime(float flTime) override; // 19, 0x20870
	int GetTick() override; // 20, 0x207D0
	ScriptStatus_t Run(const char* pszCode, const char* pszSourceName, bool bWait) override; // 21, 0x212D0
	ScriptStatus_t RunFile(const char* pszPath, const char* pszSourceName, bool bWait) override; // 22, 0x21050
	HSCRIPT CompileScriptFile(const char* pszPath, const char* pszSourceName) override; // 23, 0x21570
	HSCRIPT CompileScript(const char* pszCode, const char* pszSourceName) override; // 24, 0x21670
	void ReleaseScript(HSCRIPT hScript) override; // 25, 0x217A0
	ScriptStatus_t RunCompiledScript(HSCRIPT hScript, HSCRIPT hScope, bool bWait) override; // 26, 0x21810
	ScriptStatus_t RunCompiledScriptRoot(HSCRIPT hScript, bool bWait) override; // 27, 0x21840
	HSCRIPT CreateScope(const char* pszName, HSCRIPT hParent) override; // 28, 0x21870
	void ReleaseScope(HSCRIPT hScope) override; // 29, 0x21CC0
	void RunThreadsFrame(float flTime) override; // 30, 0x22090
	HSCRIPT LookupFunction(const char* pszName, HSCRIPT hScope) override; // 31, 0x223F0
	HSCRIPT LookupClassFunction(const char* pszClassName, const char* pszFunctionName) override; // 32, 0x22400
	void ReleaseFunction(HSCRIPT hFunction) override; // 33, 0x22410
	ScriptStatus_t ExecuteFunction(HSCRIPT hFunction, const ScriptVariant_t* pArgs, int nArgs, ScriptVariant_t* pReturn, HSCRIPT hScope, bool bWait) override; // 34, 0x22570
	void RegisterFunction(ScriptFunctionBinding_t* pBinding) override; // 35, 0x22900
	bool RegisterClass(ScriptClassDesc_t* pDesc) override; // 36, 0x229D0
	void SetInstanceClassForValidityCheck(ScriptClassDesc_t* pDesc) override; // 37, 0x22DD0
	HSCRIPT RegisterInstance(ScriptClassDesc_t* pDesc, void* pInstance) override; // 38, 0x230C0
	void SetInstanceUniqeId(HSCRIPT hInstance, const char* pszId) override; // 39, Source spelling, 0x23360
	void RemoveInstance(HSCRIPT hInstance) override; // 40, 0x23430
	void InvalidateInstance(HSCRIPT hInstance) override; // 41, 0x234C0
	void SetInstanceValue(HSCRIPT hInstance, void* pInstance) override; // 42, 0x234D0
	void* GetInstanceValue(HSCRIPT hInstance, ScriptClassDesc_t* pExpectedType) override; // 43, 0x234E0
	bool GenerateUniqueKey(const char* pszRoot, char* pBuffer, int nBufferSize) override; // 44, 0x23550
	bool ValueExists(HSCRIPT hScope, const char* pszKey) override; // 45, 0x23610
	void CreateArray(ScriptVariant_t& value) override; // 46, 0x24250
	void CreateArrayTransient(ScriptVariant_t& value) override; // 47, 0x24260
	bool ArrayAppend(HSCRIPT hArray, const ScriptVariant_t& value) override; // 48, 0x23A00
	bool ArrayAppendString(HSCRIPT hArray, const char* pszValue) override; // 49, 0x238D0
	bool GetArrayValue(HSCRIPT hScope, int nIndex, ScriptVariant_t* pValue) override; // 50, 0x23B20
	bool SetArrayValue(HSCRIPT hScope, int nIndex, const ScriptVariant_t& value) override; // 51, 0x23E80
	bool SetValue(HSCRIPT hScope, const char* pszKey, const ScriptVariant_t& value) override; // 52, 0x237B0
	bool SetValueString(HSCRIPT hScope, const char* pszKey, const char* pszValue) override; // 53, 0x236E0
	void CreateTable(ScriptVariant_t& value) override; // 54, 0x244C0
	void CreateTableTransient(ScriptVariant_t& value) override; // 55, 0x244D0
	int GetNumTableEntries(HSCRIPT hScope) override; // 56, 0x24BC0
	int GetKeyValue(HSCRIPT hScope, int nIterator, ScriptVariant_t* pKey, ScriptVariant_t* pValue) override; // 57, native returns 0, 0x24D30
	bool GetValue(HSCRIPT hScope, const char* pszKey, ScriptVariant_t* pValue) override; // 58, 0x24D40
	void ReleaseValue(ScriptVariant_t& value) override; // 59, 0x24EF0
	bool ClearValue(HSCRIPT hScope, const char* pszKey) override; // 60, 0x24DD0
	bool ReadTableFromFile(ScriptVariant_t& table, const char* pszFile, const char* pszPathId) override; // 61, 0x24920
	bool WriteTableToFile(const ScriptVariant_t& table, const char* pszFile, const char* pszPathId) override; // 62, 0x24AF0
	bool DeserializeTable(ScriptVariant_t& table, CUtlBuffer* pBuffer, bool bUseStateObjectMap) override; // 63, 0x24740
	bool SerializeTable(const ScriptVariant_t& table, CUtlBuffer* pBuffer, bool bUseStateObjectMap, int nUnused) override; // 64, 0x24A10
	void AddGameCodeVariable(const ScriptVariant_t& value) override; // 65, 0x244E0
	void RemoveGameCodeVariable(const ScriptVariant_t& value) override; // 66, 0x24560
	void RegisterConstant(const char* pszName, SQInteger nValue) override; // 67, 0x245E0
	void WriteState(CUtlBuffer* pBuffer) override; // 68, 0x25210
	bool ReadState(CUtlBuffer* pBuffer) override; // 69, 0x25330
	void RemoveOrphanInstances() override; // 70, native no-op 0x254C0
	void DumpState() override; // 71, 0x25070
	int DumpStateToFile(const char* pszFile) override; // 72, 0x25110
	void SetOutputCallback(ScriptOutputFunc_t pCallback) override; // 73, native no-op 0x254D0
	void SetErrorCallback(ScriptErrorFunc_t pCallback) override; // 74, native no-op 0x254E0
	bool RaiseException(const char* pszText) override; // 75, 0x24F60
	bool HasPendingException() override; // 76, 0x22480
	void GetCallStack(char* pBuffer, size_t nBufferSize, size_t nMaxFrames) override; // 77, 0x22490
	bool SetErrorSuppression(bool bSuppress) override; // 78, 0x25000
	bool IsErrorSuppressionSupported() override; // 79, 0x25010
	bool IsExecutingScript() override; // 80, 0x25020
	void BeginExecution() override; // 81, 0x25030
	void EndExecution() override; // 82, 0x25060
	HSCRIPT ExecuteFunctionInThread(HSCRIPT hFunction, HSCRIPT hScope, HSCRIPT hArgument) override; // 83, 0x27C50
	void SignalWithData(HSCRIPT hTarget, ScriptName_t signal, HSCRIPT hActivator, const ScriptVariant_t& value, const ScriptSignalEntry_t* pEntries, int nEntries) override; // 84, 0x27D60
	void Signal(HSCRIPT hTarget, ScriptName_t signal) override; // 85, 0x28370
	void SignalByString(HSCRIPT hTarget, const char* pszSignal, HSCRIPT hActivator, HSCRIPT hCaller, const ScriptVariant_t& value) override; // 86, 0x28440
	bool AreObjectsEqual(HSCRIPT hLeft, HSCRIPT hRight) override; // 87, 0x27880
	HSCRIPT ReferenceObject(HSCRIPT hObject) override; // 88, 0x278A0
	void ReleaseObject(HSCRIPT hObject) override; // 89, 0x27900
	void SquirrelAddRef(HSQUIRRELVM vm, HSQOBJECT* pObject) override; // 90, 0x28A10
	SQRESULT SquirrelArrayAppend(HSQUIRRELVM vm, SQInteger idx) override; // 91, 0x28A50
	SQRESULT SquirrelGetNoError(HSQUIRRELVM vm, SQInteger idx) override; // 92, 0x28A60
	SQRESULT SquirrelGetBool(HSQUIRRELVM vm, SQInteger idx, SQBool* pValue) override; // 93, 0x28A70
	SQRESULT SquirrelGetFloat(HSQUIRRELVM vm, SQInteger idx, SQFloat* pValue) override; // 94, 0x28AA0
	SQRESULT SquirrelGetInteger(HSQUIRRELVM vm, SQInteger idx, SQInteger* pValue) override; // 95, 0x28AF0
	SQInteger SquirrelGetSize(HSQUIRRELVM vm, SQInteger idx) override; // 96, 0x28B40
	SQRESULT SquirrelGetStackObject(HSQUIRRELVM vm, SQInteger idx, HSQOBJECT* pObject) override; // 97, 0x28BA0
	SQRESULT SquirrelGetString(HSQUIRRELVM vm, SQInteger idx, const SQChar** pValue) override; // 98, 0x28BD0
	SQInteger SquirrelGetTop(HSQUIRRELVM vm) override; // 99, 0x28BE0
	SQObjectType SquirrelGetType(HSQUIRRELVM vm, SQInteger idx) override; // 100, 0x28BF0
	void SquirrelNewArray(HSQUIRRELVM vm, SQInteger size) override; // 101, 0x28C20
	SQRESULT SquirrelNewSlot(HSQUIRRELVM vm, SQInteger idx, SQBool bStatic) override; // 102, 0x28C30
	void SquirrelNewTable(HSQUIRRELVM vm) override; // 103, 0x28C40
	SQRESULT SquirrelNext(HSQUIRRELVM vm, SQInteger idx) override; // 104, 0x28C50
	void SquirrelPop(HSQUIRRELVM vm, SQInteger count) override; // 105, 0x28C60
	void SquirrelPopTop(HSQUIRRELVM vm) override; // 106, 0x28C70
	void SquirrelPush(HSQUIRRELVM vm, SQInteger idx) override; // 107, 0x28CD0
	void SquirrelPushBool(HSQUIRRELVM vm, SQBool value) override; // 108, 0x28D40
	void SquirrelPushString(HSQUIRRELVM vm, const SQChar* value, SQInteger length) override; // 109, 0x28DB0
	void SquirrelPushFloat(HSQUIRRELVM vm, SQFloat value) override; // 110, 0x28DD0
	void SquirrelPushInteger(HSQUIRRELVM vm, SQInteger value) override; // 111, 0x28E40
	void SquirrelPushNull(HSQUIRRELVM vm) override; // 112, 0x28EB0
	void SquirrelPushObject(HSQUIRRELVM vm, const HSQOBJECT& value) override; // 113, 0x28F10
	void SquirrelPushRootTable(HSQUIRRELVM vm) override; // 114, 0x28FB0
	SQBool SquirrelRelease(HSQUIRRELVM vm, HSQOBJECT* pObject) override; // 115, 0x29000
	void SquirrelResetObject(HSQOBJECT* pObject) override; // 116, 0x29030
	SQBool SquirrelToBool(const HSQOBJECT& value) override; // 117, 0x29040
	void SquirrelToString(HSQUIRRELVM vm, SQInteger idx) override; // 118, 0x29050
	SQVector3D* SquirrelGetVector(HSQUIRRELVM vm, SQInteger idx) override; // 119, 0x29060
	void SquirrelPushVector(HSQUIRRELVM vm, const SQVector3D* pVector, bool bCopy) override; // 120, 0x29070
	bool SquirrelIsIdle(HSQUIRRELVM vm) override; // 121, 0x29090

	HSQUIRRELVM GetVM() const { return m_hVM; }
	SQCONTEXT GetContext() const { return m_iContext; }
	eDLL_T GetNativeContext() const { return SQVM_GetNativeLogContext(m_iContext); }
	bool Run(const SQChar* pszCode, const SQChar* pszSourceName);
	bool RunFile(const SQChar* pszPath, const SQChar* pszSourceName);
	ScriptStatus_t ExecuteFunction(HSCRIPT hFunction, const ScriptVariant_t* pArgs, int nArgs,
		ScriptVariant_t* pReturn, HSCRIPT hScope);

	// Native virtual hooks must be static with an explicit receiver. A member
	// pointer to the overrides above is a virtual dispatch thunk, not a body.
	static ScriptStatus_t RunFile(CSquirrelVM* thisp, const SQChar* pszPath, const SQChar* pszSourceName, bool bWait);
	static bool Frame(CSquirrelVM* thisp, float flSimTime, float flThreadTime, int nTick);

private:
	// Recovered nonvirtual native helpers. Implementations use checked native
	// entries; names describe observed behavior, not recovered linker symbols.
	void RunScriptFileOrDie(const char* pszPath, const char* pszSourceName);
	bool LoadThreadScript();
	bool CompileScriptFileToStack(const char* pszPath, const char* pszSourceName);
	bool TranslatePendingException(HSQUIRRELVM vm);
	bool CreateInstanceOnStack(ScriptClassDesc_t* pDesc, ScriptInstanceContext_t* pContext);
	bool PushScope(HSCRIPT hScope);
	void CreateArrayInternal(ScriptVariant_t& value, bool bPersistent);
	void CreateTableInternal(ScriptVariant_t& value, bool bPersistent);
	SQObject* CreateClassObject(SQObject* pResult, ScriptClassDesc_t* pDesc);
	void RegisterFunctionToStack(ScriptFunctionBinding_t* pBinding, ScriptClassDesc_t* pClass);
	void OnRegisteredClass(ScriptClassDesc_t* pDesc);
	void PushVariant(const ScriptVariant_t& value);
	bool ObjectToVariant(const SQObject& object, ScriptVariant_t& value);
	static SQInteger WriteStateBuffer(CSquirrelVM* pVM, const void* pData, SQInteger nBytes);
	static SQInteger ReadStateBuffer(CSquirrelVM* pVM, void* pData, SQInteger nBytes);

public:
	// Ownership is native. SQObjects are plain storage here so an SDK-generated
	// destructor cannot drop TFO references. Init/Shutdown manage the VM and
	// interned names; CScriptManager destroys the containers and error object.
	HSQUIRRELVM m_hVM;                                  // 0x008
	SquirrelDebugger* m_pDebugger;                      // 0x010
	SQObject m_OnCreateScope;                           // 0x018
	SQObject m_OnReleaseScope;                          // 0x028
	SQObject m_VectorClass;                             // 0x038
	SQObject m_RunThreadsFrame;                         // 0x048
	SQObject m_PendingException;                        // 0x058
	uint64 m_nUniqueKeySerial;                        // 0x068
	float m_flExecutionStartTime;                       // 0x070
	SquirrelDeveloperConVarRef_t m_Developer;           // 0x078
	SquirrelLineDebugHook_t m_LineDebugHook;             // 0x088
	SquirrelErrorDebugHook_t m_ErrorDebugHook;           // 0x0A0
	CSquirrelVM* m_pDebugRequestContext;                // 0x0B8
	void (*m_pDebugRequestCallback)(CSquirrelVM*);        // 0x0C0
	int m_nLastThreadTick;                              // 0x0C8
	int m_nTick;                                        // 0x0CC
	int m_nExecutionDepth;                              // 0x0D0
	SQCONTEXT m_iContext;                               // 0x0D4
	int m_nUniqueId;                                    // 0x0D8
	bool m_bDebuggerAutoLaunch;                         // 0x0DC
	SquirrelClassMap_t m_ClassMap;                      // 0x0E0
	ScriptClassDesc_t* m_pInstanceClassForValidityCheck; // 0x160
	SquirrelStateObjectMap_t m_StateObjectMap;           // 0x168
	SQObject m_InternedNames[SCRIPT_NAME_COUNT];        // 0x198, ScriptName_t order
	ScriptThreadTickCallback_t m_pThreadTick;           // 0x328
	ScriptServerSignalCallback_t m_pServerSignal;       // 0x330
	ScriptInstanceIsValidCallback_t m_pInstanceIsValid; // 0x338
	CUtlBuffer* m_pStateBuffer;                         // 0x340, borrowed during state I/O
};
static_assert(offsetof(CSquirrelVM, m_hVM) == 0x8);
static_assert(offsetof(CSquirrelVM, m_pDebugger) == 0x10);
static_assert(offsetof(CSquirrelVM, m_OnCreateScope) == 0x18);
static_assert(offsetof(CSquirrelVM, m_OnReleaseScope) == 0x28);
static_assert(offsetof(CSquirrelVM, m_VectorClass) == 0x38);
static_assert(offsetof(CSquirrelVM, m_RunThreadsFrame) == 0x48);
static_assert(offsetof(CSquirrelVM, m_PendingException) == 0x58);
static_assert(offsetof(CSquirrelVM, m_nUniqueKeySerial) == 0x68);
static_assert(offsetof(CSquirrelVM, m_flExecutionStartTime) == 0x70);
static_assert(offsetof(CSquirrelVM, m_Developer) == 0x78);
static_assert(offsetof(CSquirrelVM, m_LineDebugHook) == 0x88);
static_assert(offsetof(CSquirrelVM, m_ErrorDebugHook) == 0xA0);
static_assert(offsetof(CSquirrelVM, m_pDebugRequestContext) == 0xB8);
static_assert(offsetof(CSquirrelVM, m_pDebugRequestCallback) == 0xC0);
static_assert(offsetof(CSquirrelVM, m_nLastThreadTick) == 0xC8);
static_assert(offsetof(CSquirrelVM, m_nTick) == 0xCC);
static_assert(offsetof(CSquirrelVM, m_nExecutionDepth) == 0xD0);
static_assert(offsetof(CSquirrelVM, m_iContext) == 0xD4);
static_assert(offsetof(CSquirrelVM, m_nUniqueId) == 0xD8);
static_assert(offsetof(CSquirrelVM, m_bDebuggerAutoLaunch) == 0xDC);
static_assert(offsetof(CSquirrelVM, m_ClassMap) == 0xE0);
static_assert(offsetof(CSquirrelVM, m_pInstanceClassForValidityCheck) == 0x160);
static_assert(offsetof(CSquirrelVM, m_StateObjectMap) == 0x168);
static_assert(offsetof(CSquirrelVM, m_InternedNames) == 0x198);
static_assert(offsetof(CSquirrelVM, m_pThreadTick) == 0x328);
static_assert(offsetof(CSquirrelVM, m_pServerSignal) == 0x330);
static_assert(offsetof(CSquirrelVM, m_pInstanceIsValid) == 0x338);
static_assert(offsetof(CSquirrelVM, m_pStateBuffer) == 0x340);
static_assert(sizeof(CSquirrelVM) == SQUIRRELVM_OBJECT_SIZE);

// Trampolines are needed only for the two detoured virtual bodies.
inline bool (*CSquirrelVM__Frame)(CSquirrelVM*, float, float, int);
inline ScriptStatus_t (*CSquirrelVM__RunFile)(CSquirrelVM*, const SQChar*, const SQChar*, bool);

#endif // VSQUIRREL_H
