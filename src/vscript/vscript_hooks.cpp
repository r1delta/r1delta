//=============================================================================//
//
// Purpose: Composable Squirrel mod hooks/extensions.
//
// Script API (registered in SERVER, CLIENT and UI root tables):
//   Mod_AddHook( target, callback [, options | phase [, priority [, modId ]]] )
//       target: root (or dotted table) function name; events are root
//       functions such as CodeCallback_*.
//       options table: { phase = "pre"|"post", priority = 0, modId = "" }
//       Returns the hook id (duplicate registrations return the existing id).
//   Mod_HookFunction( target, phase, callback [, priority [, modId ]] )
//       Positional form of Mod_AddHook.
//   Mod_RemoveHook( hookId ) -> bool
//   Mod_RemoveModHooks( modId ) -> int
//   Mod_RegisterManifest( manifestTable ) -> int
//       manifestTable = { id = "mod", hooks = { { target=, callback=,
//       phase="post", priority=0, mod="" }, ... } }
//   Mod_ClearHooks() -> int
//
// Semantics:
//   - Pre hooks run with the hooked function's receiver as 'this' and its
//     arguments; their return value is ignored.
//   - Post hooks run after the original with the same receiver and arguments
//     plus the original result as first parameter: callback( result, ... ).
//     A non-null return replaces the result (null keeps it).
//   - Hooks are ordered by ascending priority, then modId (case-insensitive,
//     then exact), then registration order. The order is deterministic and
//     identical for pre and post hooks.
//   - Multiple mods can hook the same function: one native wrapper stays in
//     the root slot and dispatches the whole chain.
//   - Registering the same target/phase/modId/callback twice is ignored and
//     returns the existing hook id.
//   - Removing the last hook restores the original function when the slot
//     still holds our wrapper. All hooks are dropped when the VM is destroyed;
//     a new VM starts with no hooks.
//   - Hooks may be registered before the target exists (for example from an
//     autorun script); pending targets are resolved on each VM frame.
//   - Hooks can be installed from an autorun script directly or declaratively
//     through Mod_RegisterManifest (a manifest table).
//
// The implementation uses the Squirrel C API bound in
// languages/squirrel_re/squirrel/sqapi.cpp (launcher.dll):
//   sq_newclosure/sq_compilebuffer/sq_call/sq_get_noerr/sq_set/...
// Verified VM-table lookups use the root table and dotted table path; the
// wrapper is a compiled Squirrel closure capturing target/original/dispatcher
// and forwarding (this, vargv) to __r1d_ModHookDispatch.
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "vscript/vscript_hooks.h"
#include "vscript/vscript_hooks_logic.h"
#include "vscript/languages/squirrel_re/include/sqarray.h"
#include "vscript/languages/squirrel_re/include/sqstring.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace
{
constexpr int HOOK_CONTEXT_COUNT = static_cast<int>(SQCONTEXT::COUNT);

struct HookEntry
{
	SQInteger m_nId = 0;
	std::string m_svModId;
	int m_nPriority = 0;
	uint64 m_nOrder = 0;
	bool m_bPost = false;
	HSQOBJECT m_Callback;

	HookEntry()
	{
		sq_resetobject(&m_Callback);
	}
};

struct TargetState
{
	std::string m_svTarget;
	bool m_bInstalled = false;
	HSQOBJECT m_Original;
	HSQOBJECT m_Wrapper;
	std::vector<HookEntry> m_Hooks;

	TargetState()
	{
		sq_resetobject(&m_Original);
		sq_resetobject(&m_Wrapper);
	}
};

struct ContextRegistry
{
	CSquirrelVM* m_pVM = nullptr;
	HSQOBJECT m_Factory;
	bool m_bFactoryValid = false;
	std::map<std::string, TargetState> m_Targets;
	SQInteger m_nNextHookId = 1;
	uint64 m_nNextOrder = 1;

	ContextRegistry()
	{
		sq_resetobject(&m_Factory);
	}
};

static ContextRegistry s_Registries[HOOK_CONTEXT_COUNT];

enum class InstallResult
{
	Installed,
	Missing,
	NotCallable,
	Error,
};

enum class AddHookResult
{
	Added,
	Duplicate,
	InvalidTarget,
	Error,
};

static ContextRegistry* RegistryForContext(const SQCONTEXT context)
{
	const int nIndex = static_cast<int>(context);

	if (nIndex < 0 || nIndex >= HOOK_CONTEXT_COUNT)
		return nullptr;

	return &s_Registries[nIndex];
}

static ContextRegistry* RegistryForVM(HSQUIRRELVM v)
{
	if (!v)
		return nullptr;

	return RegistryForContext(v->GetContext());
}

static HSQOBJECT NullObject()
{
	HSQOBJECT obj;
	sq_resetobject(&obj);
	return obj;
}

static bool SameObject(const HSQOBJECT& a, const HSQOBJECT& b)
{
	return a._type == b._type && a._unVal.raw == b._unVal.raw;
}

static bool IsCallableObject(const HSQOBJECT& obj)
{
	return sq_isclosure(obj) || sq_isnativeclosure(obj);
}

static void RetainObject(HSQUIRRELVM v, const HSQOBJECT& source, HSQOBJECT& out)
{
	out = source;
	if (v)
		sq_addref(v, &out);
}

static void ReleaseObject(HSQUIRRELVM v, HSQOBJECT& obj)
{
	if (v)
		sq_release(v, &obj);

	sq_resetobject(&obj);
}

static void PushHeldObject(HSQUIRRELVM v, const HSQOBJECT& obj)
{
	sq_pushobject(v, obj);
}

static void PushObjectPtr(HSQUIRRELVM v, const SQObjectPtr& obj)
{
	sq_pushobject(v, *reinterpret_cast<const HSQOBJECT*>(&obj));
}

static bool ReadStringField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey, std::string& svOut, bool& bFound);
static bool ReadIntField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey, SQInteger& nOut, bool& bFound);

//-----------------------------------------------------------------------------
// Stack/object helpers
//-----------------------------------------------------------------------------
static bool GetObjectField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey,
	HSQOBJECT& out, const bool bRetain)
{
	sq_resetobject(&out);

	const SQInteger nTop = sq_gettop(v);
	sq_pushobject(v, obj);
	sq_pushstring(v, pszKey, -1);

	const SQRESULT result = sq_get_noerr(v, -2);
	const bool bOk = SQ_SUCCEEDED(result);

	if (bOk)
	{
		sq_getstackobj(v, -1, &out);

		if (bRetain)
			sq_addref(v, &out);
	}

	sq_settop(v, nTop);
	return bOk;
}

static bool GetRootTable(HSQUIRRELVM v, HSQOBJECT& out, const bool bRetain)
{
	sq_resetobject(&out);
	sq_pushroottable(v);
	sq_getstackobj(v, -1, &out);

	if (bRetain)
		sq_addref(v, &out);

	sq_pop(v, 1);
	return true;
}

static bool SetObjectField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey, const HSQOBJECT& value)
{
	const SQInteger nTop = sq_gettop(v);
	sq_pushobject(v, obj);
	sq_pushstring(v, pszKey, -1);
	sq_pushobject(v, value);

	const SQRESULT result = sq_set(v, -3);
	sq_settop(v, nTop);

	return SQ_SUCCEEDED(result);
}

static bool SplitTargetPath(const std::string& svTarget, std::vector<std::string>& segments, std::string& svKey)
{
	segments.clear();

	if (svTarget.empty())
		return false;

	size_t nStart = 0;

	for (;;)
	{
		const size_t nDot = svTarget.find('.', nStart);
		const size_t nEnd = (nDot == std::string::npos) ? svTarget.size() : nDot;

		if (nEnd == nStart)
			return false;

		segments.push_back(svTarget.substr(nStart, nEnd - nStart));

		if (nDot == std::string::npos)
			break;

		nStart = nDot + 1;
	}

	svKey = segments.back();
	return !svKey.empty();
}

static bool ResolveParentObject(HSQUIRRELVM v, const std::vector<std::string>& segments, HSQOBJECT& parent)
{
	sq_resetobject(&parent);

	if (segments.empty())
		return false;

	HSQOBJECT current;

	if (!GetRootTable(v, current, true))
		return false;

	for (size_t i = 0; i + 1 < segments.size(); i++)
	{
		HSQOBJECT next;

		if (!GetObjectField(v, current, segments[i].c_str(), next, true))
		{
			ReleaseObject(v, current);
			return false;
		}

		ReleaseObject(v, current);
		current = next;
	}

	parent = current;
	return true;
}

static bool ResolveTarget(HSQUIRRELVM v, const std::string& svTarget, HSQOBJECT& parent, std::string& svKey,
	HSQOBJECT& value, const bool bRetainValue)
{
	sq_resetobject(&parent);
	sq_resetobject(&value);

	std::vector<std::string> segments;

	if (!SplitTargetPath(svTarget, segments, svKey))
		return false;

	if (!ResolveParentObject(v, segments, parent))
		return false;

	if (!GetObjectField(v, parent, svKey.c_str(), value, bRetainValue))
	{
		ReleaseObject(v, parent);
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Squirrel wrapper creation
//-----------------------------------------------------------------------------
static bool EnsureFactory(HSQUIRRELVM v, ContextRegistry& reg)
{
	if (reg.m_bFactoryValid)
		return true;

	static const char* const s_pszFactory =
		"function(__mod_target, __mod_orig, __mod_dispatch) {\n"
		"    return function(...) {\n"
		"        return __mod_dispatch(__mod_target, __mod_orig, this, vargv);\n"
		"    };\n"
		"}\n";

	const SQInteger nTop = sq_gettop(v);
	const SQRESULT result = sq_compilebuffer(v, s_pszFactory, static_cast<SQInteger>(strlen(s_pszFactory)),
		"__r1d_mod_hooks", SQTrue);

	if (SQ_FAILED(result))
	{
		sq_settop(v, nTop);
		return false;
	}

	sq_getstackobj(v, -1, &reg.m_Factory);
	sq_addref(v, &reg.m_Factory);
	reg.m_bFactoryValid = true;
	sq_settop(v, nTop);
	return true;
}

static bool CreateWrapper(HSQUIRRELVM v, ContextRegistry& reg, const std::string& svTarget,
	const HSQOBJECT& original, HSQOBJECT& wrapperOut)
{
	sq_resetobject(&wrapperOut);

	if (!EnsureFactory(v, reg))
		return false;

	HSQOBJECT root;

	if (!GetRootTable(v, root, false))
		return false;

	HSQOBJECT dispatch;

	if (!GetObjectField(v, root, "__r1d_ModHookDispatch", dispatch, true))
		return false;

	const SQInteger nTop = sq_gettop(v);
	sq_pushobject(v, reg.m_Factory);
	sq_pushroottable(v);
	sq_pushstring(v, svTarget.c_str(), static_cast<SQInteger>(svTarget.size()));
	sq_pushobject(v, original);
	sq_pushobject(v, dispatch);

	const SQRESULT result = sq_call(v, 4, SQTrue, SQTrue);
	bool bOk = false;

	if (SQ_SUCCEEDED(result))
	{
		sq_getstackobj(v, -1, &wrapperOut);
		sq_addref(v, &wrapperOut);
		bOk = true;
	}

	sq_settop(v, nTop);
	ReleaseObject(v, dispatch);
	return bOk;
}

//-----------------------------------------------------------------------------
// Install / uninstall
//-----------------------------------------------------------------------------
static InstallResult InstallTarget(HSQUIRRELVM v, ContextRegistry& reg, TargetState& target)
{
	if (target.m_bInstalled)
		return InstallResult::Installed;

	std::vector<std::string> segments;
	std::string svKey;

	if (!SplitTargetPath(target.m_svTarget, segments, svKey))
		return InstallResult::Error;

	HSQOBJECT parent;

	if (!ResolveParentObject(v, segments, parent))
		return InstallResult::Missing;

	HSQOBJECT original;

	if (!GetObjectField(v, parent, svKey.c_str(), original, true))
	{
		ReleaseObject(v, parent);
		return InstallResult::Missing;
	}

	if (!IsCallableObject(original))
	{
		ReleaseObject(v, parent);
		ReleaseObject(v, original);
		return InstallResult::NotCallable;
	}

	HSQOBJECT wrapper;

	if (!CreateWrapper(v, reg, target.m_svTarget, original, wrapper))
	{
		ReleaseObject(v, parent);
		ReleaseObject(v, original);
		return InstallResult::Error;
	}

	if (!SetObjectField(v, parent, svKey.c_str(), wrapper))
	{
		ReleaseObject(v, parent);
		ReleaseObject(v, original);
		ReleaseObject(v, wrapper);
		return InstallResult::Error;
	}

	ReleaseObject(v, parent);

	target.m_Original = original;
	target.m_Wrapper = wrapper;
	target.m_bInstalled = true;
	return InstallResult::Installed;
}

static void UninstallTarget(HSQUIRRELVM v, TargetState& target)
{
	if (target.m_bInstalled)
	{
		HSQOBJECT parent;
		HSQOBJECT current;
		std::string svKey;
		std::vector<std::string> segments;

		if (SplitTargetPath(target.m_svTarget, segments, svKey)
			&& ResolveParentObject(v, segments, parent))
		{
			if (GetObjectField(v, parent, svKey.c_str(), current, true))
			{
				if (SameObject(current, target.m_Wrapper))
					SetObjectField(v, parent, svKey.c_str(), target.m_Original);

				ReleaseObject(v, current);
			}

			ReleaseObject(v, parent);
		}
	}

	ReleaseObject(v, target.m_Original);
	ReleaseObject(v, target.m_Wrapper);
	target.m_bInstalled = false;
}

//-----------------------------------------------------------------------------
// Hook ordering / duplicate key
//-----------------------------------------------------------------------------
static bool HookEntryLess(const HookEntry& a, const HookEntry& b)
{
	ScriptHooksLogic::HookOrder oa{ a.m_nPriority, a.m_svModId, a.m_nOrder };
	ScriptHooksLogic::HookOrder ob{ b.m_nPriority, b.m_svModId, b.m_nOrder };
	return ScriptHooksLogic::HookOrderLess(oa, ob);
}

static bool IsDuplicateHook(const TargetState& target, const bool bPost, const std::string& modId,
	const HSQOBJECT& callback)
{
	for (const HookEntry& entry : target.m_Hooks)
	{
		if (entry.m_bPost != bPost || entry.m_svModId != modId)
			continue;

		if (SameObject(entry.m_Callback, callback))
			return true;
	}

	return false;
}

static void RemoveEntryAt(TargetState& target, const size_t nIndex)
{
	target.m_Hooks.erase(target.m_Hooks.begin() + static_cast<std::ptrdiff_t>(nIndex));
}

static AddHookResult AddHookInternal(HSQUIRRELVM v, ContextRegistry& reg, const std::string& svTarget,
	const bool bPost, const int nPriority, const std::string& svModId, const HSQOBJECT& callback,
	SQInteger* const pIdOut, bool* const pAddedOut)
{
	if (!IsCallableObject(callback))
		return AddHookResult::Error;

	std::vector<std::string> segments;
	std::string svKey;

	if (!SplitTargetPath(svTarget, segments, svKey))
		return AddHookResult::InvalidTarget;

	auto it = reg.m_Targets.find(svTarget);

	if (it != reg.m_Targets.end() && IsDuplicateHook(it->second, bPost, svModId, callback))
	{
		if (pIdOut)
		{
			for (const HookEntry& entry : it->second.m_Hooks)
			{
				if (entry.m_bPost == bPost && entry.m_svModId == svModId && SameObject(entry.m_Callback, callback))
				{
					*pIdOut = entry.m_nId;
					break;
				}
			}
		}

		if (pAddedOut)
			*pAddedOut = false;

		return AddHookResult::Duplicate;
	}

	TargetState& target = reg.m_Targets[svTarget];

	if (target.m_svTarget.empty())
		target.m_svTarget = svTarget;

	HookEntry entry;
	entry.m_nId = reg.m_nNextHookId++;
	entry.m_svModId = svModId;
	entry.m_nPriority = nPriority;
	entry.m_nOrder = reg.m_nNextOrder++;
	entry.m_bPost = bPost;
	RetainObject(v, callback, entry.m_Callback);

	const SQInteger nId = entry.m_nId;
	auto pos = std::lower_bound(target.m_Hooks.begin(), target.m_Hooks.end(), entry, HookEntryLess);
	target.m_Hooks.insert(pos, entry);

	if (!target.m_bInstalled)
	{
		const InstallResult install = InstallTarget(v, reg, target);

		if (install == InstallResult::NotCallable || install == InstallResult::Error)
		{
			for (size_t i = 0; i < target.m_Hooks.size(); i++)
			{
				HookEntry& hook = target.m_Hooks[i];

				if (hook.m_nId == nId)
				{
					ReleaseObject(v, hook.m_Callback);
					RemoveEntryAt(target, i);
					break;
				}
			}

			if (target.m_Hooks.empty())
				reg.m_Targets.erase(svTarget);

			return install == InstallResult::NotCallable ? AddHookResult::InvalidTarget : AddHookResult::Error;
		}
	}

	if (pIdOut)
		*pIdOut = nId;
	if (pAddedOut)
		*pAddedOut = true;

	return AddHookResult::Added;
}

static bool RemoveHookById(HSQUIRRELVM v, ContextRegistry& reg, const SQInteger nId)
{
	for (auto it = reg.m_Targets.begin(); it != reg.m_Targets.end(); ++it)
	{
		TargetState& target = it->second;

		for (size_t i = 0; i < target.m_Hooks.size(); i++)
		{
			if (target.m_Hooks[i].m_nId != nId)
				continue;

			ReleaseObject(v, target.m_Hooks[i].m_Callback);
			RemoveEntryAt(target, i);

			if (target.m_Hooks.empty())
			{
				UninstallTarget(v, target);
				reg.m_Targets.erase(it);
			}

			return true;
		}
	}

	return false;
}

static int RemoveModHooks(HSQUIRRELVM v, ContextRegistry& reg, const std::string& svModId)
{
	int nRemoved = 0;

	for (auto it = reg.m_Targets.begin(); it != reg.m_Targets.end();)
	{
		TargetState& target = it->second;

		for (size_t i = 0; i < target.m_Hooks.size();)
		{
			if (target.m_Hooks[i].m_svModId == svModId)
			{
				ReleaseObject(v, target.m_Hooks[i].m_Callback);
				RemoveEntryAt(target, i);
				++nRemoved;
			}
			else
			{
				++i;
			}
		}

		if (target.m_Hooks.empty())
		{
			UninstallTarget(v, target);
			it = reg.m_Targets.erase(it);
		}
		else
		{
			++it;
		}
	}

	return nRemoved;
}

//-----------------------------------------------------------------------------
// Field readers for options/manifest tables
//-----------------------------------------------------------------------------
static bool ReadStringField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey,
	std::string& svOut, bool& bFound)
{
	HSQOBJECT value;

	if (!GetObjectField(v, obj, pszKey, value, false))
	{
		bFound = false;
		return true;
	}

	bFound = true;

	if (!sq_isstring(value))
		return false;

	const SQString* const pString = _string(value);
	svOut.assign(pString->_val, static_cast<size_t>(pString->_len));
	return true;
}

static bool ReadIntField(HSQUIRRELVM v, const HSQOBJECT& obj, const char* const pszKey,
	SQInteger& nOut, bool& bFound)
{
	HSQOBJECT value;

	if (!GetObjectField(v, obj, pszKey, value, false))
	{
		bFound = false;
		return true;
	}

	bFound = true;

	if (sq_isinteger(value))
	{
		nOut = _integer(value);
		return true;
	}

	if (sq_isfloat(value))
	{
		nOut = static_cast<SQInteger>(_float(value));
		return true;
	}

	return false;
}

static bool ReadAnyStringField(HSQUIRRELVM v, const HSQOBJECT& obj,
	const char* const* const ppszKeys, const size_t nKeys, std::string& svOut, bool& bFound, bool& bWrongType)
{
	bFound = false;
	bWrongType = false;

	for (size_t i = 0; i < nKeys; i++)
	{
		bool bThisFound = false;

		if (!ReadStringField(v, obj, ppszKeys[i], svOut, bThisFound))
		{
			bWrongType = true;
			return false;
		}

		if (bThisFound)
		{
			bFound = true;
			return true;
		}
	}

	return true;
}

//-----------------------------------------------------------------------------
// Dispatch
//-----------------------------------------------------------------------------
static SQInteger Script_ModHookDispatch(HSQUIRRELVM v)
{
	const SQInteger nTop = sq_gettop(v);

	if (nTop < 5)
		return sq_throwerror(v, "__r1d_ModHookDispatch: wrong argument count");

	const SQChar* pszTarget = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszTarget)))
		return sq_throwerror(v, "__r1d_ModHookDispatch: target must be a string");

	const std::string svTarget = pszTarget ? pszTarget : "";

	HSQOBJECT original;
	sq_getstackobj(v, 3, &original);

	if (!IsCallableObject(original))
		return sq_throwerror(v, "__r1d_ModHookDispatch: original must be a function");

	SQObjectPtr receiver = stack_get(v, 4);

	std::vector<SQObjectPtr> args;
	{
		HSQOBJECT arrayObj;
		sq_getstackobj(v, 5, &arrayObj);

		if (sq_isarray(arrayObj))
		{
			SQArray* const pArray = _array(arrayObj);
			args.reserve(static_cast<size_t>(pArray->Size()));

			for (SQInteger i = 0; i < pArray->Size(); i++)
			{
				SQObjectPtr value;

				if (pArray->Get(i, value))
					args.push_back(value);
			}
		}
		else if (!sq_isnull(arrayObj))
		{
			return sq_throwerror(v, "__r1d_ModHookDispatch: args must be an array");
		}
	}

	struct Snapshot_t
	{
		HSQOBJECT m_Callback;
		bool m_bPost;
	};

	std::vector<Snapshot_t> hooks;
	ContextRegistry* const reg = RegistryForVM(v);

	if (reg && reg->m_pVM && reg->m_pVM->GetVM() == v)
	{
		const auto it = reg->m_Targets.find(svTarget);

		if (it != reg->m_Targets.end())
		{
			hooks.reserve(it->second.m_Hooks.size());

			for (const HookEntry& entry : it->second.m_Hooks)
			{
				Snapshot_t snapshot;
				snapshot.m_bPost = entry.m_bPost;
				RetainObject(v, entry.m_Callback, snapshot.m_Callback);
				hooks.push_back(snapshot);
			}
		}
	}

	const auto releaseHooks = [&]()
	{
		for (Snapshot_t& snapshot : hooks)
			ReleaseObject(v, snapshot.m_Callback);

		hooks.clear();
	};

	// Pre hooks: callback( ...args ) with the hooked function's receiver.
	for (Snapshot_t& snapshot : hooks)
	{
		if (snapshot.m_bPost)
			continue;

		const SQInteger nBase = sq_gettop(v);
		sq_pushobject(v, snapshot.m_Callback);
		PushObjectPtr(v, receiver);

		for (const SQObjectPtr& arg : args)
			PushObjectPtr(v, arg);

		const SQRESULT result = sq_call(v, 1 + static_cast<SQInteger>(args.size()), SQFalse, SQTrue);

		if (SQ_FAILED(result))
		{
			sq_settop(v, nBase);
			releaseHooks();
			return SQ_ERROR;
		}

		sq_settop(v, nBase);
	}

	SQObjectPtr resultValue;
	{
		const SQInteger nBase = sq_gettop(v);
		sq_pushobject(v, original);
		PushObjectPtr(v, receiver);

		for (const SQObjectPtr& arg : args)
			PushObjectPtr(v, arg);

		const SQRESULT result = sq_call(v, 1 + static_cast<SQInteger>(args.size()), SQTrue, SQTrue);

		if (SQ_FAILED(result))
		{
			sq_settop(v, nBase);
			releaseHooks();
			return SQ_ERROR;
		}

		resultValue = stack_get(v, -1);
		sq_settop(v, nBase);
	}

	// Post hooks: callback( result, ...args ) with the hooked receiver;
	// a non-null return replaces the result.
	for (Snapshot_t& snapshot : hooks)
	{
		if (!snapshot.m_bPost)
			continue;

		const SQInteger nBase = sq_gettop(v);
		sq_pushobject(v, snapshot.m_Callback);
		PushObjectPtr(v, receiver);
		PushObjectPtr(v, resultValue);

		for (const SQObjectPtr& arg : args)
			PushObjectPtr(v, arg);

		const SQRESULT result = sq_call(v, 2 + static_cast<SQInteger>(args.size()), SQTrue, SQTrue);

		if (SQ_FAILED(result))
		{
			sq_settop(v, nBase);
			releaseHooks();
			return SQ_ERROR;
		}

		const SQObjectPtr& returned = stack_get(v, -1);

		if (!sq_isnull(returned))
			resultValue = returned;

		sq_settop(v, nBase);
	}

	releaseHooks();

	PushObjectPtr(v, resultValue);
	return 1;
}

//-----------------------------------------------------------------------------
// Public natives
//-----------------------------------------------------------------------------
static SQInteger Script_Mod_AddHookCommon(HSQUIRRELVM v, const bool bExplicitPhase)
{
	ContextRegistry* const reg = RegistryForVM(v);

	if (!reg)
		return sq_throwerror(v, "Mod hook API is unavailable in this VM");

	const SQChar* pszTarget = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszTarget)))
		return sq_throwerror(v, "Mod_AddHook: target must be a string");

	HSQOBJECT callback;
	const SQInteger nTop = sq_gettop(v);
	SQInteger nFirstOption = 4;
	bool bPost = true;
	SQInteger nPriority = 0;
	std::string svModId;

	if (bExplicitPhase)
	{
		const SQChar* pszPhase = nullptr;

		if (SQ_FAILED(sq_getstring(v, 3, &pszPhase)))
			return sq_throwerror(v, "Mod_HookFunction: phase must be 'pre' or 'post'");

		if (!ScriptHooksLogic::ParsePhase(pszPhase, bPost))
			return sq_throwerror(v, "Mod_HookFunction: phase must be 'pre' or 'post'");

		sq_getstackobj(v, 4, &callback);

		if (!IsCallableObject(callback))
			return sq_throwerror(v, "Mod_HookFunction: callback must be a function");

		nFirstOption = 5;
	}
	else
	{
		sq_getstackobj(v, 3, &callback);

		if (!IsCallableObject(callback))
			return sq_throwerror(v, "Mod_AddHook: callback must be a function");
	}

	if (nTop >= nFirstOption)
	{
		const SQObjectType eType = sq_gettype(v, nFirstOption);

		if (bExplicitPhase)
		{
			if (eType != OT_NULL)
			{
				if (SQ_FAILED(sq_getinteger(v, nFirstOption, &nPriority)))
					return sq_throwerror(v, "Mod_HookFunction: priority must be an integer");
			}
		}
		else if (eType == OT_STRING)
		{
			const SQChar* pszPhase = nullptr;
			sq_getstring(v, nFirstOption, &pszPhase);

			if (!ScriptHooksLogic::ParsePhase(pszPhase, bPost))
				return sq_throwerror(v, "Mod_AddHook: phase must be 'pre' or 'post'");
		}
		else if (eType == OT_TABLE)
		{
			HSQOBJECT options;
			sq_getstackobj(v, nFirstOption, &options);
			std::string svPhase;
			bool bFound = false;

			if (!ReadStringField(v, options, "phase", svPhase, bFound))
				return sq_throwerror(v, "Mod_AddHook: options.phase must be a string");

			if (bFound && !ScriptHooksLogic::ParsePhase(svPhase.c_str(), bPost))
				return sq_throwerror(v, "Mod_AddHook: options.phase must be 'pre' or 'post'");

			if (!ReadIntField(v, options, "priority", nPriority, bFound))
				return sq_throwerror(v, "Mod_AddHook: options.priority must be an integer");

			if (!ReadStringField(v, options, "modId", svModId, bFound))
				return sq_throwerror(v, "Mod_AddHook: options.modId must be a string");

			if (!bFound && !ReadStringField(v, options, "mod", svModId, bFound))
				return sq_throwerror(v, "Mod_AddHook: options.mod must be a string");
		}
		else if (eType != OT_NULL)
		{
			return sq_throwerror(v, "Mod_AddHook: options must be a table, phase string or null");
		}
	}

	const SQInteger nPriorityArg = nFirstOption + 1;
	const SQInteger nModIdArg = nFirstOption + 2;

	if (nTop >= nPriorityArg && sq_gettype(v, nPriorityArg) != OT_NULL)
	{
		if (SQ_FAILED(sq_getinteger(v, nPriorityArg, &nPriority)))
			return sq_throwerror(v, "Mod_AddHook: priority must be an integer");
	}

	if (nTop >= nModIdArg && sq_gettype(v, nModIdArg) != OT_NULL)
	{
		const SQChar* pszModId = nullptr;

		if (SQ_FAILED(sq_getstring(v, nModIdArg, &pszModId)))
			return sq_throwerror(v, "Mod_AddHook: modId must be a string");

		svModId = pszModId ? pszModId : "";
	}

	SQInteger nId = 0;
	bool bAdded = false;
	const AddHookResult result = AddHookInternal(v, *reg, pszTarget ? pszTarget : "", bPost,
		static_cast<int>(nPriority), svModId, callback, &nId, &bAdded);

	if (result == AddHookResult::InvalidTarget)
		return sq_throwerror(v, "Mod_AddHook: target exists but is not a function");

	if (result == AddHookResult::Error)
		return sq_throwerror(v, "Mod_AddHook: could not install hook");

	sq_pushinteger(v, nId);
	return 1;
}

static SQInteger Script_Mod_AddHook(HSQUIRRELVM v)
{
	return Script_Mod_AddHookCommon(v, false);
}

static SQInteger Script_Mod_HookFunction(HSQUIRRELVM v)
{
	return Script_Mod_AddHookCommon(v, true);
}

static SQInteger Script_Mod_RemoveHook(HSQUIRRELVM v)
{
	ContextRegistry* const reg = RegistryForVM(v);

	if (!reg)
		return sq_throwerror(v, "Mod hook API is unavailable in this VM");

	SQInteger nId = 0;

	if (SQ_FAILED(sq_getinteger(v, 2, &nId)))
		return sq_throwerror(v, "Mod_RemoveHook: hookId must be an integer");

	sq_pushbool(v, RemoveHookById(v, *reg, nId) ? SQTrue : SQFalse);
	return 1;
}

static SQInteger Script_Mod_RemoveModHooks(HSQUIRRELVM v)
{
	ContextRegistry* const reg = RegistryForVM(v);

	if (!reg)
		return sq_throwerror(v, "Mod hook API is unavailable in this VM");

	const SQChar* pszModId = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszModId)))
		return sq_throwerror(v, "Mod_RemoveModHooks: modId must be a string");

	const int nRemoved = RemoveModHooks(v, *reg, pszModId ? pszModId : "");
	sq_pushinteger(v, static_cast<SQInteger>(nRemoved));
	return 1;
}

static SQInteger Script_Mod_ClearHooks(HSQUIRRELVM v)
{
	ContextRegistry* const reg = RegistryForVM(v);

	if (!reg)
		return sq_throwerror(v, "Mod hook API is unavailable in this VM");

	SQInteger nRemoved = 0;

	for (auto it = reg->m_Targets.begin(); it != reg->m_Targets.end();)
	{
		TargetState& target = it->second;
		nRemoved += static_cast<SQInteger>(target.m_Hooks.size());

		for (HookEntry& entry : target.m_Hooks)
			ReleaseObject(v, entry.m_Callback);

		target.m_Hooks.clear();
		UninstallTarget(v, target);
		it = reg->m_Targets.erase(it);
	}

	sq_pushinteger(v, nRemoved);
	return 1;
}

static SQInteger Script_Mod_RegisterManifest(HSQUIRRELVM v)
{
	ContextRegistry* const reg = RegistryForVM(v);

	if (!reg)
		return sq_throwerror(v, "Mod hook API is unavailable in this VM");

	if (sq_gettype(v, 2) != OT_TABLE)
		return sq_throwerror(v, "Mod_RegisterManifest: manifest must be a table");

	HSQOBJECT manifest;
	sq_getstackobj(v, 2, &manifest);

	std::string svManifestModId;
	bool bFound = false;

	if (!ReadStringField(v, manifest, "id", svManifestModId, bFound))
		return sq_throwerror(v, "Mod_RegisterManifest: manifest.id must be a string");

	HSQOBJECT hooksObj;

	if (!GetObjectField(v, manifest, "hooks", hooksObj, false))
		return sq_throwerror(v, "Mod_RegisterManifest: manifest.hooks array is required");

	if (!sq_isarray(hooksObj))
		return sq_throwerror(v, "Mod_RegisterManifest: manifest.hooks must be an array");

	struct Spec_t
	{
		std::string m_svTarget;
		bool m_bPost;
		int m_nPriority;
		std::string m_svModId;
		HSQOBJECT m_Callback;
	};

	std::vector<Spec_t> specs;
	SQArray* const pArray = _array(hooksObj);

	for (SQInteger i = 0; i < pArray->Size(); i++)
	{
		SQObjectPtr element;

		if (!pArray->Get(i, element))
			continue;

		const HSQOBJECT entryObj = *reinterpret_cast<const HSQOBJECT*>(&element);

		if (!sq_istable(entryObj))
			return sq_throwerror(v, "Mod_RegisterManifest: every hook entry must be a table");

		static const char* const s_pszTargetKeys[] = { "target", "name", "function" };
		std::string svTarget;
		bool bTargetFound = false;
		bool bWrongType = false;

		if (!ReadAnyStringField(v, entryObj, s_pszTargetKeys, std::size(s_pszTargetKeys), svTarget, bTargetFound, bWrongType)
			|| bWrongType)
			return sq_throwerror(v, "Mod_RegisterManifest: hook target must be a string");

		if (!bTargetFound || svTarget.empty())
			return sq_throwerror(v, "Mod_RegisterManifest: hook entry needs a target");

		HSQOBJECT callback;

		if (!GetObjectField(v, entryObj, "callback", callback, false))
			return sq_throwerror(v, "Mod_RegisterManifest: hook entry needs a callback");

		if (!IsCallableObject(callback))
			return sq_throwerror(v, "Mod_RegisterManifest: hook callback must be a function");

		bool bPost = true;
		std::string svPhase;

		if (!ReadStringField(v, entryObj, "phase", svPhase, bFound))
			return sq_throwerror(v, "Mod_RegisterManifest: hook phase must be a string");

		if (bFound && !ScriptHooksLogic::ParsePhase(svPhase.c_str(), bPost))
			return sq_throwerror(v, "Mod_RegisterManifest: hook phase must be 'pre' or 'post'");

		SQInteger nPriority = 0;

		if (!ReadIntField(v, entryObj, "priority", nPriority, bFound))
			return sq_throwerror(v, "Mod_RegisterManifest: hook priority must be an integer");

		std::string svModId = svManifestModId;
		std::string svEntryMod;

		if (!ReadStringField(v, entryObj, "modId", svEntryMod, bFound))
			return sq_throwerror(v, "Mod_RegisterManifest: hook modId must be a string");

		if (bFound)
		{
			svModId = svEntryMod;
		}
		else if (!ReadStringField(v, entryObj, "mod", svEntryMod, bFound))
		{
			return sq_throwerror(v, "Mod_RegisterManifest: hook mod must be a string");
		}
		else if (bFound)
		{
			svModId = svEntryMod;
		}

		Spec_t spec;
		spec.m_svTarget = svTarget;
		spec.m_bPost = bPost;
		spec.m_nPriority = static_cast<int>(nPriority);
		spec.m_svModId = svModId;
		spec.m_Callback = callback;
		specs.push_back(spec);
	}

	std::vector<SQInteger> addedIds;

	for (const Spec_t& spec : specs)
	{
		SQInteger nId = 0;
		bool bAdded = false;
		const AddHookResult result = AddHookInternal(v, *reg, spec.m_svTarget, spec.m_bPost,
			spec.m_nPriority, spec.m_svModId, spec.m_Callback, &nId, &bAdded);

		if (result == AddHookResult::InvalidTarget || result == AddHookResult::Error)
		{
			for (const SQInteger nRemoveId : addedIds)
				RemoveHookById(v, *reg, nRemoveId);

			if (result == AddHookResult::InvalidTarget)
				return sq_throwerror(v, "Mod_RegisterManifest: hook target exists but is not a function");

			return sq_throwerror(v, "Mod_RegisterManifest: could not install hook");
		}

		if (bAdded)
			addedIds.push_back(nId);
	}

	sq_pushinteger(v, static_cast<SQInteger>(addedIds.size()));
	return 1;
}

static void ScriptHooks_RegisterFunctions(CSquirrelVM* const s)
{
	Script_RegisterFunction(s, "__r1d_ModHookDispatch", "Mod_HookDispatch",
		"Internal hook chain dispatcher", "void",
		"( string target, function original, var receiver, array args )", ".....", 5,
		Script_ModHookDispatch);

	Script_RegisterFunction(s, "Mod_AddHook", "Script_Mod_AddHook",
		"Add a pre/post hook to a script function or event by name; returns the hook id. "
		"Mod_AddHook( target, callback [, options | phase [, priority [, modId ]]] )",
		"int", "( string target, function callback, table|string|int options, int priority, string modId )",
		"......", -3, Script_Mod_AddHook);

	Script_RegisterFunction(s, "Mod_HookFunction", "Script_Mod_HookFunction",
		"Add a pre/post hook: Mod_HookFunction( target, phase, callback [, priority [, modId ]] )",
		"int", "( string target, string phase, function callback, int priority, string modId )",
		"......", -4, Script_Mod_HookFunction);

	Script_RegisterFunction(s, "Mod_RemoveHook", "Script_Mod_RemoveHook",
		"Remove one hook by its id; restores the original when it was the last hook.",
		"bool", "( int hookId )", ".i", 2, Script_Mod_RemoveHook);

	Script_RegisterFunction(s, "Mod_RemoveModHooks", "Script_Mod_RemoveModHooks",
		"Remove every hook registered by a mod id; returns the number removed.",
		"int", "( string modId )", ".s", 2, Script_Mod_RemoveModHooks);

	Script_RegisterFunction(s, "Mod_RegisterManifest", "Script_Mod_RegisterManifest",
		"Install hooks from a manifest table: { id=, hooks={ {target=, callback=, phase=, priority=, mod=} } }.",
		"int", "( table manifest )", "..", 2, Script_Mod_RegisterManifest);

	Script_RegisterFunction(s, "Mod_ClearHooks", "Script_Mod_ClearHooks",
		"Remove every hook in this VM and restore original functions.",
		"int", "()", ".", 1, Script_Mod_ClearHooks);
}

//-----------------------------------------------------------------------------
// Lifecycle
//-----------------------------------------------------------------------------
static void ResetRegistryWithRelease(HSQUIRRELVM v, ContextRegistry& reg)
{
	if (v)
	{
		for (auto& pair : reg.m_Targets)
		{
			TargetState& target = pair.second;

			for (HookEntry& entry : target.m_Hooks)
				ReleaseObject(v, entry.m_Callback);

			ReleaseObject(v, target.m_Original);
			ReleaseObject(v, target.m_Wrapper);
		}

		ReleaseObject(v, reg.m_Factory);
	}

	reg.m_Targets.clear();
	reg.m_pVM = nullptr;
	reg.m_bFactoryValid = false;
	sq_resetobject(&reg.m_Factory);
	reg.m_nNextHookId = 1;
	reg.m_nNextOrder = 1;
}
}

void ScriptHooks_OnVMCreated(CSquirrelVM* const s)
{
	if (!s)
		return;

	ContextRegistry* const reg = RegistryForContext(s->GetContext());

	if (!reg)
		return;

	// A new VM never inherits hooks from an earlier VM of this context.
	ResetRegistryWithRelease(nullptr, *reg);
	reg->m_pVM = s;
}

void ScriptHooks_OnVMDestroyed(CSquirrelVM* const s)
{
	if (!s)
		return;

	ContextRegistry* const reg = RegistryForContext(s->GetContext());

	if (!reg)
		return;

	ResetRegistryWithRelease(s->GetVM(), *reg);
}

void ScriptHooks_OnFrame(CSquirrelVM* const s)
{
	if (!s)
		return;

	ContextRegistry* const reg = RegistryForContext(s->GetContext());

	if (!reg || !reg->m_pVM || reg->m_pVM != s)
		return;

	HSQUIRRELVM const v = s->GetVM();

	if (!v)
		return;

	for (auto& pair : reg->m_Targets)
	{
		TargetState& target = pair.second;

		if (target.m_bInstalled)
			continue;

		// Pending target: resolves when a later script defines it. Missing
		// and non-callable values stay pending without logging per frame.
		InstallTarget(v, *reg, target);
	}
}

ON_DLL_LOAD("launcher.dll", VScriptHooksNatives, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &ScriptHooks_RegisterFunctions);
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &ScriptHooks_RegisterFunctions);
	Script_AddRegisterCallback(SQCONTEXT::UI, &ScriptHooks_RegisterFunctions);
});
