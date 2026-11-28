// Derived from IonLauncher callbacks (MIT, Copyright (c) 2021 R2Northstar).
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/callbacks.h"
#include "tier0/hooks.h"
#include "common/wpatch.h"
#include <TlHelp32.h>
#include <memory>

namespace HookSys
{
static DllCallback* s_callbacks = nullptr;
static void* s_notificationCookie = nullptr;
static bool s_shutdown = false;

struct ModuleRecord
{
	std::string name;
	uintp base = 0;
	CModule owned{};
	CModule* module = nullptr;
	bool processing = false;
	bool processed = false;
	ModuleRecord* previousLoaded = nullptr;
	ModuleRecord* nextLoaded = nullptr;
};
static ModuleRecord* s_lastLoaded = nullptr;
static std::vector<std::unique_ptr<ModuleRecord>>& Modules()
{
	static std::vector<std::unique_ptr<ModuleRecord>> modules;
	return modules;
}

// Explicit SDK entry points take the loader lock first. Native notifications
// already hold it. No private mutex can invert the loader lock on another thread.
class LoaderLock
{
	using Lock = NTSTATUS(NTAPI*)(ULONG, ULONG*, ULONG_PTR*);
	using Unlock = NTSTATUS(NTAPI*)(ULONG, ULONG_PTR);
	Unlock unlock;
	ULONG_PTR cookie = 0;
public:
	LoaderLock()
	{
		const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
		const auto lock = reinterpret_cast<Lock>(GetProcAddress(ntdll, "LdrLockLoaderLock"));
		unlock = reinterpret_cast<Unlock>(GetProcAddress(ntdll, "LdrUnlockLoaderLock"));
		ULONG disposition = 0;
		if (!lock || !unlock || lock(0, &disposition, &cookie) < 0)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot serialize SDK DLL callbacks with the Windows loader\n");
	}
	~LoaderLock()
	{
		const DWORD lastError = GetLastError();
		if (unlock(0, cookie) < 0)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot release SDK loader lock\n");
		SetLastError(lastError);
	}
};

DllCallback::DllCallback(const char* pModule, const char* pTag, const char* pDependencies, Side callbackSide, Event callbackEvent, Callback pCallback)
	: module(pModule), tag(pTag), dependencies(pDependencies), side(callbackSide), event(callbackEvent), callback(pCallback)
{
	DllCallback** link = &s_callbacks;
	while (*link && strcmp((*link)->tag, pTag) < 0) link = &(*link)->next;
	next = *link;
	*link = this;
}

bool MatchesSide(Side side)
{
	return side == Side::All || (side == Side::Dedicated ? IsDedicated() : !IsDedicated());
}

static DllCallback* FindDependency(std::string_view tag, const DllCallback& owner)
{
	for (DllCallback* callback = s_callbacks; callback; callback = callback->next)
		if (tag == callback->tag && MatchesSide(callback->side)) return callback;
	Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL callback %s (%s): missing or side-disabled dependency '%.*s'\n",
		owner.tag, owner.module, static_cast<int>(tag.size()), tag.data());
	return nullptr;
}

static void RunCallback(DllCallback& callback, ModuleRecord& record)
{
	if (callback.called) return;
	if (callback.visiting)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL callback dependency cycle at %s (%s)\n", callback.tag, callback.module);
	callback.visiting = true;
	std::string_view dependencies(callback.dependencies);
	while (!dependencies.empty())
	{
		const size_t begin = dependencies.find_first_not_of(" (),\t\r\n");
		if (begin == std::string_view::npos) break;
		dependencies.remove_prefix(begin);
		const size_t end = dependencies.find_first_of(" (),\t\r\n");
		const std::string_view tag = dependencies.substr(0, end);
		DllCallback* dependency = FindDependency(tag, callback);
		if (dependency->event != Event::Load)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL callback %s: dependency %s is an unload callback\n", callback.tag, dependency->tag);
		if (!dependency->called)
		{
			if (!ModuleMatches(dependency->module, record.name.c_str()))
			{
				ProcessModule(dependency->module);
				if (!dependency->called)
					Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL callback %s (%s): dependency %s in %s has not run; load that DLL first\n",
						callback.tag, callback.module, dependency->tag, dependency->module);
			}
			else RunCallback(*dependency, record);
		}
		if (end == std::string_view::npos) break;
		dependencies.remove_prefix(end);
	}
	callback.callback(*record.module);
	callback.called = true;
	callback.visiting = false;
}

static void RunLoadCallbacks(ModuleRecord& record)
{
	for (DllCallback* callback = s_callbacks; callback; callback = callback->next)
	{
		if (!MatchesSide(callback->side)) continue;
		for (DllCallback* other = callback->next; other && strcmp(other->tag, callback->tag) == 0; other = other->next)
			if (MatchesSide(other->side))
				Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Duplicate DLL callback tag %s\n", callback->tag);
		if (callback->event == Event::Load && ModuleMatches(callback->module, record.name.c_str())) RunCallback(*callback, record);
	}
}

static ModuleRecord* FindRecord(const char* name)
{
	for (auto& record : Modules())
		if (_stricmp(record->name.c_str(), name) == 0) return record.get();
	return nullptr;
}

static void ProcessMapped(const wchar_t* wideName, size_t length, uintp base)
{
	if (s_shutdown) return;
	char name[MAX_PATH];
	if (length >= MAX_PATH)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL base name exceeds SDK callback limit\n");
	for (size_t i = 0; i < length; ++i)
	{
		// Registrations use ASCII base names. Non-ASCII DLLs can still get WPatches.
		if (wideName[i] > 127)
		{
			WPatch_ApplyToModule(wideName, length, base);
			return;
		}
		name[i] = static_cast<char>(wideName[i]);
	}
	name[length] = '\0';
	CModule* gameModule = GameModule_FindByName(wideName, length);
	bool interested = gameModule != nullptr;
	for (DllCallback* callback = s_callbacks; callback && !interested; callback = callback->next)
		interested = ModuleMatches(callback->module, name);
	for (const HookRegistration* hook = FirstHook(); hook && !interested; hook = hook->next)
		interested = ModuleMatches(hook->module, name);
	if (!interested)
	{
		// Third-party/OS DLLs (e.g. AudioDevProps2.dll from ASUS/Nahimic) can be
		// mapped at multiple bases under the same basename simultaneously. Don't
		// track or fatal-error on unrelated modules.
		WPatch_ApplyToModule(wideName, length, base);
		return;
	}
	ModuleRecord* record = FindRecord(name);
	if (!record)
	{
		auto entry = std::make_unique<ModuleRecord>();
		entry->name = name;
		record = entry.get();
		Modules().push_back(std::move(entry));
	}
	if (record->base == base && record->processed) return;
	if (record->processing)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL callback dependency cycle or reentrant dispatch for %s\n", name);
	if (record->base && record->base != base)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL %s reloaded without an unload notification\n", name);
	record->processing = true;
	record->base = base;
	WPatch_ApplyToModule(wideName, length, base);
	record->module = gameModule;
	if (!record->module) record->module = &record->owned;
	record->module->InitFromBase(base);
	RunLoadCallbacks(*record);
	AttachModule(name, *record->module);
	record->processed = true;
	record->processing = false;
	record->previousLoaded = s_lastLoaded;
	if (s_lastLoaded) s_lastLoaded->nextLoaded = record;
	s_lastLoaded = record;
}

static void ForgetMapped(const wchar_t* name, size_t length, uintp base)
{
	for (auto& record : Modules())
	{
		if (record->base != base) continue;
		if (record->processing)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "DLL %s unloaded during its load callbacks\n", record->name.c_str());
		ForgetModule(record->name.c_str(), base);
		for (DllCallback* callback = s_callbacks; callback; callback = callback->next)
			if (ModuleMatches(callback->module, record->name.c_str())) callback->called = false;
		if (record->module) record->module->MarkUnloaded();
		record->base = 0;
		record->processed = false;
		if (record->previousLoaded) record->previousLoaded->nextLoaded = record->nextLoaded;
		if (record->nextLoaded) record->nextLoaded->previousLoaded = record->previousLoaded;
		else s_lastLoaded = record->previousLoaded;
		record->previousLoaded = nullptr;
		record->nextLoaded = nullptr;
		return;
	}
	if (CModule* module = GameModule_FindByName(name, length))
		if (module->GetModuleBase() == base) module->MarkUnloaded();
}

struct LoaderString { USHORT length; USHORT maximumLength; PWSTR buffer; };
struct NotificationData
{
	ULONG flags;
	const LoaderString* fullName;
	const LoaderString* baseName;
	void* base;
	ULONG imageSize;
};
using Notify = VOID(CALLBACK*)(ULONG, const NotificationData*, void*);
using RegisterNotification = NTSTATUS(NTAPI*)(ULONG, Notify, void*, void**);
using UnregisterNotification = NTSTATUS(NTAPI*)(void*);
static VOID CALLBACK DllNotification(ULONG reason, const NotificationData* data, void*)
{
	if (reason == 1) ProcessMapped(data->baseName->buffer, data->baseName->length / sizeof(wchar_t), reinterpret_cast<uintp>(data->base));
	else if (reason == 2) ForgetMapped(data->baseName->buffer, data->baseName->length / sizeof(wchar_t), reinterpret_cast<uintp>(data->base));
}

void ProcessModule(const char* name)
{
	LoaderLock guard;
	const HMODULE module = GetModuleHandleA(name);
	if (!module) return;
	wchar_t wideName[MAX_PATH];
	const int length = MultiByteToWideChar(CP_ACP, 0, name, -1, wideName, MAX_PATH);
	if (!length)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot convert DLL callback name %s\n", name);
	ProcessMapped(wideName, static_cast<size_t>(length - 1), reinterpret_cast<uintp>(module));
}

bool RefreshImportHook(const char* name);
bool RefreshHook(const char* name)
{
	LoaderLock guard;
	return !s_shutdown && RefreshImportHook(name);
}

void Initialize()
{
	LoaderLock guard;
	if (s_notificationCookie) return;
	s_shutdown = false;
	const auto registerNotification = reinterpret_cast<RegisterNotification>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
	if (!registerNotification || registerNotification(0, &DllNotification, nullptr, &s_notificationCookie) < 0)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to register SDK DLL load notifications\n");
	const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
	if (snapshot == INVALID_HANDLE_VALUE)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot enumerate loaded modules (error %lu)\n", GetLastError());
	MODULEENTRY32W entry{};
	entry.dwSize = sizeof(entry);
	BOOL more = Module32FirstW(snapshot, &entry);
	while (more)
	{
		ProcessMapped(entry.szModule, wcslen(entry.szModule), reinterpret_cast<uintp>(entry.modBaseAddr));
		more = Module32NextW(snapshot, &entry);
	}
	const DWORD error = GetLastError();
	CloseHandle(snapshot);
	if (error != ERROR_NO_MORE_FILES)
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Cannot finish loaded module enumeration (error %lu)\n", error);
}

static void RunUnloadReverse(DllCallback* callback, ModuleRecord& record)
{
	if (!callback) return;
	RunUnloadReverse(callback->next, record);
	if (callback->event == Event::Unload && MatchesSide(callback->side) && ModuleMatches(callback->module, record.name.c_str()))
		callback->callback(*record.module);
}

void Shutdown()
{
	LoaderLock guard;
	if (s_shutdown) return;
	s_shutdown = true;
	if (s_notificationCookie)
	{
		const auto unregisterNotification = reinterpret_cast<UnregisterNotification>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrUnregisterDllNotification"));
		if (!unregisterNotification || unregisterNotification(s_notificationCookie) < 0)
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to unregister SDK DLL load notifications\n");
		s_notificationCookie = nullptr;
	}
	// No cleanup may call through an SDK trampoline after this pass.
	for (ModuleRecord* record = s_lastLoaded; record; record = record->previousLoaded)
		if (record->base && record->module) DetachModule(record->name.c_str());
	for (ModuleRecord* record = s_lastLoaded; record; record = record->previousLoaded)
	{
		if (record->base && record->module) RunUnloadReverse(s_callbacks, *record);
		record->processed = false;
		record->nextLoaded = nullptr;
	}
	s_lastLoaded = nullptr;
	for (DllCallback* callback = s_callbacks; callback; callback = callback->next) callback->called = false;
}
}
