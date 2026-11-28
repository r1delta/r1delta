//===========================================================================//
//
// Purpose: Execute the production sRGB switch bytes and the native pointer
//          load immediately following them. An extra patch byte must not turn
//          that 64-bit load into a truncating 32-bit load.
//
//===========================================================================//
#include "rendering_tests.h"
#include "materialsystem/shaderapidx11/gfx_textures.h"
#include <Windows.h>
#include <cstdio>
#include <cstring>

int RunGfxTextureFormatTests()
{
	constexpr size_t SWITCH_OFFSET = 3;
	constexpr size_t NATIVE_SWITCH_BYTES = 54;
	constexpr uint64 TEXTURE_POOL_POINTER = 0x00000123456789AB;
	// mov r8d, ecx; [switch]; mov rax, [rip+4]; mov [rdx], r8d; ret;
	// followed by the 64-bit texture-pool pointer read by the native code.
	uint8 code[SWITCH_OFFSET + NATIVE_SWITCH_BYTES + 7 + 3 + 1 + sizeof(uint64)];
	std::memset(code, 0xCC, sizeof(code));
	const uint8 entry[] = { 0x41, 0x89, 0xC8 };
	const uint8 continuation[] = { 0x48, 0x8B, 0x05, 0x04, 0x00, 0x00, 0x00, 0x44, 0x89, 0x02, 0xC3 };
	std::memcpy(code, entry, sizeof(entry));
	std::memcpy(code + SWITCH_OFFSET + NATIVE_SWITCH_BYTES, continuation, sizeof(continuation));
	std::memcpy(code + sizeof(code) - sizeof(TEXTURE_POOL_POINTER), &TEXTURE_POOL_POINTER, sizeof(TEXTURE_POOL_POINTER));
	std::memcpy(code + SWITCH_OFFSET, SHADERAPI_BC7_SRGB_SWITCH_PATCH.begin(), SHADERAPI_BC7_SRGB_SWITCH_PATCH.size());

	void* const pCode = VirtualAlloc(nullptr, sizeof(code), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (!pCode)
	{
		std::printf("FAIL sRGB switch: VirtualAlloc error %lu\n", GetLastError());
		return 1;
	}
	std::memcpy(pCode, code, sizeof(code));
	DWORD nOldProtection = 0;
	if (!VirtualProtect(pCode, sizeof(code), PAGE_EXECUTE_READ, &nOldProtection)
		|| !FlushInstructionCache(GetCurrentProcess(), pCode, sizeof(code)))
	{
		std::printf("FAIL sRGB switch: executable protection/cache error %lu\n", GetLastError());
		VirtualFree(pCode, 0, MEM_RELEASE);
		return 1;
	}

	using SrgbSwitchProbe_t = uint64(*)(uint32 nFormat, uint32* pResult);
	const auto pProbe = reinterpret_cast<SrgbSwitchProbe_t>(pCode);
	int nFailures = 0;
	int nChecks = 0;
	const auto CheckFormat = [&](const uint32 nFormat)
	{
		const bool bHasSrgbTwin = nFormat == 28 || nFormat == 71 || nFormat == 74
			|| nFormat == 77 || nFormat == 98;
		const uint32 nExpected = nFormat + (bHasSrgbTwin ? 1u : 0u);
		uint32 nActual = 0;
		const uint64 nPointer = pProbe(nFormat, &nActual);
		++nChecks;
		if (nActual != nExpected || nPointer != TEXTURE_POOL_POINTER)
		{
			std::printf("FAIL sRGB format %u: result=%u expected=%u pointer=%llx expected=%llx\n",
				nFormat, nActual, nExpected, nPointer, TEXTURE_POOL_POINTER);
			++nFailures;
		}
	};
	for (uint32 nFormat = 0; nFormat != 128; ++nFormat)
		CheckFormat(nFormat);
	CheckFormat(0x80000000u);
	CheckFormat(0xFFFFFFFFu);

	VirtualFree(pCode, 0, MEM_RELEASE);
	std::printf("sRGB switch: %d native-code cases, %d failures; 64-bit pointer load preserved\n", nChecks, nFailures);
	return nFailures;
}
