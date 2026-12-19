//=============================================================================//
//
// Purpose: VScript System
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "vscript/vscript_hooks.h"

static constexpr int SCRIPT_CONTEXT_COUNT = static_cast<int>(SQCONTEXT::COUNT);

static const SQChar* const s_RootScriptNames[SCRIPT_CONTEXT_COUNT] =
{
	GAME_SCRIPT_ROOT_SERVER,
	GAME_SCRIPT_ROOT_CLIENT,
	GAME_SCRIPT_ROOT_UI
};

// The VM of each context and the thread that created it.
static std::atomic<CSquirrelVM*> s_pScriptVMs[SCRIPT_CONTEXT_COUNT];
static std::atomic<DWORD> s_nScriptVMThreads[SCRIPT_CONTEXT_COUNT];

// Owned by each VM's thread; reset on creation even if its address is reused.
struct ScriptInitialization_t
{
	int m_nRootDepth = 0;
	bool m_bNativesRegistered = false;
	bool m_bRootFailed = false;
	bool m_bRootComplete = false;
	bool m_bAutorunsStarted = false;
};
static ScriptInitialization_t s_Initialization[SCRIPT_CONTEXT_COUNT];

// Code given to Script_Execute on another thread than the VM's.
static std::mutex s_PendingCodeMutex;
static vector<string> s_PendingCode[SCRIPT_CONTEXT_COUNT];

// Native registration and VM teardown callbacks.
static std::mutex s_RegisterMutex;
static vector<ScriptRegisterCallback_t> s_RegisterCallbacks[SCRIPT_CONTEXT_COUNT];
static vector<ScriptDestroyCallback_t> s_DestroyCallbacks[SCRIPT_CONTEXT_COUNT];

// The VM's native closures point at their binding, so every binding lives
// until the process ends; recreated VMs reuse the binding of a function.
static std::unordered_map<string, std::unique_ptr<ScriptFunctionBinding_t>> s_FunctionBindings;

static inline int Script_ContextIndex(const SQCONTEXT context)
{
	Assert(context >= SQCONTEXT::SERVER && context < SQCONTEXT::COUNT);
	return static_cast<int>(context);
}

//---------------------------------------------------------------------------------
// Purpose: gets the file name of a context's root script
//---------------------------------------------------------------------------------
const SQChar* Script_GetRootScriptName(const SQCONTEXT context)
{
	return s_RootScriptNames[Script_ContextIndex(context)];
}

//---------------------------------------------------------------------------------
// Purpose: gets the VM of a context, null while it does not exist
//---------------------------------------------------------------------------------
CSquirrelVM* Script_GetScriptHandle(const SQCONTEXT context)
{
	return s_pScriptVMs[Script_ContextIndex(context)].load(std::memory_order_acquire);
}

//---------------------------------------------------------------------------------
// Purpose: tells whether the calling thread runs the VM of the context
//---------------------------------------------------------------------------------
bool Script_IsOnVMThread(const SQCONTEXT context)
{
	return s_nScriptVMThreads[Script_ContextIndex(context)].load(std::memory_order_acquire) == GetCurrentThreadId();
}

//---------------------------------------------------------------------------------
// Purpose: adds a function that registers natives in every VM of a context
//---------------------------------------------------------------------------------
void Script_AddRegisterCallback(const SQCONTEXT context, const ScriptRegisterCallback_t pfnCallback)
{
	std::lock_guard<std::mutex> lock(s_RegisterMutex);
	s_RegisterCallbacks[Script_ContextIndex(context)].push_back(pfnCallback);
}

//---------------------------------------------------------------------------------
// Purpose: adds a function invoked right before a VM of a context is destroyed
//---------------------------------------------------------------------------------
void Script_AddDestroyCallback(const SQCONTEXT context, const ScriptDestroyCallback_t pfnCallback)
{
	std::lock_guard<std::mutex> lock(s_RegisterMutex);
	s_DestroyCallbacks[Script_ContextIndex(context)].push_back(pfnCallback);
}

//---------------------------------------------------------------------------------
// Purpose: binding thunk of a raw native: the VM's raw trampoline passes the
//          calling VM as the only argument and returns the integer of the
//          return variant to the VM
//---------------------------------------------------------------------------------
static void* Script_RawFunctionThunk(void* pFunction, void* /*pContext*/, ScriptVariant_t* pArguments, int /*nArguments*/, ScriptVariant_t* pReturn)
{
	const SQFUNCTION pfnFunction = reinterpret_cast<SQFUNCTION>(pFunction);

	pReturn->m_int = pfnFunction(pArguments[0].m_hVM);
	pReturn->m_type = ScriptFieldType_t::FIELD_INTEGER;

	return nullptr;
}

//---------------------------------------------------------------------------------
// Purpose: registers a raw native function in a VM's root table
// Input  : *s -
//          *pszScriptName - name in the root table
//          *pszNativeName - name of the native function (documentation)
//          *pszHelpString -
//          *pszReturnType - documentation, e.g. "bool"
//          *pszParameters - documentation, e.g. "( string name )"
//          *pszTypeMask - squirrel type mask, 'this' first; null for none
//          nParamsCheck - argument count with 'this', negative for "at least"
//          pfnFunction -
//---------------------------------------------------------------------------------
void Script_RegisterFunction(CSquirrelVM* const s, const SQChar* const pszScriptName, const SQChar* const pszNativeName,
	const SQChar* const pszHelpString, const SQChar* const pszReturnType, const SQChar* const pszParameters,
	const SQChar* const pszTypeMask, const int nParamsCheck, const SQFUNCTION pfnFunction)
{
	ScriptFunctionBinding_t* pBinding;
	{
		std::lock_guard<std::mutex> lock(s_RegisterMutex);

		char szKey[512];
		snprintf(szKey, sizeof(szKey), "%s@%p", pszScriptName, reinterpret_cast<void*>(pfnFunction));

		std::unique_ptr<ScriptFunctionBinding_t>& pEntry = s_FunctionBindings[szKey];

		if (!pEntry)
		{
			pEntry.reset(new ScriptFunctionBinding_t());

			pEntry->m_pszScriptName = pszScriptName;
			pEntry->m_pszFunction = pszNativeName;
			pEntry->m_pszDescription = pszHelpString;
			pEntry->m_pszTypeMask = pszTypeMask;
			pEntry->m_nParamsCheck = nParamsCheck;
			pEntry->m_pszReturnTypeText = pszReturnType;
			pEntry->m_pszParametersText = pszParameters;
			pEntry->m_ReturnType = static_cast<ScriptDataType_t>(ScriptFieldType_t::FIELD_VOID);
			pEntry->m_pfnBinding = &Script_RawFunctionThunk;
			pEntry->m_pFunction = reinterpret_cast<ScriptFunctionBindingStorageType_t>(pfnFunction);
			pEntry->m_flags = SF_RAW_FUNC;
		}

		pBinding = pEntry.get();
	}

	s->RegisterFunction(pBinding);
}

//---------------------------------------------------------------------------------
// Purpose: adds an integer to a VM's constant table
//---------------------------------------------------------------------------------
void Script_RegisterConstant(CSquirrelVM* const s, const SQChar* const pszName, const SQInteger nValue)
{
	s->RegisterConstant(pszName, nValue);
}

//---------------------------------------------------------------------------------
// Purpose: compiles and runs code in a VM on its own thread
//---------------------------------------------------------------------------------
static void Script_Run(CSquirrelVM* const s, const SQChar* const pszCode)
{
	CScriptNonFatalErrorScope nonFatal;

	if (!s->Run(pszCode, "console"))
	{
		Warning(s->GetNativeContext(), "Script code failed: %s\n", pszCode);
	}
}

//---------------------------------------------------------------------------------
// Purpose: runs code in a context, on the VM's thread
//---------------------------------------------------------------------------------
void Script_Execute(const SQChar* const pszCode, const SQCONTEXT context)
{
	const int nIndex = Script_ContextIndex(context);
	CSquirrelVM* const s = Script_GetScriptHandle(context);

	if (!s)
	{
		Warning(eDLL_T::ENGINE, "Can't run script code: the %s VM does not exist\n", SQVM_GetContextName(context));
		return;
	}

	if (Script_IsOnVMThread(context))
	{
		Script_Run(s, pszCode);
		return;
	}

	std::lock_guard<std::mutex> lock(s_PendingCodeMutex);
	s_PendingCode[nIndex].emplace_back(pszCode);
}

//---------------------------------------------------------------------------------
// Purpose: calls a function of a context's root table
//---------------------------------------------------------------------------------
bool Script_CallRootFunction(const SQCONTEXT context, const SQChar* const pszFunction,
	const ScriptVariant_t* const pArgs, const int nArgs)
{
	CSquirrelVM* const s = Script_GetScriptHandle(context);

	if (!s)
	{
		DevWarning(eDLL_T::ENGINE, "Can't call '%s': the %s VM does not exist\n", pszFunction, SQVM_GetContextName(context));
		return false;
	}

	if (!Script_IsOnVMThread(context))
	{
		Error(eDLL_T::ENGINE, 0, "Can't call '%s': not on the thread of the %s VM\n", pszFunction, SQVM_GetContextName(context));
		return false;
	}

	const HSCRIPT hFunction = s->LookupFunction(pszFunction, nullptr);

	if (!hFunction)
	{
		DevWarning(s->GetNativeContext(), "Script function '%s' does not exist\n", pszFunction);
		return false;
	}

	const ScriptStatus_t status = s->ExecuteFunction(hFunction, pArgs, nArgs, nullptr, nullptr);
	s->ReleaseFunction(hFunction);

	return status == SCRIPT_DONE;
}

//---------------------------------------------------------------------------------
// Purpose: records a new VM
//---------------------------------------------------------------------------------
void Script_OnVMCreated(CSquirrelVM* const s)
{
	const SQCONTEXT context = s->GetContext();

	if (context < SQCONTEXT::SERVER || context >= SQCONTEXT::COUNT)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Script VM %p was created with unknown context %d\n",
			static_cast<void*>(s), static_cast<int>(context));
	}

	const int nIndex = Script_ContextIndex(context);

	s_Initialization[nIndex] = {};

	s_nScriptVMThreads[nIndex].store(GetCurrentThreadId(), std::memory_order_release);
	s_pScriptVMs[nIndex].store(s, std::memory_order_release);

	ScriptHooks_OnVMCreated(s);

	DevMsg(s->GetNativeContext(), "Created %s VM %p\n", SQVM_GetContextName(context), static_cast<void*>(s));
}

//---------------------------------------------------------------------------------
// Purpose: forgets a VM that is about to be destroyed, and the code that
//          was queued for it
//---------------------------------------------------------------------------------
void Script_OnVMDestroyed(CSquirrelVM* const s)
{
	const int nIndex = Script_ContextIndex(s->GetContext());

	CSquirrelVM* pExpected = s;
	if (!s_pScriptVMs[nIndex].compare_exchange_strong(pExpected, nullptr, std::memory_order_acq_rel))
		return; // Not the current VM of the context.

	s_Initialization[nIndex] = {};

	ScriptHooks_OnVMDestroyed(s);

	vector<ScriptDestroyCallback_t> vecDestroyCallbacks;
	{
		std::lock_guard<std::mutex> lock(s_RegisterMutex);
		vecDestroyCallbacks = s_DestroyCallbacks[nIndex];
	}

	for (const ScriptDestroyCallback_t pfnCallback : vecDestroyCallbacks)
	{
		pfnCallback(s);
	}

	SQVM_FlushPrintBuffer(s->GetContext());

	std::lock_guard<std::mutex> lock(s_PendingCodeMutex);

	if (!s_PendingCode[nIndex].empty())
	{
		Warning(s->GetNativeContext(), "Dropped %zu queued script code chunk(s): the %s VM was destroyed\n",
			s_PendingCode[nIndex].size(), SQVM_GetContextName(s->GetContext()));
		s_PendingCode[nIndex].clear();
	}
}

//---------------------------------------------------------------------------------
// Purpose: registers SDK natives once, before the first root execution
//---------------------------------------------------------------------------------
void Script_BeginRootScript(CSquirrelVM* const s)
{
	ScriptInitialization_t& state = s_Initialization[Script_ContextIndex(s->GetContext())];
	if (state.m_nRootDepth++ == 0)
	{
		state.m_bRootFailed = false;
		state.m_bRootComplete = false;
	}

	if (state.m_bNativesRegistered)
		return;

	// Set before callbacks: a reentrant include must not register twice.
	state.m_bNativesRegistered = true;

	vector<ScriptRegisterCallback_t> vecCallbacks;
	{
		std::lock_guard<std::mutex> lock(s_RegisterMutex);
		vecCallbacks = s_RegisterCallbacks[Script_ContextIndex(s->GetContext())];
	}

	for (const ScriptRegisterCallback_t pfnCallback : vecCallbacks)
	{
		pfnCallback(s);
	}
}

//---------------------------------------------------------------------------------
// Purpose: records the outer root's result; stock helper scripts load later
//---------------------------------------------------------------------------------
void Script_EndRootScript(CSquirrelVM* const s, const ScriptStatus_t status)
{
	ScriptInitialization_t& state = s_Initialization[Script_ContextIndex(s->GetContext())];
	Assert(state.m_nRootDepth > 0);
	state.m_bRootFailed |= status != SCRIPT_DONE;
	if (--state.m_nRootDepth == 0)
		state.m_bRootComplete = !state.m_bRootFailed;
}

//---------------------------------------------------------------------------------
// Purpose: runs autoruns at the native initialization boundary, not at root
//          RunFile return (which precedes stock mapspawn helper definitions)
//---------------------------------------------------------------------------------
void Script_OnVMInitialized(CSquirrelVM* const s)
{
	if (!s || Script_GetScriptHandle(s->GetContext()) != s)
		return;

	Assert(Script_IsOnVMThread(s->GetContext()));
	ScriptInitialization_t& state = s_Initialization[Script_ContextIndex(s->GetContext())];
	if (state.m_nRootDepth != 0 || !state.m_bRootComplete || state.m_bAutorunsStarted)
		return;

	// Commit before executing addon code, including any reentrant includes.
	state.m_bAutorunsStarted = true;
	Script_RunAutorunScripts(s);
}

//---------------------------------------------------------------------------------
// Purpose: runs code queued for a VM from other threads
//---------------------------------------------------------------------------------
void Script_OnFrame(CSquirrelVM* const s)
{
	const int nIndex = Script_ContextIndex(s->GetContext());

	vector<string> vecCode;
	{
		std::lock_guard<std::mutex> lock(s_PendingCodeMutex);

		if (!s_PendingCode[nIndex].empty())
			vecCode.swap(s_PendingCode[nIndex]);
	}

	for (const string& svCode : vecCode)
	{
		Script_Run(s, svCode.c_str());
	}

	ScriptHooks_OnFrame(s);
}

// These native functions finish the complete context setup, not just the
// vscript_*.nut root. SERVER includes on_spawned and _mapspawn; CLIENT runs
// _cl_mapspawn (including Cl_MapspawnMain); UI completes its root/menu setup.
// Their callers have not yet dispatched _init / EntitiesDidLoad or client
// entity initialization. This is the original R1Delta post-VM-init contract.
DECLARE_HOOK(VScript_ServerInit, "server_local.dll + 0x27DE90 : 48 83 EC 48 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 85 C9",
	[](auto& hook) -> bool
{
	const bool bSuccess = hook.Original();
	if (bSuccess)
		Script_OnVMInitialized(Script_GetScriptHandle(SQCONTEXT::SERVER));
	return bSuccess;
});

DECLARE_HOOK(VScript_ClientInit, "client.dll + 0x33F7B0 : 48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0",
	[](auto& hook) -> bool
{
	const bool bSuccess = hook.Original();
	if (bSuccess)
		Script_OnVMInitialized(Script_GetScriptHandle(SQCONTEXT::CLIENT));
	return bSuccess;
});

DECLARE_HOOK(VScript_UIInit, "client.dll + 0x362C70 : 48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0",
	[](auto& hook) -> bool
{
	const bool bSuccess = hook.Original();
	if (bSuccess)
		Script_OnVMInitialized(Script_GetScriptHandle(SQCONTEXT::UI));
	return bSuccess;
});
