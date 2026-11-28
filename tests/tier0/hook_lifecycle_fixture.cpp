#include <Windows.h>
#include "hook_member_fixture.h"
#include <cstdarg>
#include <cstring>
#include <intrin.h>

static void* s_lastLambdaCaller = nullptr;

// Authored x64 leaf entries keep resolver signatures independent of optimizer
// layout. Both return value * 0x127 + their immediate; padding permits Detours.
#pragma section(".text$hookfixture", read, execute)
extern "C" __declspec(dllexport) __declspec(allocate(".text$hookfixture"))
const unsigned char FixtureSignatureValue[] =
{
	0x89, 0xC8,                         // mov eax, ecx
	0x69, 0xC0, 0x27, 0x01, 0x00, 0x00, // imul eax, eax, 127h
	0x05, 0x31, 0x7A, 0x01, 0x00,       // add eax, 17A31h
	0xC3,                               // ret
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
};
extern "C" __declspec(dllexport) __declspec(allocate(".text$hookfixture"))
const unsigned char FixtureSignatureTwin[] =
{
	0x89, 0xC8,
	0x69, 0xC0, 0x27, 0x01, 0x00, 0x00,
	0x05, 0x32, 0x7A, 0x01, 0x00,
	0xC3,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
};

// Exported so the linker retains a known signature outside executable .text.
extern "C" __declspec(dllexport) const unsigned char FixtureDataSignature[] =
{
	0xDE, 0xAD, 0xBE, 0xEF, 0x51, 0x6A, 0x93, 0xF8,
	0x24, 0x7D, 0x60, 0xCA, 0x0F, 0xBC, 0x82, 0x59
};

extern "C" __declspec(dllexport) __declspec(noinline) int FixtureValue(int value)
{
	return (value * 7 + 3) ^ 0x55;
}

extern "C" __declspec(dllexport) __declspec(noinline) int FixtureLambdaValue(int value)
{
	s_lastLambdaCaller = _ReturnAddress();
	return (value * 11 + 5) ^ 0x33;
}

extern "C" __declspec(dllexport) void* FixtureLastLambdaCaller()
{
	return s_lastLambdaCaller;
}

extern "C" __declspec(dllexport) DWORD FixtureProcessId()
{
	return GetCurrentProcessId();
}

extern "C" __declspec(dllexport) __declspec(noinline) int FixtureMemberValue(FixtureMemberReceiver* receiver, int input)
{
	++receiver->calls;
	return receiver->value * 3 + input;
}

extern "C" __declspec(dllexport) __declspec(noinline) double FixtureMemberScale(const FixtureMemberReceiver* receiver, double input, float weight)
{
	return receiver->value + input * 3 + weight * 2;
}

extern "C" __declspec(dllexport) __declspec(noinline) int FixtureMemberVariadic(FixtureMemberReceiver* receiver, const char* label, ...)
{
	va_list arguments;
	va_start(arguments, label);
	const int count = va_arg(arguments, int);
	const double fraction = va_arg(arguments, double);
	const char* text = va_arg(arguments, const char*);
	va_end(arguments);
	++receiver->calls;
	return receiver->value + static_cast<int>(std::strlen(label)) + count + static_cast<int>(fraction) + static_cast<int>(std::strlen(text));
}

extern "C" __declspec(dllexport) __declspec(noinline) int FixtureMultipleValue(FixtureMultipleReceiver* receiver, int input)
{
	return receiver->value * 3 + input + receiver->left * 5 + receiver->right * 7;
}
