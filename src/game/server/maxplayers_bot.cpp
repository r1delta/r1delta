//=============================================================================//
//
// Purpose: The bot think state array for MAX_CLIENTS_SDK entity indices.
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxplayers.h"
#include "game/server/maxplayers_bot.h"

// g_BotData: 'BotData_t g_BotData[16]' (0x34 bytes each) at 0xE065F0.
static constexpr QWORD BOTDATA_RVA = 0xE065F0;
static constexpr size_t BOTDATA_SIZE = 0x34;
static constexpr int BOTDATA_STOCK_COUNT = MAX_PLAYERS_STOCK;
// Indexed by entindex - 1, entity indices 1..MAX_CLIENTS_SDK.
static constexpr int BOTDATA_SDK_COUNT = MAX_CLIENTS_SDK;
static_assert(BOTDATA_SDK_COUNT <= 127, "the constructor's loop count is patched as one byte of an imm32");

// Static constructor 0x5A140: 'mov edi, 10h' (record count), then
// 'lea rbx, g_BotData' and a loop calling the record constructor 0x55AA30.
static constexpr QWORD BOTDATA_CTOR_COUNT_RVA = 0x5A14A;
static const uint8 s_CtorCount[] = { 0xBF, 0x10, 0x00, 0x00, 0x00 }; // mov edi, 10h
static constexpr size_t BOTDATA_CTOR_COUNT_IMM = 1;

struct BotDataRef_t
{
	QWORD m_nRVA;
	uint8 m_Bytes[7];
};

// Every reference to the array (operand scan of .text: these two only).
static const BotDataRef_t s_BotDataRefs[] =
{
	{ 0x5A14F, { 0x48, 0x8D, 0x1D, 0x9A, 0xC4, 0xDA, 0x00 } },  // lea rbx, g_BotData (static constructor)
	{ 0x55AE09, { 0x48, 0x8D, 0x05, 0xE0, 0xB7, 0x8A, 0x00 } }, // lea rax, g_BotData (Bot_Think, after 'imul r14, rcx, 34h')
};
static constexpr size_t BOTDATA_REF_DISP = 3;

static_assert(BOTDATA_STOCK_COUNT == 0x10);

static uint8* s_pBotData = nullptr;

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersBot, [](CModule&)
{
	s_pBotData = MaxPlayers_AllocNearModule(g_ServerDll, BOTDATA_SDK_COUNT * BOTDATA_SIZE, PAGE_READWRITE);
	if (!s_pBotData)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: no memory near server_local.dll for %d bot records\n", BOTDATA_SDK_COUNT);
	LogVarAdr("g_BotData (SDK)", s_pBotData);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VServerMaxPlayersBotPatches, VServerMaxPlayersBot, [](CModule&)
{
	// Byte patches; the records are in use until the process exits.
	MaxPlayers_CheckBytes(g_ServerDll, BOTDATA_CTOR_COUNT_RVA, s_CtorCount, sizeof(s_CtorCount), "g_BotData constructor count");
	for (const BotDataRef_t& ref : s_BotDataRefs)
		MaxPlayers_CheckBytes(g_ServerDll, ref.m_nRVA, ref.m_Bytes, sizeof(ref.m_Bytes), "g_BotData reference");

	// The constructor runs with the module's CRT initializers, after this.
	const uint8 nCount = uint8(BOTDATA_SDK_COUNT);
	MaxPlayers_WriteBytes(g_ServerDll, BOTDATA_CTOR_COUNT_RVA + BOTDATA_CTOR_COUNT_IMM, &nCount, sizeof(nCount));

	const QWORD nOld = g_ServerDll.GetModuleBase() + BOTDATA_RVA;
	const int64 nDelta = int64(reinterpret_cast<QWORD>(s_pBotData)) - int64(nOld);

	for (const BotDataRef_t& ref : s_BotDataRefs)
	{
		int32 nDisp;
		memcpy(&nDisp, ref.m_Bytes + BOTDATA_REF_DISP, sizeof(nDisp));

		const int64 nNew = int64(nDisp) + nDelta;
		if (nNew < INT32_MIN || nNew > INT32_MAX)
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "MaxPlayers: g_BotData reference at server_local.dll+0x%llX out of range after the move\n", ref.m_nRVA);

		const int32 nNewDisp = int32(nNew);
		MaxPlayers_WriteBytes(g_ServerDll, ref.m_nRVA + BOTDATA_REF_DISP, reinterpret_cast<const uint8*>(&nNewDisp), sizeof(nNewDisp));
	}
});
