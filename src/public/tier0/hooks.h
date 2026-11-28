// Derived from IonLauncher hooks (MIT, Copyright (c) 2021 R2Northstar).
// See license/thirdpartylegalnotices.txt for the source revision and license.
#pragma once

#include "tier0/platform.h"
#include "tier0/callbacks.h"
#include "tier0/hook_address.h"
#include <atomic>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>
#include <intrin.h>

namespace HookSys
{
struct Descriptor
{
	void** original;
	void* replacement;
	void*** importSlot = nullptr;
	// MSVC x64 multiple-inheritance member pointers carry a this adjustment.
	// Replacements implement the exact native receiver and must not adjust it.
	int memberThisAdjustment = 0;
};

// Resolved by a load callback before detours attach; patches declare any binding dependencies.
const char* TargetModule(const Target& target);
void* ResolveTarget(const char* name, CModule& module, const Target& target);

template<class T> struct MemberFunctionTraits;
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A...)>
{
	using Function = R(*)(C*, A...);
};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A...) const>
{
	using Function = R(*)(const C*, A...);
};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A..., ...)>
{
	using Function = R(*)(C*, A..., ...);
};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A..., ...) const>
{
	using Function = R(*)(const C*, A..., ...);
};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A...) noexcept> : MemberFunctionTraits<R(C::*)(A...)> {};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A...) const noexcept> : MemberFunctionTraits<R(C::*)(A...) const> {};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A..., ...) noexcept> : MemberFunctionTraits<R(C::*)(A..., ...)> {};
template<class C, class R, class... A> struct MemberFunctionTraits<R(C::*)(A..., ...) const noexcept> : MemberFunctionTraits<R(C::*)(A..., ...) const> {};

namespace Detail
{
template<class T, class R> Descriptor MakeDescriptor(T* original, R replacement)
{
	static_assert(std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>, "Hook requires an original function pointer");
	Descriptor result{ reinterpret_cast<void**>(original), nullptr };
	if constexpr (std::is_member_function_pointer_v<R>)
	{
		static_assert(std::is_same_v<T, typename MemberFunctionTraits<R>::Function>,
			"Member hook signature must match the original including its typed receiver");
		// These are direct, NONVIRTUAL implementation methods, not pointers to
		// native virtual slots. A virtual member pointer names a dispatch thunk.
		// The supported MSVC x64 representations are entry or entry + int adjust.
		static_assert(sizeof(R) == sizeof(void*) || sizeof(R) == 2 * sizeof(void*),
			"Member hooks do not support virtual-inheritance member pointers");
		std::memcpy(&result.replacement, &replacement, sizeof(result.replacement));
		if constexpr (sizeof(R) > sizeof(void*))
			std::memcpy(&result.memberThisAdjustment, reinterpret_cast<const char*>(&replacement) + sizeof(void*), sizeof(result.memberThisAdjustment));
	}
	else if constexpr (std::is_class_v<R>)
	{
		static_assert(std::is_empty_v<R> && std::is_convertible_v<R, T>,
			"Hook lambda must be captureless and match the exact native signature");
		const T function = replacement;
		result.replacement = reinterpret_cast<void*>(function);
	}
	else
	{
		static_assert(std::is_same_v<T, R>, "Hook replacement must match the original function signature");
		result.replacement = reinterpret_cast<void*>(replacement);
	}
	return result;
}
} // namespace Detail

// The variable holds the IAT slot address, resolved only after imports are bound.
template<class T, class R> Descriptor Import(void*** slot, T* original, R replacement)
{
	Descriptor result = Detail::MakeDescriptor(original, replacement);
	result.importSlot = slot;
	return result;
}

struct HookRegistration
{
	HookRegistration(const char* pName, const char* pModule, Descriptor hookDescriptor, Predicate pPredicate = nullptr);
	const char* name;
	const char* module;
	Descriptor descriptor;
	Predicate predicate;
	HookRegistration* next = nullptr;
	std::atomic<bool> attached{ false };
	std::atomic<uintp> moduleBase{ 0 };
	void* target = nullptr;
	void** importSlot = nullptr;
	void* allocationBase = nullptr;
	bool selected = false;
};

// Lifecycle calls below are serialized by the Windows loader lock.
void AttachModule(const char* name, CModule& module);
void DetachModule(const char* name);
void ForgetModule(const char* name, uintp unloadedBase);
bool RefreshHook(const char* name);
const HookRegistration* FirstHook();

// Self-contained hooks own their typed trampoline and inline replacement body.
// Out-of-line implementations share their typed original with the address resolver.
bool ModuleMatches(const char* declaration, const char* name);
struct AnyReturn { template<class T> operator T() const; };
struct HookPlaceholder
{
	template<class... A> AnyReturn Original(A&&...) const;
	void* ReturnAddress() const;
};
template<class T> struct LambdaTraits : LambdaTraits<decltype(&T::template operator()<HookPlaceholder>)> {};
template<class C, class R, class H, class... A> struct LambdaTraits<R(C::*)(H, A...) const>
{
	using Result = R;
	using Args = std::tuple<A...>;
};
template<class C, class R, class H, class... A> struct LambdaTraits<R(C::*)(H, A...)> : LambdaTraits<R(C::*)(H, A...) const> {};
template<class L, class = void> struct HookTraits : LambdaTraits<decltype(&L::operator())> {};
template<class L> struct HookTraits<L, std::void_t<decltype(&L::template operator()<HookPlaceholder>)>> : LambdaTraits<L> {};

template<class L, class R, class Tuple> struct LambdaHook;
template<class L, class R, class... A> struct LambdaHook<L, R, std::tuple<A...>>
{
	using Function = R(*)(A...);
	inline static LambdaHook* instance = nullptr;
	Function original = nullptr;
	Target target;
	L lambda;
	HookRegistration registration;
	DllCallback binding;
	struct Invocation
	{
		Function original;
		void* returnAddress;
		template<class... Args> R Original(Args&&... args) const { return original(std::forward<Args>(args)...); }
		void* ReturnAddress() const { return returnAddress; }
	};
	static R Dispatch(A... args)
	{
		Invocation hook{ instance->original, _ReturnAddress() };
		return instance->lambda(hook, std::forward<A>(args)...);
	}
	static void Bind(CModule& module)
	{
		instance->original = reinterpret_cast<Function>(ResolveTarget(instance->registration.name, module, instance->target));
	}
	LambdaHook(const char* pName, const char* pBindingTag, Target hookTarget, L callback, Predicate predicate)
		: target(hookTarget), lambda(callback), registration(pName, TargetModule(hookTarget), Detail::MakeDescriptor(&original, &Dispatch), predicate),
		  binding(registration.module, pBindingTag, "", Side::All, Event::Load, &Bind)
	{
		static_assert(std::is_empty_v<L>, "Hook lambda must be captureless");
		instance = this;
	}
};

template<class Tag> struct AddressHook
{
	inline static AddressHook* instance = nullptr;
	Target target;
	HookRegistration registration;
	DllCallback binding;
	static void Bind(CModule& module)
	{
		*instance->registration.descriptor.original = ResolveTarget(instance->registration.name, module, instance->target);
	}
	AddressHook(const char* name, const char* bindingTag, Target hookTarget, Descriptor descriptor, Predicate predicate)
		: target(hookTarget), registration(name, TargetModule(hookTarget), descriptor, predicate),
		  binding(registration.module, bindingTag, "", Side::All, Event::Load, &Bind)
	{
		instance = this;
	}
};

template<class Tag, class T, class R>
auto MakeDeclaration(Tag, const char* name, const char* bindingTag, Target target, T* original, R replacement, Predicate predicate = nullptr)
{
	return AddressHook<Tag>(name, bindingTag, target, Detail::MakeDescriptor(original, replacement), predicate);
}
HookRegistration MakeDeclaration(const char* name, const char* bindingTag, const Target& target, Descriptor descriptor, Predicate predicate = nullptr);
template<class L>
auto MakeDeclaration(const char* name, const char* bindingTag, Target target, L lambda, Predicate predicate = nullptr)
{
	using Traits = HookTraits<L>;
	return LambdaHook<L, typename Traits::Result, typename Traits::Args>(name, bindingTag, target, lambda, predicate);
}
template<class Tag>
HookRegistration MakeDeclaration(Tag, const char* name, const char* bindingTag, Target target, Descriptor descriptor, Predicate predicate = nullptr)
{
	return MakeDeclaration(name, bindingTag, target, descriptor, predicate);
}
template<class Tag, class L>
auto MakeDeclaration(Tag, const char* name, const char* bindingTag, Target target, L lambda, Predicate predicate = nullptr)
{
	return MakeDeclaration(name, bindingTag, target, lambda, predicate);
}
} // namespace HookSys

#define DECLARE_HOOK(name, address, ...) \
	namespace { \
		static constexpr auto HOOKSYS_JOIN(s_hookAddress_, name) = HookSys::CompileAddress([] { return address; }); \
		static_assert(HOOKSYS_JOIN(s_hookAddress_, name).valid, "Hook " #name ": invalid module offset, byte signature or export"); \
		auto HOOKSYS_JOIN(s_hook_, name) = HookSys::MakeDeclaration([] {}, #name, "HookBinding_" #name, HOOKSYS_JOIN(s_hookAddress_, name).View(), __VA_ARGS__); \
	}
