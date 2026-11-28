// Derived from IonLauncher callbacks (MIT, Copyright (c) 2021 R2Northstar).
// See license/thirdpartylegalnotices.txt for the source revision and license.
#pragma once

#include "tier0/module.h"

namespace HookSys
{
enum class Side { All, Client, Dedicated };
enum class Event { Load, Unload };
using Predicate = bool(*)();
using Callback = void(*)(CModule&);

// Static registration only records metadata; side selection happens at dispatch.
// Load callbacks form one dependency graph; detours attach after it completes.
struct DllCallback
{
	DllCallback(const char* pModule, const char* pTag, const char* pDependencies,
		Side callbackSide, Event callbackEvent, Callback pCallback);
	const char* module;
	const char* tag;
	const char* dependencies;
	Side side;
	Event event;
	Callback callback;
	DllCallback* next = nullptr;
	bool called = false;
	bool visiting = false;
};

bool MatchesSide(Side side);
void ProcessModule(const char* moduleName);
void Initialize();
void Shutdown();
}

#define HOOKSYS_JOIN_IMPL(a, b) a##b
#define HOOKSYS_JOIN(a, b) HOOKSYS_JOIN_IMPL(a, b)
#define HOOKSYS_STRING_IMPL(...) #__VA_ARGS__
#define HOOKSYS_STRING(...) HOOKSYS_STRING_IMPL(__VA_ARGS__)
#define HOOKSYS_CALLBACK(dll, tag, deps, side, event, ...) \
	namespace { HookSys::DllCallback HOOKSYS_JOIN(s_dllCallback_, tag)( \
		dll, #tag, deps, HookSys::Side::side, HookSys::Event::event, +(__VA_ARGS__)); }

#define ON_DLL_LOAD(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", All, Load, __VA_ARGS__)
#define ON_DLL_LOAD_RELIESON(dll, tag, deps, ...) HOOKSYS_CALLBACK(dll, tag, HOOKSYS_STRING(deps), All, Load, __VA_ARGS__)
#define ON_DLL_LOAD_CLIENT(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", Client, Load, __VA_ARGS__)
#define ON_DLL_LOAD_CLIENT_RELIESON(dll, tag, deps, ...) HOOKSYS_CALLBACK(dll, tag, HOOKSYS_STRING(deps), Client, Load, __VA_ARGS__)
#define ON_DLL_LOAD_DEDI(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", Dedicated, Load, __VA_ARGS__)
#define ON_DLL_LOAD_DEDI_RELIESON(dll, tag, deps, ...) HOOKSYS_CALLBACK(dll, tag, HOOKSYS_STRING(deps), Dedicated, Load, __VA_ARGS__)
#define ON_DLL_UNLOAD(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", All, Unload, __VA_ARGS__)
#define ON_DLL_UNLOAD_CLIENT(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", Client, Unload, __VA_ARGS__)
#define ON_DLL_UNLOAD_DEDI(dll, tag, ...) HOOKSYS_CALLBACK(dll, tag, "", Dedicated, Unload, __VA_ARGS__)
