#include "core/stdafx.h"
#include "tier1/bitbuf.h"

// Keep native module registrations out of the portable bit-buffer object.
ON_DLL_LOAD("engine.dll", BitBufferBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x53420, "40 53 44 8B 59 10 4C 8B C9 8B 49 0C 8B DA 4D 63 D0 43 8D 04 13 3B C1 7E").GetPtr(bf_write__WriteUBitLong);
	Module_CheckedRVA(module, 0x278CA0, "40 53 48 83 EC 30 4C 8B D2 48 8B D9 48 85 D2 0F 84 B6 01 00 00").GetPtr(bf_write__WriteString);
	Module_CheckedRVA(module, 0x27B3B0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 55").GetPtr(bf_read__ReadString);
	Module_CheckedRVA(module, 0x27BC90, "40 53 48 83 EC 20 46 8D 04 C5 00 00 00 00 48 8B D9 E8 6A FB FF FF 80 7B").GetPtr(bf_read__ReadBytes);
	Module_CheckedRVA(module, 0x27B810, "48 89 74 24 20 41 54 41 56 41 57 45 33 FF 48 89 5C 24 20").GetPtr(bf_read__ReadBits);
	Module_CheckedRVA(module, 0x27B260, "48 89 5C 24 08 4C 8B D2 4C 8B C9 B3 01 48 85 D2 78 06 48 3B 51 10 7E 0A").GetPtr(bf_read__Seek);
	Module_CheckedRVA(module, 0x277B60, "40 53 55 41 56 48 83 EC 30 48 8B D9 49 8B E8 48 63 49 10 4C 8B F2 49 03").GetPtr(bf_write__WriteBits);

	LogFunAdr("bf_write::WriteUBitLong", bf_write__WriteUBitLong);
	LogFunAdr("bf_write::WriteString", bf_write__WriteString);
	LogFunAdr("bf_read::ReadString", bf_read__ReadString);
	LogFunAdr("bf_read::ReadBytes", bf_read__ReadBytes);
	LogFunAdr("bf_read::ReadBits", bf_read__ReadBits);
	LogFunAdr("bf_read::Seek", bf_read__Seek);
	LogFunAdr("bf_write::WriteBits", bf_write__WriteBits);
});

ON_DLL_LOAD("server_local.dll", BitBufferServerBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x142FA0, "40 53 44 8B 59 10 4C 8B C9 8B 49 0C 8B DA").GetPtr(v_bf_write__WriteUBitLong);
	LogFunAdr("bf_write::WriteUBitLong", v_bf_write__WriteUBitLong);
});
