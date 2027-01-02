//=============================================================================//
//
// Purpose: Game rules voice for MAX_PLAYERS_SDK players (docs/re/limits.md
//          1.5.3). Reimplements CVoiceGameMgr::ClientCommand (0x275C20),
//          CVoiceGameMgr::Update (0x275F10) and CMultiplayRules::ClientConnected
//          (0x19BE20) from their disassembly; the only change is the width of
//          the player masks and the player bound.
//
// The game's state (g_bWantModEnable 0xD3E4F0, g_PlayerModEnable 0xD3E4F4,
// g_BanMasks 0xD3E500, the sent-mask arrays 0xD3E540 and 0xD3E580) is only
// used by these three functions, so it is unused afterwards.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "game/server/maxplayers_server.h"
#include "game/shared/multiplay_gamerules.h"
#include "ivoiceserver.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "game/shared/voice_gamemgr.h"
#include "tier1/bitbuf.h"

static bool(*CVoiceGameMgr__ClientCommand)(CVoiceGameMgr* thisptr, CBaseEntity* pPlayer, const CCommand* pArgs);
static void(*CVoiceGameMgr__Update)(CVoiceGameMgr* thisptr);
static void(*v_VoiceServerDebug)(const char* pszFormat, ...);
static ConVar* g_pSvAllTalkConVar;
static CGameRules** g_ppServerGameRules;
static IVoiceServer** g_ppServerVoiceServer;

// One bit per player in a 64-bit mask.
static_assert(MAX_PLAYERS_SDK <= 64, "voice player masks are 64 bits");
static_assert(MAX_PLAYER_ARRAY_SDK == MAX_PLAYERS_SDK + 1, "voice tables are indexed by entity index");

// CVoiceGameMgr: double m_UpdateInterval. CGameRules::Think (0x15D4C0) adds
// the frame time and calls Update once it reaches 0.3 s; Update clears it.
constexpr ptrdiff_t VOICEGAMEMGR_UPDATE_INTERVAL_OFFSET = 0x10;


// 'vban' takes one hex dword per 32 players.
constexpr int VOICE_MASK_DWORDS = (MAX_PLAYERS_SDK + 31) / 32;
constexpr int VOICE_DWORD_BITS = 32;
// VoiceMask carries one long per mask: client.dll's handler reads one, so the
// message keeps the stock layout and holds players 1..32.
constexpr int VOICEMASK_WIRE_DWORDS = 1;
// WriteLong as the game writes it (WriteSBitLong(value, 32)): the low 31
// bits, then the sign bit.
constexpr int VOICEMASK_LONG_LOW_BITS = 31;
constexpr uint32 VOICEMASK_LONG_LOW_MASK = 0x7FFFFFFFu;
constexpr int VOICEMASK_BYTE_BITS = 8;

// Last argument of IVEngineServer::UserMessageBegin in the game's voice
// manager (SayText passes false).
constexpr bool VOICE_USERMESSAGE_BEGIN_FLAG = true;
constexpr int VOICE_USERMESSAGE_UNREGISTERED = -1;

// Voice state per player. Arrays are indexed by entity index (0 unused);
// bit 'entity index - 1' of a mask stands for that player.
static uint64 s_nWantModEnable;                                  // RequestState is due.
static uint64 s_nPlayerModEnable;                                // The client runs the voice mod (VModEnable).
static uint64 s_nBanMasks[MAX_PLAYER_ARRAY_SDK];                 // Players the listener banned ('vban').
static uint64 s_nSentGameRulesMasks[MAX_PLAYER_ARRAY_SDK];       // Game rules mask of the last VoiceMask.
static uint64 s_nSentBanMasks[MAX_PLAYER_ARRAY_SDK];             // Ban mask of the last VoiceMask.
static uint64 s_nAppliedListenMasks[MAX_PLAYER_ARRAY_SDK];       // Listen mask last passed to the engine.
static bool s_bAppliedListenMaskValid[MAX_PLAYER_ARRAY_SDK];     // False when the engine mask was cleared.

//-----------------------------------------------------------------------------
// Purpose: players the voice manager covers: the stock code caps this at 16
//          (m_nMaxPlayers, set from gpGlobals->maxClients by the CGameRules
//          constructor), the masks at MAX_PLAYERS_SDK
//-----------------------------------------------------------------------------
static int Voice_GetMaxPlayers()
{
	return std::min((*g_ppServerGameGlobals)->maxClients, MAX_PLAYERS_SDK);
}

static uint64 Voice_PlayerBit(const int nClient)
{
	return uint64(1) << nClient;
}

static uint32 Voice_GetDWord(const uint64 nMask, const int nDWord)
{
	return static_cast<uint32>(nMask >> (nDWord * VOICE_DWORD_BITS));
}

static void Voice_SetDWord(uint64& nMask, const int nDWord, const uint32 nValue)
{
	const int nShift = nDWord * VOICE_DWORD_BITS;
	nMask = (nMask & ~(uint64(UINT32_MAX) << nShift)) | (uint64(nValue) << nShift);
}

static bool Voice_IsPlayer(CBaseEntity* const pEntity)
{
	return pEntity->IsPlayer();
}

//-----------------------------------------------------------------------------
// Purpose: starts a user message for the filter as the voice manager does
// Output : the message buffer (also the active message), null when the
//          engine returned none
//-----------------------------------------------------------------------------
static bf_write* Voice_MessageBegin(CRecipientFilter& filter, const char* const pszName)
{
	const char* pszLookup = pszName;
	const int nIndex = v_UserMessage_LookupIndex(nullptr, &pszLookup);

	if (nIndex == VOICE_USERMESSAGE_UNREGISTERED)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "UserMessageBegin:  Unregistered message '%s'\n", pszName);

	bf_write* const pMessage = UTIL_GetServerEngine()->UserMessageBegin(
		&filter, nIndex, pszName, VOICE_USERMESSAGE_BEGIN_FLAG);

	*g_ppActiveUserMessage = pMessage;
	return pMessage;
}

//-----------------------------------------------------------------------------
// Purpose: WriteLong of the active message (bit-identical to 32 raw bits)
//-----------------------------------------------------------------------------
static void Voice_WriteLong(bf_write* const pMessage, const uint32 nValue)
{
	bf_write::WriteUBitLong(pMessage, nValue & VOICEMASK_LONG_LOW_MASK, VOICEMASK_LONG_LOW_BITS);
	v_MessageWriteBool((nValue >> VOICEMASK_LONG_LOW_BITS) != 0);
}

//-----------------------------------------------------------------------------
// Purpose: replaces CVoiceGameMgr::ClientCommand
// Input  : *thisptr - g_VoiceGameMgr
//          *pPlayer - the player that sent the command
//          *pArgs - the command
// Output : true when the command was handled
//-----------------------------------------------------------------------------
bool CVoiceGameMgr::ClientCommand(CBaseEntity* pPlayer, const CCommand* pArgs)
{
	const CCommand& args = *pArgs;
	const int nClient = SvMaxPlayers_IndexOfEdict(SvMaxPlayers_EntityEdict(pPlayer)) - 1;

	if (nClient < 0 || nClient >= Voice_GetMaxPlayers())
	{
		v_VoiceServerDebug("CVoiceGameMgr::ClientCommand: cmd %s from invalid client (%d)\n", args.Arg(0), nClient);
		return true;
	}

	const int nEntity = nClient + 1;

	if (_stricmp(args.Arg(0), "vban") == 0 && args.ArgC() >= 2)
	{
		for (int i = 1; i < args.ArgC(); i++)
		{
			unsigned int nMask = 0;
			sscanf_s(args.Arg(i), "%x", &nMask);

			if (i <= VOICE_MASK_DWORDS)
			{
				v_VoiceServerDebug("CVoiceGameMgr::ClientCommand: vban (0x%x) from %d\n", nMask, nClient);
				Voice_SetDWord(s_nBanMasks[nEntity], i - 1, nMask);
			}
			else
			{
				v_VoiceServerDebug("CVoiceGameMgr::ClientCommand: invalid index (%d)\n", i);
			}
		}

		return true;
	}

	if (_stricmp(args.Arg(0), "VModEnable") == 0 && args.ArgC() >= 2)
	{
		const bool bEnable = atoi(args.Arg(1)) != 0;
		v_VoiceServerDebug("CVoiceGameMgr::ClientCommand: VModEnable (%d)\n", bEnable);

		const uint64 nBit = Voice_PlayerBit(nClient);

		if (bEnable)
			s_nPlayerModEnable |= nBit;
		else
			s_nPlayerModEnable &= ~nBit;

		s_nWantModEnable &= ~nBit;
		return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: replaces CVoiceGameMgr::Update: for every player, requests its
//          VModEnable state once, sends the masks when they changed and sets
//          which players it hears
// Input  : *thisptr - g_VoiceGameMgr
//-----------------------------------------------------------------------------
void CVoiceGameMgr::Update()
{
	auto* const thisptr = this;
	*reinterpret_cast<double*>(reinterpret_cast<uint8*>(thisptr) + VOICEGAMEMGR_UPDATE_INTERVAL_OFFSET) = 0.0;

	const bool bAllTalk = g_pSvAllTalkConVar->GetInt() != 0
		|| (*g_ppServerGameRules)->IsAllTalk();

	const int nMaxPlayers = Voice_GetMaxPlayers();

	for (int nClient = 0; nClient < nMaxPlayers; nClient++)
	{
		CBaseEntity* const pListener = SvMaxPlayers_PlayerByIndex(nClient + 1);

		if (!pListener || !Voice_IsPlayer(pListener))
			continue;

		// CSingleUserRecipientFilter: same members and IRecipientFilter
		// methods as CRecipientFilter, unreliable.
		CRecipientFilter filter;
		filter.AddRecipient(pListener);

		const int nEntity = nClient + 1;
		const uint64 nBit = Voice_PlayerBit(nClient);

		if (s_nWantModEnable & nBit)
		{
			Voice_MessageBegin(filter, "RequestState");
			UserMessage_End();

			s_nWantModEnable &= ~nBit;
		}

		uint64 nGameRulesMask = 0;

		if (s_nPlayerModEnable & nBit)
		{
			for (int nOther = 0; nOther < nMaxPlayers; nOther++)
			{
				CBaseEntity* const pTalker = SvMaxPlayers_PlayerByIndex(nOther + 1);

				if (pTalker && Voice_IsPlayer(pTalker) && (bAllTalk || CVoiceGameMgrHelper::CanPlayerHearPlayer(pListener, pTalker)))
					nGameRulesMask |= Voice_PlayerBit(nOther);
			}
		}

		const uint64 nBanMask = s_nBanMasks[nEntity];
		const uint64 nListenMask = nGameRulesMask & ~nBanMask;

		if (nGameRulesMask != s_nSentGameRulesMasks[nEntity] || nBanMask != s_nSentBanMasks[nEntity])
		{
			s_nSentGameRulesMasks[nEntity] = nGameRulesMask;
			s_nSentBanMasks[nEntity] = nBanMask;

			bf_write* const pMessage = Voice_MessageBegin(filter, "VoiceMask");

			if (!pMessage)
				Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "WriteLong called with no active message\n");

			for (int nDWord = 0; nDWord < VOICEMASK_WIRE_DWORDS; nDWord++)
			{
				Voice_WriteLong(pMessage, Voice_GetDWord(nGameRulesMask, nDWord));
				Voice_WriteLong(pMessage, Voice_GetDWord(nBanMask, nDWord));
			}

			bf_write::WriteUBitLong(pMessage, (s_nPlayerModEnable & nBit) ? 1 : 0, VOICEMASK_BYTE_BITS);
			UserMessage_End();
		}

		// Tell the engine. Applying 64 listener x talker pairs every update is
		// O(N^2) work in a 0.3 s tick; only push when the mask changed or the
		// engine's copy was cleared.
		if (s_bAppliedListenMaskValid[nEntity] && s_nAppliedListenMasks[nEntity] == nListenMask)
			continue;

		IVoiceServer* const pVoiceServer = *g_ppServerVoiceServer;

		for (int nOther = 0; nOther < MAX_PLAYERS_SDK; nOther++)
		{
			const uint64 nOtherBit = Voice_PlayerBit(nOther);
			const bool bCanHear = (nListenMask & nOtherBit) != 0;

			pVoiceServer->SetClientListening(nClient + 1, nOther + 1, bCanHear);
		}

		s_nAppliedListenMasks[nEntity] = nListenMask;
		s_bAppliedListenMaskValid[nEntity] = true;
	}
}
// The stock voice player cap, left unpatched: the replacements above do not
// read m_nMaxPlayers. 'mov ecx,[rax+20h]; mov eax,10h; cmp ecx,eax;
// cmovg ecx,eax; mov [m_nMaxPlayers],ecx' in the CGameRules constructor.
static constexpr SvMaxPlayersSite_t s_VoiceMaxPlayersClamp =
	{ 0x15CA25, 19, 4, SV_OPERAND_S32, { 0x8B, 0x48, 0x20, 0xB8, 0x10, 0x00, 0x00, 0x00, 0x3B, 0xC8, 0x0F, 0x4F, 0xC8, 0x89, 0x0D, 0x80, 0xEE, 0x9D, 0x00 } };

static_assert(SvMaxPlayers_ReadOperand(s_VoiceMaxPlayersClamp) == MAX_PLAYERS_STOCK);

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersVoice, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x275B70, "48 89 4C 24 08 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 B8 40 10 00 00").GetPtr(v_VoiceServerDebug);
	g_pSvAllTalkConVar = g_ServerDll.Offset(0xB3B8D0).RCast<ConVar*>();
	g_ppServerGameRules = g_ServerDll.Offset(0xC31140).RCast<CGameRules**>();
	g_ppServerVoiceServer = g_ServerDll.Offset(0xC31080).RCast<IVoiceServer**>();
	LogFunAdr("VoiceServerDebug", v_VoiceServerDebug);
	LogVarAdr("sv_alltalk", g_pSvAllTalkConVar);
	LogVarAdr("g_pGameRules", g_ppServerGameRules);
	LogVarAdr("g_pVoiceServer", g_ppServerVoiceServer);
});

ON_DLL_LOAD("server_local.dll", VServerMaxPlayersVoiceChecks, [](CModule&)
{
	// Unconditional: the voice tables are sized for MAX_PLAYERS_SDK and
	// bounded by gpGlobals->maxClients, which also covers the stock slots.
	SvMaxPlayers_CheckSite(s_VoiceMaxPlayersClamp, "CGameRules voice m_nMaxPlayers");
});

DECLARE_HOOK(VServerMaxPlayersVoiceClientCommand, "server_local.dll + 0x275C20 : 40 56 41 55 41 57 48 83 EC 30 49 8B F0 45 33 ED 4C 8B 42 40 4D 85 C0 75", &CVoiceGameMgr__ClientCommand, &CVoiceGameMgr::ClientCommand);
DECLARE_HOOK(VServerMaxPlayersVoiceUpdate, "server_local.dll + 0x275F10 : 40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC A8 00 00 00", &CVoiceGameMgr__Update, &CVoiceGameMgr::Update);

void VoiceGameMgr_OnListenMaskCleared(const int nSlot)
{
	if (nSlot < 0 || nSlot >= MAX_PLAYERS_SDK)
		return;

	const int nEntity = nSlot + 1;
	const uint64 nBit = Voice_PlayerBit(nSlot);

	// VoiceServer_ClearListenMask zeroed this slot's engine listen row
	// (e.g. during CGameClient::Inactivate across changelevel); invalidate
	// every listener's cached bit for this sender and this slot's own row so
	// CVoiceGameMgr::Update pushes the live masks back to the engine.
	for (int i = 0; i < MAX_PLAYER_ARRAY_SDK; i++)
		s_nAppliedListenMasks[i] &= ~nBit;
	s_bAppliedListenMaskValid[nEntity] = false;
}

void Voice_ResetClientState(edict_t* pEntity)
{
	const int nClient = SvMaxPlayers_IndexOfEdict(pEntity) - 1;

	if (nClient >= 0 && nClient < MAX_PLAYERS_SDK)
	{
		const int nEntity = nClient + 1;
		const uint64 nBit = Voice_PlayerBit(nClient);

		s_nWantModEnable |= nBit;
		s_nBanMasks[nEntity] = 0;
		s_nSentGameRulesMasks[nEntity] = 0;
		s_nSentBanMasks[nEntity] = 0;

		VoiceGameMgr_OnListenMaskCleared(nClient);
	}
}

ON_DLL_LOAD("server_local.dll", VVoiceGameMgrBindings, [](CModule&)
{
	g_pVoiceGameMgr = g_ServerDll.Offset(0xB3B8B0).RCast<CVoiceGameMgr*>();
	LogVarAdr("g_VoiceGameMgr", g_pVoiceGameMgr);
});
