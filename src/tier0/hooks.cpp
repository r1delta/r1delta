// Derived from IonLauncher hooks (MIT, Copyright (c) 2021 R2Northstar).
#include "core/stdafx.h"
#include "tier0/hooks.h"

namespace HookSys
{
static HookRegistration* s_hooks = nullptr;

bool ModuleMatches(const char* declaration, const char* name)
{
	return _stricmp(declaration, name) == 0;
}

const char* TargetModule(const Target& target)
{
	if (target.module[0]) return target.module;
	static const auto executable = []
	{
		std::array<char, MAX_PATH> name{};
		const DWORD length = GetModuleFileNameA(nullptr, name.data(), static_cast<DWORD>(name.size()));
		if (!length || length >= name.size())
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot determine the executable module for a hook\n");
		if (const char* base = strrchr(name.data(), '\\'))
			memmove(name.data(), base + 1, strlen(base + 1) + 1);
		return name;
	}();
	return executable.data();
}

// A bounded scan is required here: signatures may begin with wildcards or end
// at a section boundary. Inspect PE executable sections, including duplicate names.
static void* ResolveSignature(const char* name, CModule& module, const Target& target)
{
	if (!target.length)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: signature not found in %s\n", name, module.GetModuleName().c_str());
	size_t nAnchor = 0;
	while (nAnchor < target.length && target.mask[nAnchor] != 'x') ++nAnchor;
	if (nAnchor == target.length)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: signature is ambiguous (no concrete bytes)\n", name);

	const auto* pHeaders = module.GetNTHeaders();
	const auto* pSections = IMAGE_FIRST_SECTION(pHeaders);
	const uint8* pFound = nullptr;
	for (WORD section = 0; section < pHeaders->FileHeader.NumberOfSections; ++section)
	{
		const auto& header = pSections[section];
		if (!(header.Characteristics & IMAGE_SCN_MEM_EXECUTE) || header.VirtualAddress >= module.GetModuleSize()) continue;
		const size_t nAvailable = module.GetModuleSize() - header.VirtualAddress;
		const size_t nSectionSize = header.Misc.VirtualSize ? header.Misc.VirtualSize : header.SizeOfRawData;
		const size_t nSize = nSectionSize < nAvailable ? nSectionSize : nAvailable;
		if (target.length > nSize) continue;
		const auto* pBase = reinterpret_cast<const uint8*>(module.GetModuleBase() + header.VirtualAddress);
		const uint8* pCursor = pBase + nAnchor;
		const uint8* const pEnd = pCursor + nSize - target.length + 1;
		while (pCursor < pEnd)
		{
			const auto* pHit = static_cast<const uint8*>(memchr(pCursor, target.pattern[nAnchor], pEnd - pCursor));
			if (!pHit) break;
			const uint8* const pCandidate = pHit - nAnchor;
			size_t i = nAnchor + 1;
			for (; i < target.length; ++i)
				if (target.mask[i] == 'x' && pCandidate[i] != target.pattern[i]) break;
			if (i == target.length)
			{
				if (pFound)
					Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: signature is ambiguous in %s\n", name, module.GetModuleName().c_str());
				pFound = pCandidate;
			}
			pCursor = pHit + 1;
		}
	}
	if (!pFound)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: signature not found in %s\n", name, module.GetModuleName().c_str());
	return const_cast<uint8*>(pFound);
}

void* ResolveTarget(const char* name, CModule& module, const Target& target)
{
	void* address = nullptr;
	if (target.kind == TargetKind::Offset)
	{
		if (target.rva >= module.GetModuleSize() || target.length > module.GetModuleSize() - target.rva)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: offset is outside the module %s\n", name, module.GetModuleName().c_str());
		address = target.length ?
			module.GetCheckedRVA_Impl(target.rva, target.pattern, target.mask, target.length, name).RCast<void*>() :
			module.Offset(target.rva).RCast<void*>();
	}
	else if (target.kind == TargetKind::Signature)
		address = ResolveSignature(name, module, target);
	else if (target.kind == TargetKind::Export)
	{
		address = reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(module.GetModuleBase()), target.exportName));
		if (!address)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: export %s not found in %s\n", name, target.exportName, module.GetModuleName().c_str());
	}
	else
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: function address requires an offset, signature or export\n", name);
	LogFunAdr(name, address);
	return address;
}

HookRegistration MakeDeclaration(const char* name, const char*, const Target& target, Descriptor descriptor, Predicate predicate)
{
	if (target.kind != TargetKind::Module || !descriptor.importSlot)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: module-only address requires an import slot\n", name);
	return HookRegistration(name, TargetModule(target), descriptor, predicate);
}

HookRegistration::HookRegistration(const char* pName, const char* pModule, Descriptor hookDescriptor, Predicate pPredicate)
	: name(pName), module(pModule), descriptor(hookDescriptor), predicate(pPredicate)
{
	HookRegistration** link = &s_hooks;
	while (*link && strcmp((*link)->name, pName) < 0) link = &(*link)->next;
	next = *link;
	*link = this;
}

const HookRegistration* FirstHook() { return s_hooks; }

static void CheckResult(LONG result, const char* operation, const char* name)
{
	if (result != NO_ERROR)
	{
		DetourTransactionAbort();
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: %s failed (error %ld)\n", name, operation, result);
	}
}

static void WriteImportSlot(HookRegistration& hook, void* value)
{
	DWORD oldProtection = 0;
	if (!VirtualProtect(hook.importSlot, sizeof(void*), PAGE_READWRITE, &oldProtection))
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: cannot make import slot writable (error %lu)\n", hook.name, GetLastError());
	InterlockedExchangePointer(reinterpret_cast<PVOID volatile*>(hook.importSlot), value);
	DWORD ignored = 0;
	if (!VirtualProtect(hook.importSlot, sizeof(void*), oldProtection, &ignored))
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: cannot restore import protection (error %lu)\n", hook.name, GetLastError());
}

static bool AttachImport(HookRegistration& hook)
{
	if (!*hook.descriptor.importSlot)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: unresolved import slot\n", hook.name);
	hook.importSlot = *hook.descriptor.importSlot;
	for (const HookRegistration* other = s_hooks; other; other = other->next)
		if (other != &hook && other->attached.load() && other->importSlot == hook.importSlot)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hooks %s and %s target the same import slot\n", other->name, hook.name);
	MEMORY_BASIC_INFORMATION memory{};
	if (!VirtualQuery(hook.importSlot, &memory, sizeof(memory)) || memory.State != MEM_COMMIT ||
		(memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: import slot is not readable\n", hook.name);
	hook.allocationBase = memory.AllocationBase;
	hook.target = *hook.importSlot;
	if (!hook.target || hook.target == hook.descriptor.replacement)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: invalid or duplicate import target\n", hook.name);
	*hook.descriptor.original = hook.target;
	WriteImportSlot(hook, hook.descriptor.replacement);
	hook.attached.store(true);
	return true;
}

void AttachModule(const char* name, CModule& module)
{
	bool hasDetours = false;
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
	{
		if (hook->next && strcmp(hook->name, hook->next->name) == 0)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Duplicate hook name %s\n", hook->name);
		if (!ModuleMatches(hook->module, name)) continue;
		hook->moduleBase.store(static_cast<uintp>(module.GetModuleBase()));
		if (hook->descriptor.memberThisAdjustment != 0)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: member replacement requires a different this subobject (adjustment %d)\n", hook->name, hook->descriptor.memberThisAdjustment);
		hook->selected = !hook->predicate || hook->predicate();
		if (!hook->selected || hook->attached.load()) continue;
		if (!hook->descriptor.original || !hook->descriptor.replacement)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: invalid descriptor\n", hook->name);
		if (hook->descriptor.importSlot) continue;
		hook->target = *hook->descriptor.original;
		if (!hook->target)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: original function was not bound\n", hook->name);
		MEMORY_BASIC_INFORMATION memory{};
		if (!VirtualQuery(hook->target, &memory, sizeof(memory)) || memory.State != MEM_COMMIT)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: original function is not mapped\n", hook->name);
		hook->allocationBase = memory.AllocationBase;
		for (HookRegistration* other = s_hooks; other != hook; other = other->next)
		{
			if ((other->attached.load() || (other->selected && ModuleMatches(other->module, name))) &&
				!other->descriptor.importSlot && other->target == hook->target)
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hooks %s and %s target the same function\n", other->name, hook->name);
		}
		hasDetours = true;
	}
	if (hasDetours)
	{
		CheckResult(DetourTransactionBegin(), "transaction begin", name);
		CheckResult(DetourUpdateThread(GetCurrentThread()), "thread update", name);
		for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
		{
			if (ModuleMatches(hook->module, name) && hook->selected && !hook->attached.load() && !hook->descriptor.importSlot)
				CheckResult(DetourAttach(hook->descriptor.original, hook->descriptor.replacement), "attach", hook->name);
		}
		CheckResult(DetourTransactionCommit(), "transaction commit", name);
	}
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
	{
		if (!ModuleMatches(hook->module, name) || !hook->selected || hook->attached.load()) continue;
		if (hook->descriptor.importSlot) AttachImport(*hook);
		else hook->attached.store(true);
	}
}

void DetachModule(const char* name)
{
	bool hasDetours = false;
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
		if (ModuleMatches(hook->module, name) && hook->attached.load() && !hook->descriptor.importSlot) hasDetours = true;
	if (hasDetours)
	{
		CheckResult(DetourTransactionBegin(), "detach transaction begin", name);
		CheckResult(DetourUpdateThread(GetCurrentThread()), "detach thread update", name);
		for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
			if (ModuleMatches(hook->module, name) && hook->attached.load() && !hook->descriptor.importSlot)
				CheckResult(DetourDetach(hook->descriptor.original, hook->descriptor.replacement), "detach", hook->name);
		CheckResult(DetourTransactionCommit(), "detach transaction commit", name);
	}
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
	{
		if (!ModuleMatches(hook->module, name) || !hook->attached.load()) continue;
		if (hook->descriptor.importSlot)
		{
			if (*hook->importSlot != hook->descriptor.replacement)
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: import changed before detach\n", hook->name);
			WriteImportSlot(*hook, hook->target);
		}
		hook->attached.store(false);
	}
}

void ForgetModule(const char* name, uintp unloadedBase)
{
	// Never read or detach code/slots in the image being unmapped. External
	// live slots/forwarded function targets must be restored before forgetting.
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
	{
		const bool ownerUnloaded = ModuleMatches(hook->module, name);
		const bool storageUnloaded = reinterpret_cast<uintp>(hook->allocationBase) == unloadedBase;
		if (!ownerUnloaded && !storageUnloaded) continue;
		if (hook->attached.load() && hook->descriptor.importSlot && !storageUnloaded)
		{
			MEMORY_BASIC_INFORMATION memory{};
			if (VirtualQuery(hook->importSlot, &memory, sizeof(memory)) && memory.State == MEM_COMMIT &&
				memory.AllocationBase == hook->allocationBase && !(memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
			{
				if (*hook->importSlot != hook->descriptor.replacement)
					Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: external import changed before owner unload\n", hook->name);
				WriteImportSlot(*hook, hook->target);
			}
		}
		else if (hook->attached.load() && !hook->descriptor.importSlot && !storageUnloaded)
		{
			MEMORY_BASIC_INFORMATION memory{};
			if (VirtualQuery(hook->target, &memory, sizeof(memory)) && memory.State == MEM_COMMIT &&
				memory.AllocationBase == hook->allocationBase && !(memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
			{
				CheckResult(DetourTransactionBegin(), "forwarded unload transaction begin", hook->name);
				CheckResult(DetourUpdateThread(GetCurrentThread()), "forwarded unload thread update", hook->name);
				CheckResult(DetourDetach(hook->descriptor.original, hook->descriptor.replacement), "forwarded unload detach", hook->name);
				CheckResult(DetourTransactionCommit(), "forwarded unload transaction commit", hook->name);
			}
		}
		// Detours has no safe free-trampoline-without-reading-target operation.
		// Native unload abandons its trampoline until exit, never reusing it.
		hook->attached.store(false);
		if (ownerUnloaded) hook->moduleBase.store(0);
		hook->selected = false;
		hook->target = nullptr;
		hook->importSlot = nullptr;
		hook->allocationBase = nullptr;
		if (hook->descriptor.importSlot) *hook->descriptor.importSlot = nullptr;
		*hook->descriptor.original = nullptr;
	}
}

// Called by the loader-serialized public RefreshHook entry point.
bool RefreshImportHook(const char* name)
{
	for (HookRegistration* hook = s_hooks; hook; hook = hook->next)
	{
		if (strcmp(hook->name, name) != 0) continue;
		if (!hook->descriptor.importSlot)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: runtime refresh requires an import descriptor\n", name);
		const bool enabled = hook->moduleBase.load() && (!hook->predicate || hook->predicate());
		if (!hook->moduleBase.load()) { SetLastError(ERROR_MOD_NOT_FOUND); return false; }
		if (enabled && !hook->attached.load()) return AttachImport(*hook);
		else if (!enabled && hook->attached.load())
		{
			if (*hook->importSlot != hook->descriptor.replacement)
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Hook %s: import changed before refresh\n", name);
			WriteImportSlot(*hook, hook->target);
			hook->attached.store(false);
		}
		return true;
	}
	Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot refresh unregistered hook %s\n", name);
	return false;
}
}
