// Exercises the actual loader notification and Detours backend with an owned DLL.
#include "core/stdafx.h"
#include "core/init.h"
#include "common/wpatch.h"
#include "hook_member_fixture.h"
#include <cstdio>
#include <cstdarg>
#include <string>

namespace
{
constexpr const char* kFixture = "hook_lifecycle_fixture.dll";
using Function = int(*)(int);
using ProcessIdFunction = DWORD(WINAPI*)();
bool s_dedicated = false;
int s_failures = 0;
const char* s_expectedError = nullptr;
Function s_original = nullptr;
using ConsoleCodePage_t = DWORD(WINAPI*)();
ConsoleCodePage_t s_externalImportOriginal = nullptr;
const DWORD s_consoleCodePage = GetConsoleCP();
ProcessIdFunction s_importOriginal = nullptr;
int (*s_memberOriginal)(FixtureMemberReceiver*, int) = nullptr;
double (*s_scaleOriginal)(const FixtureMemberReceiver*, double, float) = nullptr;
int (*s_variadicOriginal)(FixtureMemberReceiver*, const char*, ...) = nullptr;
int (*s_multipleOriginal)(FixtureMultipleReceiver*, int) = nullptr;
void** s_externalImportSlot = nullptr;
void** s_importSlot = nullptr;
bool s_importEnabled = false;
int s_bindings = 0;
int s_hostBindings = 0;
int s_dependents = 0;
int s_clientBindings = 0;
int s_dedicatedBindings = 0;
int s_readyCallbacks = 0;
int s_unloads = 0;
void* s_expectedLambdaCaller = nullptr;
void* s_lambdaCaller = nullptr;

// A native entry in this executable proves bare signatures use the host module.
#pragma section(".text$hookfixture", read, execute)
__declspec(allocate(".text$hookfixture")) const unsigned char s_executableEntry[] =
{
	0x89, 0xC8,                         // mov eax, ecx
	0x69, 0xC0, 0x2B, 0x01, 0x00, 0x00, // imul eax, eax, 12Bh
	0x05, 0x31, 0x5B, 0x02, 0x00,       // add eax, 25B31h
	0xC3,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
};
const Function s_executableValue = reinterpret_cast<Function>(const_cast<unsigned char*>(s_executableEntry));

int StockValue(int value) { return (value * 7 + 3) ^ 0x55; }
__declspec(noinline) int CallLambda(Function function, int value)
{
	const int result = function(value);
	return result + 1;
}

void Check(bool condition, const char* message)
{
	if (condition) return;
	++s_failures;
	std::fprintf(stderr, "FAILED: %s\n", message);
}

ON_DLL_LOAD("hook_lifecycle_tests.exe", ZHostBinding, [](CModule&) { ++s_hostBindings; });
ON_DLL_LOAD_RELIESON("hook_lifecycle_fixture.dll", ADependentBinding, (ZFixtureBinding, ZHostBinding), [](CModule&)
{
	Check(s_bindings == s_dependents + 1, "binding dependency executes before dependent despite tag order");
	Check(s_hostBindings == 1, "cross-module dependency dispatches the already-mapped host once");
	++s_dependents;
});
ON_DLL_LOAD_RELIESON("hook_lifecycle_fixture.dll", ZFixtureBinding, HookBinding_FixtureFunction, [](CModule& module)
{
	++s_bindings;
	s_externalImportSlot = CModule::GetImportedSymbol(reinterpret_cast<QWORD>(GetModuleHandleW(nullptr)), "KERNEL32.dll", "GetConsoleCP", true).RCast<void**>();
	s_importSlot = CModule::GetImportedSymbol(module.GetModuleBase(), "KERNEL32.dll", "GetCurrentProcessId", true).RCast<void**>();
	s_importEnabled = false;
	Check(s_original && s_importSlot && s_externalImportSlot, "fixture export and real IAT slots resolve before hook attachment");
});
ON_DLL_LOAD_CLIENT_RELIESON("hook_lifecycle_fixture.dll", ZSideClient, ZFixtureBinding, [](CModule&)
{
	Check(s_bindings == s_clientBindings + 1, "client dependency resolves shared state before its side-specific consumer");
	++s_clientBindings;
});
ON_DLL_LOAD_DEDI_RELIESON("hook_lifecycle_fixture.dll", ZSideDedicated, ZFixtureBinding, [](CModule&)
{
	Check(s_bindings == s_dedicatedBindings + 1, "dedicated dependency resolves shared state before its side-specific consumer");
	++s_dedicatedBindings;
});
void CheckLoadReady()
{
	Check(s_bindings == s_dependents && s_bindings == s_readyCallbacks + 1, "explicit dependencies complete before their consumer");
	Check(s_dedicated ? s_dedicatedBindings == s_bindings && s_clientBindings == 0 : s_clientBindings == s_bindings && s_dedicatedBindings == 0,
		"runtime side filtering executes only matching callbacks");
	Check(s_original(5) == StockValue(5), "load callbacks execute before function detours attach");
	++s_readyCallbacks;
}
ON_DLL_LOAD_CLIENT_RELIESON("hook_lifecycle_fixture.dll", AClientReady, (ADependentBinding, ZSideClient),
	[](CModule&) { CheckLoadReady(); });
ON_DLL_LOAD_DEDI_RELIESON("hook_lifecycle_fixture.dll", ADedicatedReady, (ADependentBinding, ZSideDedicated),
	[](CModule&) { CheckLoadReady(); });
ON_DLL_UNLOAD("hook_lifecycle_fixture.dll", FixtureCleanup, [](CModule&)
{
	Check(s_original(5) == StockValue(5), "explicit shutdown detaches before cleanup");
	Check(GetConsoleCP() == s_consoleCodePage, "explicit shutdown restores the live host import before cleanup");
	++s_unloads;
});
DECLARE_HOOK(FixtureFunction, "hook_lifecycle_fixture.dll ! FixtureValue",
	&s_original, [](int value) -> int { return s_original(value) + 1000; });
DECLARE_HOOK(FixtureExternalImport, "hook_lifecycle_fixture.dll",
	HookSys::Import(&s_externalImportSlot, &s_externalImportOriginal,
		[]() -> DWORD { return s_externalImportOriginal() + 2000; }));
DECLARE_HOOK(FixtureDeferredImport, "hook_lifecycle_fixture.dll",
	HookSys::Import(&s_importSlot, &s_importOriginal,
		[]() -> DWORD { return s_importOriginal() + 100; }),
	[] { return s_importEnabled; });
DECLARE_HOOK(FixtureMemberFunction, "hook_lifecycle_fixture.dll ! FixtureMemberValue", &s_memberOriginal, &FixtureMemberReceiver::Transform);
DECLARE_HOOK(FixtureConstMemberFunction, "hook_lifecycle_fixture.dll ! FixtureMemberScale", &s_scaleOriginal, &FixtureMemberReceiver::Scale);
DECLARE_HOOK(FixtureVariadicMemberFunction, "hook_lifecycle_fixture.dll ! FixtureMemberVariadic", &s_variadicOriginal, &FixtureMemberReceiver::Variadic);
DECLARE_HOOK(FixtureMultipleMemberFunction, "hook_lifecycle_fixture.dll ! FixtureMultipleValue", &s_multipleOriginal, &FixtureMultipleReceiver::Transform);
DECLARE_HOOK(FixtureSignatureFunction,
	"hook_lifecycle_fixture.dll + ? C8 69 C0 27 ?? 00 00 05 31 7A 01 00 C3",
	[](auto& hook, int value) -> int { return hook.Original(value) + 3000; });
DECLARE_HOOK(ExecutableSignatureFunction,
	"89 C8 69 C0 2B 01 00 00 05 31 5B 02 00 C3",
	[](auto& hook, int value) -> int { return hook.Original(value) + 9000; });

constexpr auto kOffsetAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 0x0"; });
constexpr auto kCheckedAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 0x0 : 89 ? 69 C0 27 01 00 00 05 31 7A 01 00 C3"; });
constexpr auto kLambdaAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 0x0 : ??"; });
constexpr auto kWrongBytesAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 0x0 : CC"; });
constexpr auto kMissingAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + DE AD BE EF 51 6A 93 F8 24 7D 60 CA 0F BC 82 59"; });
constexpr auto kAmbiguousAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 89 C8 69 C0 27 01 00 00 05"; });
constexpr auto kSignatureAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + ? C8 69 C0 27 ?? 00 00 05 31 7A 01 00 C3"; });
constexpr auto kExactSignatureAddress = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll + 89 C8 69 C0 27 01 00 00 05 31 7A 01 00 C3"; });
static_assert(kOffsetAddress.valid && kCheckedAddress.valid && kLambdaAddress.valid &&
	kWrongBytesAddress.valid && kMissingAddress.valid && kAmbiguousAddress.valid &&
	kSignatureAddress.valid && kExactSignatureAddress.valid);
constexpr auto kMixedCaseOffset = HookSys::CompileAddress([] { return "Engine.DLL + 0XAbCd"; });
static_assert(kMixedCaseOffset.valid && kMixedCaseOffset.rva == 0xABCD);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + 0x"; }).valid);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + 0x10000000000000000"; }).valid);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + 0x1 :"; }).valid);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + 48 GG C3"; }).valid);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + 4 C3"; }).valid);
static_assert(!HookSys::CompileAddress([] { return "engine.dll + ?? ?"; }).valid);

void CheckResolvedAddresses(HMODULE handle)
{
	CModule module(reinterpret_cast<QWORD>(handle));
	const auto entry = GetProcAddress(handle, "FixtureSignatureValue");
	auto offset = kOffsetAddress.View();
	offset.rva = module.GetRVA(reinterpret_cast<QWORD>(entry));
	const auto resolvedOffset = reinterpret_cast<Function>(HookSys::ResolveTarget("FixtureOffset", module, offset));
	Check(resolvedOffset == reinterpret_cast<Function>(entry) && resolvedOffset(5) == 5 * 0x127 + 0x17A31,
		"module-relative offset resolves and executes the actual exported entry");
	auto checked = kCheckedAddress.View();
	checked.rva = offset.rva;
	const auto resolvedChecked = reinterpret_cast<Function>(HookSys::ResolveTarget("FixtureCheckedOffset", module, checked));
	Check(resolvedChecked == resolvedOffset && resolvedChecked(7) == 7 * 0x127 + 0x17A31,
		"checked offset accepts matching authored code with wildcard bytes");
	const auto exact = reinterpret_cast<Function>(HookSys::ResolveTarget("FixtureExactSignature", module, kExactSignatureAddress.View()));
	const auto wildcard = reinterpret_cast<Function>(HookSys::ResolveTarget("FixtureWildcardSignature", module, kSignatureAddress.View()));
	Check(exact == resolvedOffset && wildcard == resolvedOffset && wildcard(9) == 9 * 0x127 + 0x17A31,
		"exact and leading/interior wildcard signatures resolve the same real executable entry");
	const auto twin = reinterpret_cast<Function>(GetProcAddress(handle, "FixtureSignatureTwin"));
	Check(twin && twin(5) == 5 * 0x127 + 0x17A32, "ambiguous-signature fixture entries execute distinct native code");
	Check(GetProcAddress(handle, "FixtureDataSignature") != nullptr, "no-match signature is present in the DLL outside executable text");
}

void CheckLoaded(HMODULE module)
{
	const auto value = reinterpret_cast<Function>(GetProcAddress(module, "FixtureValue"));
	const auto signature = reinterpret_cast<Function>(GetProcAddress(module, "FixtureSignatureValue"));
	const auto lambda = reinterpret_cast<Function>(GetProcAddress(module, "FixtureLambdaValue"));
	const auto processId = reinterpret_cast<ProcessIdFunction>(GetProcAddress(module, "FixtureProcessId"));
	const auto member = reinterpret_cast<decltype(s_memberOriginal)>(GetProcAddress(module, "FixtureMemberValue"));
	const auto scale = reinterpret_cast<decltype(s_scaleOriginal)>(GetProcAddress(module, "FixtureMemberScale"));
	const auto variadic = reinterpret_cast<decltype(s_variadicOriginal)>(GetProcAddress(module, "FixtureMemberVariadic"));
	const auto multiple = reinterpret_cast<decltype(s_multipleOriginal)>(GetProcAddress(module, "FixtureMultipleValue"));
	FixtureMemberReceiver receiver{ 7, 0 };
	Check(member(&receiver, 3) == 4024 && receiver.calls == 1, "direct instance replacement preserves receiver and original side effects");
	Check(scale(&receiver, 1.5, 2.25f) == 16.25, "const member replacement preserves floating-point register arguments and result");
	Check(variadic(&receiver, "node", 11, 2.5, "tail") == 5028 && receiver.calls == 2,
		"variadic member replacement preserves mixed register and stack arguments");
	FixtureMultipleReceiver multipleReceiver{};
	multipleReceiver.left = 4;
	multipleReceiver.right = 9;
	multipleReceiver.value = 7;
	Check(multiple(&multipleReceiver, 3) == 6107 && multipleReceiver.left == 4 && multipleReceiver.right == 9,
		"multiple-inheritance member replacement uses the full native receiver without a wrapper");
	Check(value(5) == StockValue(5) + 1000, "calling the DLL export reaches the replacement and original trampoline");
	Check(CallLambda(lambda, 5) == (((5 * 11 + 5) ^ 0x33) + 701) && s_lambdaCaller == s_expectedLambdaCaller,
		"inline lambda preserves its native caller address and typed original across lifecycle transitions");
	Check(signature(5) == 5 * 0x127 + 0x17A31 + 3000,
		"signature-addressed export reaches its inline replacement and typed original");
	Check(s_executableValue(5) == 5 * 0x12B + 0x25B31 + 9000,
		"bare signature reaches the executable replacement and typed original");
	Check(GetConsoleCP() == s_consoleCodePage + 2000, "the live host IAT reaches the replacement and original");
	Check(processId() == GetCurrentProcessId(), "deferred IAT predicate leaves real import unchanged");
	s_importEnabled = true;
	Check(HookSys::RefreshHook("FixtureDeferredImport"), "deferred import attaches after imports are bound");
	Check(processId() == GetCurrentProcessId() + 100, "real DLL import reaches replacement and original");
	Check(HookSys::RefreshHook("FixtureDeferredImport"), "repeated refresh succeeds without double attachment");
	Check(processId() == GetCurrentProcessId() + 100, "idempotent refresh preserves original import");
	s_importEnabled = false;
	Check(HookSys::RefreshHook("FixtureDeferredImport"), "false predicate detaches an active import");
	Check(processId() == GetCurrentProcessId(), "predicate transition restores stock import");
}

void CheckFatalError(const wchar_t* option)
{
	wchar_t executable[MAX_PATH];
	GetModuleFileNameW(nullptr, executable, MAX_PATH);
	std::wstring command = L"\"" + std::wstring(executable) + L"\" " + option;
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process{};
	if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
	{
		Check(false, "fatal diagnostic child starts");
		return;
	}
	const DWORD wait = WaitForSingleObject(process.hProcess, 10000);
	if (wait != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 92);
	DWORD exitCode = 0;
	GetExitCodeProcess(process.hProcess, &exitCode);
	Check(wait == WAIT_OBJECT_0 && exitCode == 91, "invalid registration terminates with its specific diagnostic, not a hang");
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
}
}

int FixtureMemberReceiver::Transform(int input)
{
	return s_memberOriginal(this, input) + 4000;
}

double FixtureMemberReceiver::Scale(double input, float weight) const
{
	return s_scaleOriginal(this, input, weight) + 0.25;
}

int FixtureMemberReceiver::Variadic(const char* label, ...)
{
	va_list arguments;
	va_start(arguments, label);
	const int count = va_arg(arguments, int);
	const double fraction = va_arg(arguments, double);
	const char* text = va_arg(arguments, const char*);
	va_end(arguments);
	return s_variadicOriginal(this, label, count, fraction, text) + 5000;
}

int FixtureMultipleReceiver::Transform(int input)
{
	return s_multipleOriginal(this, input) + 6000;
}

// Unrelated SDK services are excluded; loader dispatch, PE parsing and hooks are real.
bool IsDedicated() { return s_dedicated; }
CModule* GameModule_FindByName(const wchar_t*, size_t) { return nullptr; }
void WPatch_ApplyToModule(const wchar_t*, size_t, QWORD) {}
void LogFunAdr(const char*, const void*) {}
void Error(eDLL_T, UINT, const char* format, ...)
{
	char message[4096];
	va_list arguments;
	va_start(arguments, format);
	vsnprintf(message, sizeof(message), format, arguments);
	va_end(arguments);
	std::fputs(message, stderr);
	std::fflush(stderr);
	ExitProcess(s_expectedError && strstr(message, s_expectedError) ? 91 : 92);
}

void Msg(eDLL_T, const char* format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	std::vfprintf(stdout, format, arguments);
	va_end(arguments);
}

void Error(const char* format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	std::vfprintf(stderr, format, arguments);
	va_end(arguments);
	std::fflush(stderr);
	ExitProcess(92);
}

void Warning(const char* format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	std::vfprintf(stderr, format, arguments);
	va_end(arguments);
}

struct tm* Plat_localtime(const time_t* timep, struct tm* result)
{
	return localtime_s(result, timep) == 0 ? result : nullptr;
}

int main(int argc, char** argv)
{
	const char* option = argc > 1 ? argv[1] : "";
	const bool mismatch = strcmp(option, "--lambda-mismatch") == 0;
	const bool noMatch = strcmp(option, "--address-no-match") == 0;
	const bool ambiguous = strcmp(option, "--address-ambiguous") == 0;
	const bool outside = strcmp(option, "--address-range") == 0;
	const bool checkedOutside = strcmp(option, "--address-checked-range") == 0;
	if (mismatch || noMatch || ambiguous || outside || checkedOutside)
	{
		const HMODULE handle = LoadLibraryA(kFixture);
		if (!handle) return 94;
		CModule module(reinterpret_cast<QWORD>(handle));
		auto target = kWrongBytesAddress.View();
		target.rva = module.GetRVA(reinterpret_cast<QWORD>(GetProcAddress(handle, "FixtureSignatureValue")));
		s_expectedError = "does not hold the expected code";
		if (noMatch)
		{
			target = kMissingAddress.View();
			s_expectedError = "signature not found";
		}
		if (ambiguous)
		{
			target = kAmbiguousAddress.View();
			s_expectedError = "signature is ambiguous";
		}
		if (outside || checkedOutside)
		{
			target = checkedOutside ? kCheckedAddress.View() : kOffsetAddress.View();
			target.rva = module.GetModuleSize() - (checkedOutside ? 1 : 0);
			s_expectedError = "outside the module";
		}
		auto invalid = HookSys::MakeDeclaration("FixtureInvalidAddress", "HookBinding_FixtureInvalidAddress",
			target, [](auto&, int) -> int { return 0; });
		HookSys::Initialize();
		return 93;
	}
	if (argc > 1 && strcmp(argv[1], "--member-adjust") == 0)
	{
		s_expectedError = "member replacement requires a different this subobject";
		constexpr auto address = HookSys::CompileAddress([] { return "hook_lifecycle_fixture.dll ! FixtureMultipleValue"; });
		auto invalid = HookSys::MakeDeclaration([] {}, "FixtureInvalidMemberReceiver", "HookBinding_FixtureInvalidMemberReceiver",
			address.View(), &s_multipleOriginal, static_cast<int(FixtureMultipleReceiver::*)(int)>(&FixtureRightReceiver::Adjusted), +[] { return false; });
		HookSys::Initialize();
		LoadLibraryA(kFixture);
		return 93;
	}
	const bool missing = strcmp(option, "--missing") == 0;
	const bool cycle = strcmp(option, "--cycle") == 0;
	const bool disabled = strcmp(option, "--side-disabled") == 0;
	const bool unload = strcmp(option, "--unload-dependency") == 0;
	if (missing || cycle || disabled || unload)
	{
		s_dedicated = disabled;
		s_expectedError = unload ? "is an unload callback" : cycle ? "dependency cycle" : "missing or side-disabled dependency";
		HookSys::DllCallback invalidA(kFixture, "InvalidA", missing ? "AbsentDependency" : "InvalidB",
			HookSys::Side::All, HookSys::Event::Load, +[](CModule&) {});
		HookSys::DllCallback invalidB(kFixture, "InvalidB", cycle ? "InvalidA" : "",
			disabled ? HookSys::Side::Client : HookSys::Side::All, unload ? HookSys::Event::Unload : HookSys::Event::Load, +[](CModule&) {});
		HookSys::Initialize();
		LoadLibraryA(kFixture);
		return 93;
	}
	s_dedicated = argc > 1 && strcmp(argv[1], "--dedicated") == 0;
	const bool preloaded = argc > 1 && strcmp(argv[1], "--preloaded") == 0;
	Check(s_executableValue(5) == 5 * 0x12B + 0x25B31, "executable signature entry executes before attachment");
	HMODULE module = LoadLibraryA(kFixture);
	if (!module) { std::fprintf(stderr, "Cannot load fixture: %lu\n", GetLastError()); return 1; }
	CheckResolvedAddresses(module);
	const auto lambdaValue = reinterpret_cast<Function>(GetProcAddress(module, "FixtureLambdaValue"));
	const auto lastLambdaCaller = reinterpret_cast<void*(*)()>(GetProcAddress(module, "FixtureLastLambdaCaller"));
	Check(CallLambda(lambdaValue, 5) == ((5 * 11 + 5) ^ 0x33) + 1, "native caller baseline executes before attachment");
	s_expectedLambdaCaller = lastLambdaCaller();
	CModule fixture(reinterpret_cast<QWORD>(module));
	auto lambdaTarget = kLambdaAddress.View();
	lambdaTarget.rva = fixture.GetRVA(reinterpret_cast<QWORD>(lambdaValue));
	auto lambdaHook = HookSys::MakeDeclaration("FixtureInlineLambda", "HookBinding_FixtureInlineLambda",
		lambdaTarget, [](auto& hook, int value) -> int
	{
		s_lambdaCaller = hook.ReturnAddress();
		const int increments[] = { 600, 100 };
		return hook.Original(value) + increments[0] + increments[1];
	});
	if (!preloaded) { FreeLibrary(module); module = nullptr; }
	else HookSys::ProcessModule(kFixture);

	HookSys::Initialize();
	if (!module) module = LoadLibraryA(kFixture);
	if (!module) { std::fprintf(stderr, "Cannot reload fixture: %lu\n", GetLastError()); return 1; }
	CheckLoaded(module);
	HookSys::ProcessModule(kFixture);
	HookSys::Initialize();
	Check(s_bindings == 1 && s_readyCallbacks == 1, "explicit dispatch and initialization are idempotent");

	FreeLibrary(module);
	Check(!GetModuleHandleA(kFixture), "native unload releases the fixture");
	Check(GetConsoleCP() == s_consoleCodePage, "owner unload restores the still-live host import");
	Check(!s_original && !s_externalImportOriginal && !s_importOriginal, "native unload invalidates stale originals");
	Check(!s_memberOriginal && !s_scaleOriginal && !s_variadicOriginal && !s_multipleOriginal, "native unload invalidates member-hook trampolines");
	Check(s_unloads == 0, "native unload never invokes cleanup through an unmapped image");
	module = LoadLibraryA(kFixture);
	if (!module) { std::fprintf(stderr, "Cannot reload fixture: %lu\n", GetLastError()); return 1; }
	CheckLoaded(module);
	Check(s_bindings == 2 && s_readyCallbacks == 2 && s_hostBindings == 1, "reload reruns DLL dependents without repeating the live host prerequisite");
	HookSys::Shutdown();
	HookSys::Shutdown();
	Check(s_unloads == 1, "explicit shutdown cleanup executes once");
	const auto value = reinterpret_cast<Function>(GetProcAddress(module, "FixtureValue"));
	const auto lambda = reinterpret_cast<Function>(GetProcAddress(module, "FixtureLambdaValue"));
	Check(value(5) == StockValue(5) && lambda(5) == ((5 * 11 + 5) ^ 0x33), "shutdown restores both function entry points");
	const auto signature = reinterpret_cast<Function>(GetProcAddress(module, "FixtureSignatureValue"));
	Check(signature(5) == 5 * 0x127 + 0x17A31, "shutdown restores the signature-addressed native entry");
	Check(s_executableValue(5) == 5 * 0x12B + 0x25B31, "shutdown restores the executable signature entry");
	FixtureMemberReceiver receiver{ 7, 0 };
	Check(s_memberOriginal(&receiver, 3) == 24 && s_scaleOriginal(&receiver, 1.5, 2.25f) == 16 &&
		s_variadicOriginal(&receiver, "node", 11, 2.5, "tail") == 28 && receiver.calls == 2,
		"shutdown restores native instance, const and variadic entry points");
	FreeLibrary(module);
	CheckFatalError(L"--missing");
	CheckFatalError(L"--cycle");
	CheckFatalError(L"--side-disabled");
	CheckFatalError(L"--unload-dependency");
	CheckFatalError(L"--member-adjust");
	CheckFatalError(L"--lambda-mismatch");
	CheckFatalError(L"--address-no-match");
	CheckFatalError(L"--address-ambiguous");
	CheckFatalError(L"--address-range");
	CheckFatalError(L"--address-checked-range");
	std::printf("hook lifecycle (%s%s): %d failure(s)\n", s_dedicated ? "dedicated" : "client", preloaded ? ", preloaded" : ", notified", s_failures);
	return s_failures ? 1 : 0;
}
