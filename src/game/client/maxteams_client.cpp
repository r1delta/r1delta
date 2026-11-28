//=============================================================================//
//
// Purpose: client.dll patches for TEAM_COUNT_SDK teams
//          (public/engine/maxteams.h, docs/re/teams.md).
//
// The stock client sizes its per-team storage for 16 teams and the server
// creates 14. With TEAM_COUNT_SDK teams:
//
// - C_BaseEntity::IsSpottedByTeam (+0xB1800) rejects teams above 15 with a
//   script error ('cmp edx, 0Fh' at +0xB1804, printed bound at +0xB181A).
//   m_spottedByTeams (+0x1A44) is a 32-bit field read with 'bt eax, edx',
//   so the bound becomes TEAM_COUNT_SDK - 1.
// - IGameResources::GetTeamColor (+0x159260) returns a zero Color for teams
//   above 15 ('cmp edx, 0Fh' at +0x159260). m_Colors (C_PlayerResource
//   +0x1DD0, 16 entries, all 0xFFCCCCCC from the constructor fill at
//   +0x158921, never networked) grows in place to TEAM_COUNT_SDK entries:
//   the 64-player layout (maxplayers_playerresource_layout.h) moved every
//   int array behind the stock object, so the stock arrays after m_Colors
//   (+0x1E10..) are unused. The constructor fill count (+0x158929) and the
//   bound change; the live index ('add rax, 0ACh' at +0x15927D), the fill
//   start (+0x1587F9), the frozen-snapshot slot (+0x159271, a 64-player
//   site) and the snapshot copy (+0x157530, which covers the whole tail up
//   to the SDK data end) stay as they are.
// - The script native GetTeamPlayerCount (+0x34D140) dereferences
//   GetGlobalTeam(team) (+0x171070) without a null check, so a team number
//   without a C_Team entity crashes the client. The detour raises a script
//   error and returns 0 instead.
// - The minimap visibility masks (entity +0x1A50 default, +0x1A54 show)
//   hold team bits 0..TEAM_COUNT_MINIMAP_MASK-1 and player bits from
//   entindex + 13 up. The team test of +0x38D0C0 ('shl ebx, cl' at
//   +0x38D1A8) would test a player bit for teams 14..31. It is rewritten to
//   test the team's bit only for teams below TEAM_COUNT_MINIMAP_MASK; other
//   teams have no per-team setting and get the default visibility (return
//   0, the value of a set default bit).
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxteams.h"
#include "public/engine/maxplayers.h"
#include "game/client/maxplayers_codegen.h"
#include "game/client/maxplayers_playerresource_layout.h"

class C_Team;

//-----------------------------------------------------------------------------
// Immediate sites: the stock instruction(s) with one operand set to the
// stock or the SDK value.
//-----------------------------------------------------------------------------
struct MaxTeamsClientSite_t
{
	QWORD nRVA;
	const char* pszOriginal; // Whole original instruction(s).
	uint8 nOperand;          // Offset of the operand in the instruction.
	uint8 nWidth;            // 1 (sign-extended imm8) or 4 (imm32).
	int nStockValue;
	int nSdkValue;
	const char* pszWhat;
};

inline constexpr MaxTeamsClientSite_t MAXTEAMS_CLIENT_SITES[] =
{
	{ 0xB1804, "83 FA 0F 77 11", 2, 1, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1,
		"C_BaseEntity::IsSpottedByTeam: highest team (cmp edx, imm8; ja error)" },
	{ 0xB181A, "41 B8 0F 00 00 00", 2, 4, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1,
		"C_BaseEntity::IsSpottedByTeam: highest team printed by the error" },
	{ 0x159260, "83 FA 0F 77 23", 2, 1, TEAM_ARRAY_STOCK - 1, TEAM_COUNT_SDK - 1,
		"IGameResources::GetTeamColor: highest team (cmp edx, imm8; ja default colour)" },
	{ 0x158929, "B9 10 00 00 00", 1, 4, TEAM_ARRAY_STOCK, TEAM_COUNT_SDK,
		"C_PlayerResource ctor: m_Colors fill count" },
};

constexpr MaxPlayersBytes_t MaxTeams_ClientSiteBytes(const MaxTeamsClientSite_t& site, const bool bSdk)
{
	MaxPlayersBytes_t code = MaxPlayers_ParseHex(site.pszOriginal);
	code.Store(site.nOperand, site.nWidth, bSdk ? site.nSdkValue : site.nStockValue);
	return code;
}

// Every site reproduces its original bytes from the stock value, and the SDK
// value fits the operand.
constexpr bool MaxTeams_ClientSitesValid()
{
	for (const MaxTeamsClientSite_t& site : MAXTEAMS_CLIENT_SITES)
	{
		if (!(MaxTeams_ClientSiteBytes(site, false) == MaxPlayers_ParseHex(site.pszOriginal)) || !MaxTeams_ClientSiteBytes(site, true).bValid)
			return false;
	}
	return true;
}
static_assert(MaxTeams_ClientSitesValid());
static_assert(TEAM_COUNT_SDK != 32 || MaxTeams_ClientSiteBytes(MAXTEAMS_CLIENT_SITES[0], true) == MaxPlayers_ParseHex("83 FA 1F 77 11"));

//-----------------------------------------------------------------------------
// m_Colors grows in place (see the file header).
//-----------------------------------------------------------------------------
constexpr ptrdiff_t MAXTEAMS_COLORS_END_SDK = PR_COLORS_OFFSET + ptrdiff_t(TEAM_COUNT_SDK * PR_COLOR_ELEMENT_SIZE);

static_assert(PR_TEAM_COLOR_COUNT == TEAM_ARRAY_STOCK, "the stock m_Colors is a per-team array of the game DLL size");
static_assert(PR_FieldOffset(EPRField::Ping, true) == PR_SDK_INT_ARRAYS_OFFSET && PR_SDK_INT_ARRAYS_OFFSET == ptrdiff_t(PR_STOCK_OBJECT_SIZE),
	"the 64-player layout keeps no int array in the stock object");
static_assert(MAXTEAMS_COLORS_END_SDK <= PR_SDK_INT_ARRAYS_OFFSET, "m_Colors must end before the relocated int arrays");
static_assert(MAXTEAMS_COLORS_END_SDK <= PR_SNAPSHOT_SOURCE_OFFSET + ptrdiff_t(PR_SnapshotSize(true)),
	"the kill-replay snapshot copy must cover every colour");

// Check-only sites that address m_Colors and stay valid.
constexpr QWORD COLORS_CTOR_START_RVA = 0x1587F9;   // lea rbx, [rsi+1DD0h]
constexpr const char* COLORS_CTOR_START_ORIGINAL = "48 8D 9E D0 1D 00 00";
constexpr QWORD COLORS_LIVE_INDEX_RVA = 0x15927D;   // add rax, 0ACh: (index + 0xAC) * 4 from IGameResources
constexpr const char* COLORS_LIVE_INDEX_ORIGINAL = "48 05 AC 00 00 00";
static_assert(MaxPlayers_ParseHex(COLORS_CTOR_START_ORIGINAL).data[3] == (PR_COLORS_OFFSET & 0xFF)
	&& MaxPlayers_ParseHex(COLORS_CTOR_START_ORIGINAL).data[4] == ((PR_COLORS_OFFSET >> 8) & 0xFF));
static_assert(MaxPlayers_ParseHex(COLORS_LIVE_INDEX_ORIGINAL).data[2] == (PR_COLORS_OFFSET - PR_GAMERESOURCES_OFFSET) / ptrdiff_t(PR_COLOR_ELEMENT_SIZE));

//-----------------------------------------------------------------------------
// Minimap visibility team test of +0x38D0C0, 25 bytes from +0x38D1A6
// (entered with eax = team, ebx = 1, rsi = entity, from +0x38D1A0 and from
// the virtual GetTeamNumber path at +0x38D1E8). Stock:
//   mov  ecx, eax
//   shl  ebx, cl
//   test [rsi+1A50h], ebx
//   jnz  return_default          ; +0x38D1CF, eax = 0
//   and  ebx, [rsi+1A54h]
//   neg  ebx
//   sbb  eax, eax
//   add  eax, 2                  ; show bit ? 1 : 2
// Replacement (same results for teams below TEAM_COUNT_MINIMAP_MASK):
//   cmp  eax, TEAM_COUNT_MINIMAP_MASK
//   jae  return_default          ; unsigned: also negative team numbers
//   bt   [rsi+1A50h], eax
//   jc   return_default
//   bt   [rsi+1A54h], eax
//   sbb  ebx, -1                 ; ebx = 1 + 1 - CF
//   xchg eax, ebx                ; the epilogue at +0x38D1BF restores rbx
//-----------------------------------------------------------------------------
constexpr QWORD MINIMAP_TEAM_TEST_SITE_RVA = 0x38D1A6;
constexpr const char* MINIMAP_TEAM_TEST_SITE_ORIGINAL =
	"8B C8 D3 E3 85 9E 50 1A 00 00 75 1D 23 9E 54 1A 00 00 F7 DB 1B C0 83 C0 02";
constexpr QWORD MINIMAP_TEAM_LOAD_RVA = 0x38D1A0;        // mov eax, [rdi+1D8h] (m_iTeamNum of the local player)
constexpr const char* MINIMAP_TEAM_LOAD_ORIGINAL = "8B 87 D8 01 00 00";
constexpr QWORD MINIMAP_TEAM_VIRTUAL_RVA = 0x38D1E8;     // mov rcx, rdi; call rdx; jmp +0x38D1A6
constexpr const char* MINIMAP_TEAM_VIRTUAL_ORIGINAL = "48 8B CF FF D2 EB B7";
constexpr QWORD MINIMAP_BIT_ONE_RVA = 0x38D15C;          // mov ebx, 1 (kept by the 64-player rewrite)
constexpr const char* MINIMAP_BIT_ONE_ORIGINAL = "BB 01 00 00 00";
constexpr QWORD MINIMAP_PLAYER_SHIFT_RVA = 0x38D159;     // lea ecx, [rax+0Dh]: player bit = entindex + 13 (kept by the 64-player rewrite)
constexpr const char* MINIMAP_PLAYER_SHIFT_ORIGINAL = "8D 48 0D";
constexpr size_t MINIMAP_PLAYER_SHIFT_OPERAND = 2;
constexpr QWORD MINIMAP_TEAM_EPILOGUE_RVA = 0x38D1BF;    // mov rbx, [rsp+30h] ... ret
constexpr const char* MINIMAP_TEAM_EPILOGUE_ORIGINAL = "48 8B 5C 24 30 48 8B 74 24 38 48 83 C4 20 5F C3";
constexpr QWORD MINIMAP_RETURN_DEFAULT_RVA = 0x38D1CF;   // mov rbx, [rsp+30h]; xor eax, eax ... ret
constexpr const char* MINIMAP_RETURN_DEFAULT_ORIGINAL = "48 8B 5C 24 30 33 C0 48 8B 74 24 38 48 83 C4 20 5F C3";

constexpr int32 ENTITY_MINIMAP_DEFAULT_MASK = 0x1A50;    // m_minimapData (+0x1A48) visibilityDefaultFlag
constexpr int32 ENTITY_MINIMAP_SHOW_MASK = 0x1A54;       // m_minimapData visibilityShowFlag

constexpr size_t MINIMAP_ORIGINAL_DEFAULT_DISP = 6;     // disp32 of 'test [rsi+1A50h], ebx'
constexpr size_t MINIMAP_ORIGINAL_JNZ_OPERAND = 11;     // rel8 of 'jnz return_default'
constexpr size_t MINIMAP_ORIGINAL_SHOW_DISP = 14;       // disp32 of 'and ebx, [rsi+1A54h]'

constexpr uint8 OPCODE_MAXTEAMS_CMP_EAX_IMM8[] = { 0x83, 0xF8 };
constexpr uint8 OPCODE_MAXTEAMS_JAE_REL8 = 0x73;
constexpr uint8 OPCODE_MAXTEAMS_JC_REL8 = 0x72;
constexpr uint8 OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[] = { 0x0F, 0xA3, 0x86 }; // bt [rsi+disp32], eax
constexpr uint8 OPCODE_MAXTEAMS_SBB_EBX_IMM8[] = { 0x83, 0xDB };            // sbb ebx, imm8
constexpr uint8 OPCODE_MAXTEAMS_XCHG_EAX_EBX = 0x93;
constexpr size_t MAXTEAMS_REL8_WIDTH = 1;
constexpr size_t MAXTEAMS_DISP32_WIDTH = 4;

constexpr int32 MaxTeams_ClientReadDisp32(const MaxPlayersBytes_t& bytes, const size_t nOffset)
{
	return int32(uint32(bytes.data[nOffset]) | uint32(bytes.data[nOffset + 1]) << 8
		| uint32(bytes.data[nOffset + 2]) << 16 | uint32(bytes.data[nOffset + 3]) << 24);
}

constexpr MaxPlayersBytes_t MinimapTeamTestBytes()
{
	const size_t nSiteSize = MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL).size;
	MaxPlayersBytes_t code;

	code.Emit({ OPCODE_MAXTEAMS_CMP_EAX_IMM8[0], OPCODE_MAXTEAMS_CMP_EAX_IMM8[1] });
	code.EmitValue(MAXTEAMS_REL8_WIDTH, TEAM_COUNT_MINIMAP_MASK);

	code.Emit(OPCODE_MAXTEAMS_JAE_REL8);
	code.EmitValue(MAXTEAMS_REL8_WIDTH, MaxPlayers_RelativeTo(MINIMAP_RETURN_DEFAULT_RVA, MINIMAP_TEAM_TEST_SITE_RVA + code.size + MAXTEAMS_REL8_WIDTH));

	code.Emit({ OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[0], OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[1], OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[2] });
	code.EmitValue(MAXTEAMS_DISP32_WIDTH, ENTITY_MINIMAP_DEFAULT_MASK);

	code.Emit(OPCODE_MAXTEAMS_JC_REL8);
	code.EmitValue(MAXTEAMS_REL8_WIDTH, MaxPlayers_RelativeTo(MINIMAP_RETURN_DEFAULT_RVA, MINIMAP_TEAM_TEST_SITE_RVA + code.size + MAXTEAMS_REL8_WIDTH));

	code.Emit({ OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[0], OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[1], OPCODE_MAXTEAMS_BT_RSI_DISP32_EAX[2] });
	code.EmitValue(MAXTEAMS_DISP32_WIDTH, ENTITY_MINIMAP_SHOW_MASK);

	code.Emit({ OPCODE_MAXTEAMS_SBB_EBX_IMM8[0], OPCODE_MAXTEAMS_SBB_EBX_IMM8[1] });
	code.EmitValue(MAXTEAMS_REL8_WIDTH, -1);

	code.Emit(OPCODE_MAXTEAMS_XCHG_EAX_EBX);

	// The replacement must end exactly at the epilogue it falls into.
	if (code.size != nSiteSize)
		code.bValid = false;

	return code;
}

// The original: the masks it tests, its jnz to the 'return 0' path, and its
// end at the epilogue.
static_assert(MaxTeams_ClientReadDisp32(MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL), MINIMAP_ORIGINAL_DEFAULT_DISP) == ENTITY_MINIMAP_DEFAULT_MASK);
static_assert(MaxTeams_ClientReadDisp32(MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL), MINIMAP_ORIGINAL_SHOW_DISP) == ENTITY_MINIMAP_SHOW_MASK);
static_assert(MINIMAP_TEAM_TEST_SITE_RVA + MINIMAP_ORIGINAL_JNZ_OPERAND + MAXTEAMS_REL8_WIDTH
	+ MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL).data[MINIMAP_ORIGINAL_JNZ_OPERAND] == MINIMAP_RETURN_DEFAULT_RVA);
static_assert(MINIMAP_TEAM_TEST_SITE_RVA + MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL).size == MINIMAP_TEAM_EPILOGUE_RVA);
static_assert(MINIMAP_TEAM_LOAD_RVA + MaxPlayers_ParseHex(MINIMAP_TEAM_LOAD_ORIGINAL).size == MINIMAP_TEAM_TEST_SITE_RVA);
// The virtual path's 'jmp rel8' lands on the site start.
static_assert(MINIMAP_TEAM_VIRTUAL_RVA + MaxPlayers_ParseHex(MINIMAP_TEAM_VIRTUAL_ORIGINAL).size
	+ int8(MaxPlayers_ParseHex(MINIMAP_TEAM_VIRTUAL_ORIGINAL).data[6]) == MINIMAP_TEAM_TEST_SITE_RVA);
// Player bits start right after the team bits: entindex 1 -> bit 14, so the
// mask holds TEAM_COUNT_MINIMAP_MASK team bits.
static_assert(MaxPlayers_ParseHex(MINIMAP_PLAYER_SHIFT_ORIGINAL).data[MINIMAP_PLAYER_SHIFT_OPERAND] + 1 == TEAM_COUNT_MINIMAP_MASK);
static_assert(TEAM_COUNT_MINIMAP_MASK <= TEAM_COUNT_SDK);
static_assert(MinimapTeamTestBytes().bValid);
static_assert(TEAM_COUNT_MINIMAP_MASK != 14 || MinimapTeamTestBytes() == MaxPlayers_ParseHex(
	"83 F8 0E 73 24 0F A3 86 50 1A 00 00 72 1B 0F A3 86 54 1A 00 00 83 DB FF 93"));

//-----------------------------------------------------------------------------
// Natives the GetTeamPlayerCount detour calls.
//-----------------------------------------------------------------------------
// C_Team* GetGlobalTeam(int iTeamNumber): linear search of g_Teams by team
// number, null when no C_Team has it.
static C_Team* (*s_MaxTeamsGetGlobalTeam)(int nTeamNumber);

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md). Formats the
// message and, when a client/UI script VM is running a native (VM vtable
// +0x280), raises it as a script error in that VM (vtable +600); the stock
// natives use it for their argument errors ("Invalid team #%d, must be <= %d."
// at +0xB1820, "Cannot get count for team %d." at +0x1726F4).
static void (*s_MaxTeamsClientScriptErrorf)(const char* pszFormat, ...);

//-----------------------------------------------------------------------------
// Purpose: script native GetTeamPlayerCount(team): script error and 0 for a
//          team number without a C_Team instead of a null dereference
//-----------------------------------------------------------------------------
DECLARE_HOOK(VClientMaxTeamsGetTeamPlayerCount,
	"client.dll + 0x34D140 : 48 83 EC 28 E8 27 3F E2 FF 48 8D 0D 90 2A E2 FF 48 8B 10 4C 8B 82 98 06 00 00",
	[](auto& hook, const int nTeamNumber) -> int
{
	if (!s_MaxTeamsGetGlobalTeam(nTeamNumber))
	{
		s_MaxTeamsClientScriptErrorf("GetTeamPlayerCount: no team %d on the client (teams 0..%d).", nTeamNumber, TEAM_COUNT_SDK - 1);
		return 0;
	}

	return hook.Original(nTeamNumber);
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VMaxTeamsClientBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x171070, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20").GetPtr(s_MaxTeamsGetGlobalTeam);
	Module_CheckedRVA(g_ClientDll, 0x3561D0, "48 8B C4 48 89 48 08 48 89 50 10 4C 89 40 18 4C 89 48 20 53 57 48 81 EC").GetPtr(s_MaxTeamsClientScriptErrorf);
	LogFunAdr("GetGlobalTeam", s_MaxTeamsGetGlobalTeam);
	LogFunAdr("ClientScriptErrorf", s_MaxTeamsClientScriptErrorf);
});

//-----------------------------------------------------------------------------
// Purpose: byte check of a site that is not written
//-----------------------------------------------------------------------------
static void MaxTeams_CheckClientSite(const QWORD nRVA, const char* const pszOriginal, const char* const pszSite)
{
	const MaxPlayersBytes_t original = MaxPlayers_ParseHex(pszOriginal);
	MaxPlayers_CheckBytes(g_ClientDll, nRVA, original.data, original.size, pszSite);
}

///////////////////////////////////////////////////////////////////////////////
// The m_Colors growth uses the space the 64-player C_PlayerResource layout
// frees, and the minimap team test is entered from the 64-player rewrite of
// the per-player test; both patch sets run first.
ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VMaxTeamsClientPatches, (VMaxPlayersClientPatches, VMaxPlayersPlayerResourcePatches), [](CModule&)
{
	for (const MaxTeamsClientSite_t& site : MAXTEAMS_CLIENT_SITES)
	{
		const MaxPlayersBytes_t original = MaxPlayers_ParseHex(site.pszOriginal);
		const MaxPlayersBytes_t patched = MaxTeams_ClientSiteBytes(site, true);
		MaxPlayers_Patch(g_ClientDll, site.nRVA, original.data, patched.data, original.size, site.pszWhat);
	}

	MaxTeams_CheckClientSite(COLORS_CTOR_START_RVA, COLORS_CTOR_START_ORIGINAL, "C_PlayerResource ctor: m_Colors fill start");
	MaxTeams_CheckClientSite(COLORS_LIVE_INDEX_RVA, COLORS_LIVE_INDEX_ORIGINAL, "IGameResources::GetTeamColor: live m_Colors index");

	MaxTeams_CheckClientSite(MINIMAP_TEAM_LOAD_RVA, MINIMAP_TEAM_LOAD_ORIGINAL, "minimap visibility: local player team load");
	MaxTeams_CheckClientSite(MINIMAP_TEAM_VIRTUAL_RVA, MINIMAP_TEAM_VIRTUAL_ORIGINAL, "minimap visibility: virtual team path");
	MaxTeams_CheckClientSite(MINIMAP_PLAYER_SHIFT_RVA, MINIMAP_PLAYER_SHIFT_ORIGINAL, "minimap visibility: player bit shift");
	MaxTeams_CheckClientSite(MINIMAP_BIT_ONE_RVA, MINIMAP_BIT_ONE_ORIGINAL, "minimap visibility: ebx = 1");
	MaxTeams_CheckClientSite(MINIMAP_TEAM_EPILOGUE_RVA, MINIMAP_TEAM_EPILOGUE_ORIGINAL, "minimap visibility: team path epilogue");
	MaxTeams_CheckClientSite(MINIMAP_RETURN_DEFAULT_RVA, MINIMAP_RETURN_DEFAULT_ORIGINAL, "minimap visibility: default path");

	const MaxPlayersBytes_t minimapOriginal = MaxPlayers_ParseHex(MINIMAP_TEAM_TEST_SITE_ORIGINAL);
	const MaxPlayersBytes_t minimapPatched = MinimapTeamTestBytes();
	MaxPlayers_Patch(g_ClientDll, MINIMAP_TEAM_TEST_SITE_RVA, minimapOriginal.data, minimapPatched.data, minimapOriginal.size,
		"minimap visibility: team test limited to the mask's team bits");
});
