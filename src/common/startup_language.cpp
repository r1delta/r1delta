//=============================================================================//
//
// Purpose: Full -language name in every TFO module that reads it.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

// Each TFO module that reads -language links the same helper: a parser that
// validates the name and keeps it whole in its own 128-byte buffer, and a
// cached copy that every reader goes through:
//     strncpy(s_szLanguage, Parse(), 8); s_szLanguage[7] = '\0';
// so any name of 8 or more characters (portuguese, japanese, tchinese, ...) is
// cut to 7. vguimatsurface and the engine then open
// cfg/client/language_font_control_<cut name>.txt, which does not exist, and
// stop the game with "File corruption detected"; localize, vgui2, client and
// vstdlib read the cut name as well.
// Every read of the cached copy runs after its module's copy step, which has
// already called the parser once and filled the 128-byte buffer (the parser is
// called nowhere else, so the buffer does not change), so the reads are moved
// to that buffer.

// Each read is a 7-byte rip-relative instruction: lea r64, [rip+disp32]
// (REX, opcode, ModRM, disp32) or cmp byte ptr [rip+disp32], imm8 (opcode,
// ModRM, disp32, imm8).
static constexpr uintptr_t LEA_DISPLACEMENT_OFFSET = 3;
static constexpr uintptr_t CMP_BYTE_DISPLACEMENT_OFFSET = 2;
static constexpr uintptr_t RIP_INSTRUCTION_SIZE = 7;

static void StartupLanguage_ReadFullName(const CMemory& instruction, const uintptr_t nInstructionRva,
	const uintptr_t nDisplacementOffset, const uintptr_t nFullNameRva)
{
	const int32 nDisplacement = static_cast<int32>(nFullNameRva - (nInstructionRva + RIP_INSTRUCTION_SIZE));
	const uint32 nBits = static_cast<uint32>(nDisplacement);

	instruction.Offset(nDisplacementOffset).Patch({
		static_cast<uint8>(nBits),
		static_cast<uint8>(nBits >> 8),
		static_cast<uint8>(nBits >> 16),
		static_cast<uint8>(nBits >> 24),
	});
}

// Where the copy's destination register is also the reader, moving it to the
// full name would make the copy one onto itself, so the copy call is removed.
static void StartupLanguage_RemoveCopy(const CMemory& call)
{
	call.Patch({ 0x0F, 0x1F, 0x44, 0x00, 0x00 }); // 5-byte nop
}

ON_DLL_LOAD("engine.dll", VStartupLanguageEngine, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x2F07D00; // parser at +0x27E860

	// Hands the language to an interface: lea rdx, [language]; mov rax, [rcx]
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x8CE46, "48 8D 15 53 62 D8 02 48 8B 01"), 0x8CE46, LEA_DISPLACEMENT_OFFSET, FULL_NAME);

	// Default-language check: lea rbx, [language] is both the copy destination and the name read.
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x16D341, "48 8D 1D 58 5D CA 02 80 3D AD 45 19 02 00"), 0x16D341, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	StartupLanguage_RemoveCopy(Module_CheckedRVA(module, 0x16D369, "E8 D2 0E 31 00"));

	// "Language" key of a token file: lea rdx, [language]; mov rcx, rax
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x1A1950, "48 8D 15 49 17 C7 02 48 8B C8"), 0x1A1950, LEA_DISPLACEMENT_OFFSET, FULL_NAME);

	// Font control check: cmp byte ptr [language], 0; jz (no language)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x28AC72, "80 3D 27 84 B8 02 00 0F 84 53 01 00 00"), 0x28AC72, CMP_BYTE_DISPLACEMENT_OFFSET, FULL_NAME);
	// Font control check: lea r9, [language] (file name argument)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x28AC7F, "4C 8D 0D 1A 84 B8 02 48 89 9C 24 00 01 00 00"), 0x28AC7F, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	// Font control check: lea rdx, [language] (compared with the file contents)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x28ADBB, "48 8D 15 DE 82 B8 02 48 8D 4C 24 30"), 0x28ADBB, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
});

ON_DLL_LOAD("vguimatsurface.dll", VStartupLanguageSurface, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x196FD0; // parser at +0x1FD60

	// Language getter (CMatSystemSurface::Init): lea rax, [language]; add rsp, 28h
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x1FFEF, "48 8D 05 5A 5A 17 00 48 83 C4 28"), 0x1FFEF, LEA_DISPLACEMENT_OFFSET, FULL_NAME);

	// Font control check: cmp byte ptr [language], 0; jz (no language)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x21DB2, "80 3D 97 3C 17 00 00 0F 84 53 01 00 00"), 0x21DB2, CMP_BYTE_DISPLACEMENT_OFFSET, FULL_NAME);
	// Font control check: lea r9, [language] (file name argument)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x21DBF, "4C 8D 0D 8A 3C 17 00 48 89 9C 24 00 01 00 00"), 0x21DBF, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	// Font control check: lea rdx, [language] (compared with the file contents)
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x21EFB, "48 8D 15 4E 3B 17 00 48 8D 4C 24 30"), 0x21EFB, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
});

ON_DLL_LOAD("client.dll", VStartupLanguageClient, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x189B590; // parser at +0x6837A0

	// Language getter: lea rax, [language]; add rsp, 28h
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x683A2F, "48 8D 05 CA F7 19 01 48 83 C4 28"), 0x683A2F, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
});

ON_DLL_LOAD("localize.dll", VStartupLanguageLocalize, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x3BEB0; // parser at +0xA1D0

	// %language% expansion of localization file names: lea rdx, [language]; lea rcx, [rsp+40h]
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x2516, "48 8D 15 03 7F 03 00 48 8D 4C 24 40"), 0x2516, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
});

ON_DLL_LOAD("vgui2.dll", VStartupLanguageVgui, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x8AD00; // parser at +0x2B840

	// Scheme custom font files: lea rdx, [language]; lea rcx, [rsp+20h]
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0xD244, "48 8D 15 65 D3 07 00 48 8D 4C 24 20"), 0xD244, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	// Scheme loading: lea rdx, [language]; lea rcx, [rsp+40h]
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x14BE3, "48 8D 15 C6 59 07 00 48 8D 4C 24 40"), 0x14BE3, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	// Language getter: lea rax, [language]; add rsp, 28h
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0x2BACF, "48 8D 05 DA EA 05 00 48 83 C4 28"), 0x2BACF, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
});

ON_DLL_LOAD("vstdlib.dll", VStartupLanguageVstdlib, [](CModule& module)
{
	constexpr uintptr_t FULL_NAME = 0x53220; // parser at +0x16980

	// Language condition of key values: lea rbx, [language] is both the copy destination and the name read.
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0xDEB0, "48 8D 1D 49 52 04 00 80 3D 50 21 04 00 00"), 0xDEB0, LEA_DISPLACEMENT_OFFSET, FULL_NAME);
	StartupLanguage_RemoveCopy(Module_CheckedRVA(module, 0xDED8, "E8 C3 0A 01 00"));
	// cmp byte ptr [language], 0; cmovne rdx, rbx
	StartupLanguage_ReadFullName(Module_CheckedRVA(module, 0xDEF8, "80 3D 01 52 04 00 00 48 0F 45 D3"), 0xDEF8, CMP_BYTE_DISPLACEMENT_OFFSET, FULL_NAME);
});
