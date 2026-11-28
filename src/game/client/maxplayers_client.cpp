//=============================================================================//
//
// Purpose: client.dll 64-player limits outside C_PlayerResource
//          (docs/re/limits.md 1.6.2, 1.6.4, docs/re/limits_impl.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxplayers.h"
#include "public/engine/maxteams.h"
#include "game/client/maxplayers_codegen.h"

//-----------------------------------------------------------------------------
// DT_Team RecvTable initialiser (+0x16FDA0): 'mov dword [rip+...], 10h' sets
// the maximum element count of the player_array RecvPropArray2 record.
//-----------------------------------------------------------------------------
constexpr QWORD TEAM_PLAYER_ARRAY_MAX_RVA = 0x1706DA;
constexpr const char* TEAM_PLAYER_ARRAY_MAX_ORIGINAL = "C7 05 FC 30 6D 01 10 00 00 00";
constexpr size_t TEAM_PLAYER_ARRAY_MAX_OPERAND = 6; // imm32 after opcode, ModRM, disp32.
constexpr size_t TEAM_PLAYER_ARRAY_MAX_WIDTH = 4;

constexpr MaxPlayersBytes_t TeamPlayerArrayMaxBytes(const int nMaxPlayers)
{
	MaxPlayersBytes_t bytes = MaxPlayers_ParseHex(TEAM_PLAYER_ARRAY_MAX_ORIGINAL);
	bytes.Store(TEAM_PLAYER_ARRAY_MAX_OPERAND, TEAM_PLAYER_ARRAY_MAX_WIDTH, nMaxPlayers);
	return bytes;
}

static_assert(TeamPlayerArrayMaxBytes(MAX_PLAYERS_STOCK) == MaxPlayers_ParseHex(TEAM_PLAYER_ARRAY_MAX_ORIGINAL));
static_assert(TeamPlayerArrayMaxBytes(MAX_PLAYERS_SDK).bValid);
static_assert(MAX_PLAYERS_SDK != 64 || TeamPlayerArrayMaxBytes(MAX_PLAYERS_SDK) == MaxPlayers_ParseHex("C7 05 FC 30 6D 01 40 00 00 00"));

//-----------------------------------------------------------------------------
// Minimap visibility of an entity for the local player (+0x38D0C0, int
// (C_BaseEntity* pEntity), returns 0/1/2). The entity carries two 32-bit
// masks (+0x1A50, +0x1A54): bits 0..13 are teams, bits 14..31 players
// 1..18 as 1 << (entindex + 13). The function tests the local player's bit
// first: set in the first mask -> continue with the team test (+0x38D18A),
// otherwise return (second mask & bit) ? 1 : 2. From entindex 19 the shift
// count wraps modulo 32 and the test reads team bits.
//
// The 49 bytes from +0x38D159 (entered with eax = local player entindex,
// from +0x38D153 or from the virtual GetEntIndex call at +0x38D1E1) up to
// the team test are rewritten with the same instructions plus
//   cmp eax, MINIMAP_MAX_PLAYER_ENTINDEX
//   jg  team test
// after 'mov ebx, 1' (the team test shifts ebx), and the inline epilogue of
// the player path replaced by a jump to the identical epilogue of the team
// path (+0x38D1BF) to make room. For entindex <= 18 the code is unchanged;
// above, the local player is treated as having the per-player bit set and
// only the team rule decides (that test is limited to the mask's team bits
// in maxteams_client.cpp).
//-----------------------------------------------------------------------------
constexpr int MINIMAP_TEAM_BIT_COUNT = TEAM_COUNT_MINIMAP_MASK;
constexpr int MINIMAP_MASK_BITS = 32;
constexpr int MINIMAP_PLAYER_BIT_SHIFT = MINIMAP_TEAM_BIT_COUNT - 1; // Entindex 1 -> first player bit.
constexpr int MINIMAP_MAX_PLAYER_ENTINDEX = MINIMAP_MASK_BITS - 1 - MINIMAP_PLAYER_BIT_SHIFT;
static_assert(MINIMAP_MAX_PLAYER_ENTINDEX == 18, "docs/re/limits.md 1.6.4: player bits cover entindex 1..18");

constexpr QWORD MINIMAP_ENTINDEX_LOAD_RVA = 0x38D153;  // mov eax, [rcx+0C4h]
constexpr const char* MINIMAP_ENTINDEX_LOAD_ORIGINAL = "8B 81 C4 00 00 00";
constexpr QWORD MINIMAP_ENTINDEX_CALL_RVA = 0x38D1E1;  // call rdx; jmp +0x38D159
constexpr const char* MINIMAP_ENTINDEX_CALL_ORIGINAL = "FF D2 E9 71 FF FF FF";
constexpr QWORD MINIMAP_SITE_RVA = 0x38D159;
constexpr const char* MINIMAP_SITE_ORIGINAL =
	"8D 48 0D BB 01 00 00 00 8B C3 D3 E0 85 86 50 1A 00 00 75 1D 23 86 54 1A 00 00 F7 D8 1B C0 83 C0 02 "
	"48 8B 5C 24 30 48 8B 74 24 38 48 83 C4 20 5F C3";
constexpr QWORD MINIMAP_TEAM_TEST_RVA = 0x38D18A;      // mov rax, [rdi]; mov rdx, [rax+310h]
constexpr const char* MINIMAP_TEAM_TEST_ORIGINAL = "48 8B 07 48 8B 90 10 03 00 00";
constexpr QWORD MINIMAP_EPILOGUE_RVA = 0x38D1BF;       // mov rbx/rsi from the frame; add rsp, 20h; pop rdi; ret
constexpr const char* MINIMAP_EPILOGUE_ORIGINAL = "48 8B 5C 24 30 48 8B 74 24 38 48 83 C4 20 5F C3";

constexpr size_t MINIMAP_SITE_SIZE = MINIMAP_TEAM_TEST_RVA - MINIMAP_SITE_RVA;
constexpr size_t MINIMAP_KEPT_PREFIX = 8;   // lea ecx, [rax+0Dh]; mov ebx, 1
constexpr size_t MINIMAP_KEPT_BODY_END = 33; // mov eax, ebx .. add eax, 2
constexpr size_t MINIMAP_JNE_OPERAND = 19;   // rel8 of 'jne team test' in the original
constexpr size_t MINIMAP_LEA_SHIFT_OPERAND = 2; // imm8 of 'lea ecx, [rax+0Dh]'

constexpr uint8 OPCODE_CMP_EAX_IMM8[] = { 0x83, 0xF8 };
constexpr uint8 OPCODE_JG_REL8 = 0x7F;
constexpr uint8 OPCODE_JMP_REL8 = 0xEB;
constexpr uint8 OPCODE_INT3 = 0xCC;
constexpr size_t REL8_WIDTH = 1;

constexpr MaxPlayersBytes_t MinimapPlayerBitBytes()
{
	const MaxPlayersBytes_t original = MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL);
	MaxPlayersBytes_t code;

	for (size_t i = 0; i < MINIMAP_KEPT_PREFIX; i++)
		code.Emit(original.data[i]);

	code.Emit({ OPCODE_CMP_EAX_IMM8[0], OPCODE_CMP_EAX_IMM8[1] });
	code.EmitValue(REL8_WIDTH, MINIMAP_MAX_PLAYER_ENTINDEX);
	code.Emit(OPCODE_JG_REL8);
	code.EmitValue(REL8_WIDTH, MaxPlayers_RelativeTo(MINIMAP_TEAM_TEST_RVA, MINIMAP_SITE_RVA + code.size + REL8_WIDTH));

	const size_t nBodyStart = code.size;
	for (size_t i = MINIMAP_KEPT_PREFIX; i < MINIMAP_KEPT_BODY_END; i++)
		code.Emit(original.data[i]);

	const size_t nJneOperand = nBodyStart + (MINIMAP_JNE_OPERAND - MINIMAP_KEPT_PREFIX);
	code.Store(nJneOperand, REL8_WIDTH, MaxPlayers_RelativeTo(MINIMAP_TEAM_TEST_RVA, MINIMAP_SITE_RVA + nJneOperand + REL8_WIDTH));

	code.Emit(OPCODE_JMP_REL8);
	code.EmitValue(REL8_WIDTH, MaxPlayers_RelativeTo(MINIMAP_EPILOGUE_RVA, MINIMAP_SITE_RVA + code.size + REL8_WIDTH));

	if (code.size > MINIMAP_SITE_SIZE)
		code.bValid = false;

	while (code.size < MINIMAP_SITE_SIZE)
		code.Emit(OPCODE_INT3);

	return code;
}

// The original: shift 13, jne to the team test, and an epilogue identical to
// the one the rewrite jumps to.
static_assert(MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL).size == MINIMAP_SITE_SIZE);
static_assert(MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL).data[MINIMAP_LEA_SHIFT_OPERAND] == MINIMAP_PLAYER_BIT_SHIFT);
static_assert(MINIMAP_SITE_RVA + MINIMAP_JNE_OPERAND + REL8_WIDTH + MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL).data[MINIMAP_JNE_OPERAND] == MINIMAP_TEAM_TEST_RVA);
constexpr bool MinimapEpilogueMatches()
{
	const MaxPlayersBytes_t original = MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL);
	const MaxPlayersBytes_t epilogue = MaxPlayers_ParseHex(MINIMAP_EPILOGUE_ORIGINAL);

	for (size_t i = 0; i < epilogue.size; i++)
	{
		if (original.data[MINIMAP_SITE_SIZE - epilogue.size + i] != epilogue.data[i])
			return false;
	}
	return original.size - epilogue.size == MINIMAP_KEPT_BODY_END;
}
static_assert(MinimapEpilogueMatches());
static_assert(MinimapPlayerBitBytes().bValid);
static_assert(MinimapPlayerBitBytes() == MaxPlayers_ParseHex(
	"8D 48 0D BB 01 00 00 00 83 F8 12 7F 24 8B C3 D3 E0 85 86 50 1A 00 00 75 18 23 86 54 1A 00 00 F7 D8 1B C0 83 C0 02 "
	"EB 3E CC CC CC CC CC CC CC CC CC"), "docs/re/limits_impl.md minimap bytes");

//-----------------------------------------------------------------------------
// Purpose: byte check of a site that is not written
//-----------------------------------------------------------------------------
static void MaxPlayers_CheckClientSite(const QWORD nRVA, const char* const pszOriginal, const char* const pszSite)
{
	const MaxPlayersBytes_t original = MaxPlayers_ParseHex(pszOriginal);
	MaxPlayers_CheckBytes(g_ClientDll, nRVA, original.data, original.size, pszSite);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VMaxPlayersClientPatches, [](CModule&)
{
	// C_Team player_array: 16 -> MAX_PLAYERS_SDK, matching the server's
	// DT_Team SendPropArray2.
	const MaxPlayersBytes_t teamOriginal = MaxPlayers_ParseHex(TEAM_PLAYER_ARRAY_MAX_ORIGINAL);
	const MaxPlayersBytes_t teamPatched = TeamPlayerArrayMaxBytes(MAX_PLAYERS_SDK);
	MaxPlayers_Patch(g_ClientDll, TEAM_PLAYER_ARRAY_MAX_RVA, teamOriginal.data, teamPatched.data, teamOriginal.size,
		"DT_Team player_array max elements");

	// Minimap per-player bit: the instructions around the rewrite that it
	// relies on, then the rewrite.
	MaxPlayers_CheckClientSite(MINIMAP_ENTINDEX_LOAD_RVA, MINIMAP_ENTINDEX_LOAD_ORIGINAL, "minimap visibility: entindex load");
	MaxPlayers_CheckClientSite(MINIMAP_ENTINDEX_CALL_RVA, MINIMAP_ENTINDEX_CALL_ORIGINAL, "minimap visibility: virtual entindex path");
	MaxPlayers_CheckClientSite(MINIMAP_TEAM_TEST_RVA, MINIMAP_TEAM_TEST_ORIGINAL, "minimap visibility: team test");
	MaxPlayers_CheckClientSite(MINIMAP_EPILOGUE_RVA, MINIMAP_EPILOGUE_ORIGINAL, "minimap visibility: team path epilogue");

	const MaxPlayersBytes_t minimapOriginal = MaxPlayers_ParseHex(MINIMAP_SITE_ORIGINAL);
	const MaxPlayersBytes_t minimapPatched = MinimapPlayerBitBytes();
	MaxPlayers_Patch(g_ClientDll, MINIMAP_SITE_RVA, minimapOriginal.data, minimapPatched.data, minimapOriginal.size,
		"minimap visibility: per-player bit test");
});
