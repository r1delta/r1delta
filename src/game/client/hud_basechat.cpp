//=============================================================================//
//
// Purpose: Chat lines from 'SayText' in the VGUI chat panels: team coloured
//          names, localized dead and team prefixes, ANSI colours, a sanitized
//          text and a console copy of every line. Unicode chat input.
//
//=============================================================================//
#include "core/stdafx.h"
#include "localize/localize.h"
#include "game/client/hud_basechat.h"
#include "game/client/usermessage_bitbuf.h"
#include "game/client/localchatwriter.h"
#include "game/shared/ffa_targeting.h"
#include "game/client/cdll_client_int.h"
#include "cdll_int.h"
#include "game/client/c_baseplayer.h"
#include "game/shared/util_shared.h"
/* ==== CBASEHUDCHAT ==================================================================================================================================== */
// 'SayText' user message handler (game/client/hud_basechat.cpp). The stock
// one hands the line to the Coherent UI chat, which the SDK does not render.
inline void(*CBaseHudChat__MsgFunc_SayText)(CUserMessageReader* pMsg);

// CBaseHudChatInputLine::CBaseHudChatInputLine(vgui::Panel* pParent); r8 is
// spilled to its home slot and that slot is reused as a temporary, not read.
inline void*(*CBaseHudChatInputLine__CBaseHudChatInputLine)(CBaseHudChatInputLine* thisptr, void* pParent);

// True when the player of entity index 'nPlayerIndex' + 1 is on the client's
// mute list; 'SayText' drops the lines of muted players.
inline bool(*v_IsPlayerMuted)(int nPlayerIndex);
/* ==== CBASEHUDCHAT ==================================================================================================================================== */
// Opens the chat panel's input line in the message mode 'always on' (3):
// sets the mode, clears the entry, sets the '#CHAT_SAY' prompt, shows the
// history and the input line and enables keyboard and mouse input on the
// panel. Does nothing when the panel already is in that mode. Only this
// function and CBaseHudChat::StopMessageMode (+0x1E2BA0) write the mode in
// TFO's client.dll: there is no entry to the say (1) and say_team (2) modes.
// Unlike the 2015 client's CBaseHudChat::StartMessageMode (R1 client.dll
// +0x17D650) it does not request the keyboard focus for the input line.
inline void(*CBaseHudChat__StartMessageModeAlwaysOn)(CBaseHudChat* thisptr);
void CBaseHudChat::StartMessageModeAlwaysOn()
{
	CBaseHudChat__StartMessageModeAlwaysOn(this);
}



// Team numbers of the two playing teams; other teams are spectators.
constexpr int TEAM_IMC = 2;
constexpr int TEAM_MILITIA = 3;
constexpr int TEAM_INVALID = -1;

// Largest 'SayText' text, terminator included.
constexpr int SAYTEXT_MAX_LENGTH = 256;

// Bytes of a localized prefix converted to UTF-8 for the console.
constexpr size_t CHAT_PREFIX_UTF8_SIZE = 128;

// Bytes of the console copy of a chat line.
constexpr size_t CHAT_ECHO_SIZE = 1024;

// Shown for a sender the engine has no name for.
static const char* const s_pszUnknownName = "?UNKNOWN?";

//-----------------------------------------------------------------------------
// Purpose: length of the ANSI SGR sequence ("ESC[" digits ';' ':' "m") at
//          'pszText', or 0 when it is none
//-----------------------------------------------------------------------------
static size_t HudChat_AnsiSgrLength(const char* const pszText)
{
	if (pszText[0] != '\x1B' || pszText[1] != '[')
		return 0;

	for (size_t i = 2; pszText[i]; i++)
	{
		const char c = pszText[i];

		if (c == 'm')
			return i + 1;

		if ((c < '0' || c > '9') && c != ';' && c != ':')
			return 0;
	}

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: replaces invalid UTF-8 and control characters other than line
//          breaks with spaces; valid ANSI SGR sequences are kept when
//          'bAllowColorCodes' is set
//-----------------------------------------------------------------------------
static void HudChat_SanitizeText(char* const pszText, const bool bAllowColorCodes)
{
	size_t i = 0;

	while (pszText[i])
	{
		const unsigned char c = static_cast<unsigned char>(pszText[i]);

		if (c < 0x80)
		{
			if (c == '\x1B')
			{
				const size_t nSgrLen = bAllowColorCodes ? HudChat_AnsiSgrLength(pszText + i) : 0;

				if (nSgrLen)
				{
					i += nSgrLen;
					continue;
				}

				pszText[i] = ' ';
			}
			else if (iscntrl(c) && c != '\n' && c != '\r')
			{
				pszText[i] = ' ';
			}

			i++;
			continue;
		}

		// Lead byte of a 2, 3 or 4 byte sequence; anything else here is an
		// invalid byte.
		size_t nSeqLen = 0;

		if (c >= 0xC2 && c <= 0xDF)
			nSeqLen = 2;
		else if (c >= 0xE0 && c <= 0xEF)
			nSeqLen = 3;
		else if (c >= 0xF0 && c <= 0xF4)
			nSeqLen = 4;

		size_t nValid = 1;

		while (nSeqLen && nValid < nSeqLen && (static_cast<unsigned char>(pszText[i + nValid]) & 0xC0) == 0x80)
			nValid++;

		if (nSeqLen && nValid == nSeqLen)
		{
			i += nSeqLen;
			continue;
		}

		// Erase the lead byte and the continuation bytes that followed it.
		for (size_t j = 0; j < nValid; j++)
			pszText[i + j] = ' ';

		i += nValid;
	}
}

//-----------------------------------------------------------------------------
// Purpose: UTF-8 copy of a localized prefix for the console
//-----------------------------------------------------------------------------
static void HudChat_PrefixToUTF8(const wchar_t* const pwszPrefix, char (&szOut)[CHAT_PREFIX_UTF8_SIZE])
{
	const int nLen = WideCharToMultiByte(CP_UTF8, 0, pwszPrefix, -1, szOut, int(sizeof(szOut)), nullptr, nullptr);

	if (nLen <= 0)
		szOut[0] = '\0';
}

//-----------------------------------------------------------------------------
// Purpose: writes one chat line to every chat panel and to the console
// Input  : *pszText - message, sanitized in place
//          nSender  - entity index of the sender; 0 for a line without name
//          bTeam    - team chat
//          bDead    - sent by a dead player
//-----------------------------------------------------------------------------
static void HudChat_DisplayMessage(char* const pszText, const int nSender, const bool bTeam, const bool bDead)
{
	const bool bAnonymous = nSender == 0;

	player_info_t playerInfo = {};
	const char* pszName = "";
	int nLocalTeam = TEAM_INVALID;
	int nSenderTeam = TEAM_INVALID;
	bool bDistinctFfaPlayer = false;

	if (!bAnonymous)
	{
		IVEngineClient* const pEngineClient = static_cast<IVEngineClient*>(*g_ppEngineClient);
		const bool bHasInfo = pEngineClient &&
			pEngineClient->GetPlayerInfo(nSender, &playerInfo);

		playerInfo.szName[MAX_PLAYER_NAME_LENGTH - 1] = '\0';
		pszName = bHasInfo && playerInfo.szName[0] ? playerInfo.szName : s_pszUnknownName;

		C_BaseEntity* const pLocalPlayer = C_BasePlayer::GetLocalPlayer(-1);
		C_BaseEntity* const pSender = static_cast<C_BaseEntity*>(v_UTIL_PlayerByIndex(nSender));

		if (pLocalPlayer && pSender)
		{
			nLocalTeam = pLocalPlayer->GetTeamNumber();
			nSenderTeam = pSender->GetTeamNumber();
			bDistinctFfaPlayer = pLocalPlayer != pSender && FFA_IsClientFfaBased();
		}
	}

	const wchar_t* pwszDeadPrefix = L"";
	const wchar_t* pwszTeamPrefix = L"";

	if (bDead)
	{
		if (const wchar_t* const pwszFound = Localize_Find("#HUD_CHAT_DEAD_PREFIX"))
			pwszDeadPrefix = pwszFound;
	}

	if (bTeam)
	{
		if (const wchar_t* const pwszFound = Localize_Find("#HUD_CHAT_TEAM_PREFIX"))
			pwszTeamPrefix = pwszFound;
	}

	// Free for all: every other player has the enemy colour.
	EChatSwatch eNameColor = EChatSwatch::MAIN_TEXT;

	if (nSenderTeam != TEAM_INVALID)
	{
		if (nSenderTeam != TEAM_IMC && nSenderTeam != TEAM_MILITIA)
		{
			if (const wchar_t* const pwszFound = Localize_Find("#HUD_CHAT_SPEC_PREFIX"))
				pwszTeamPrefix = pwszFound;
		}
		else
		{
			const int nEnemyTeam = nSenderTeam == TEAM_IMC ? TEAM_MILITIA : TEAM_IMC;
			eNameColor = bDistinctFfaPlayer || nLocalTeam == nEnemyTeam ? EChatSwatch::ENEMY_TEAM_NAME : EChatSwatch::SAME_TEAM_NAME;
		}
	}

	HudChat_SanitizeText(pszText, true);

	LocalChatWriter_InsertChar(L'\n');
	LocalChatWriter_InsertSwatchColorChange(eNameColor);
	LocalChatWriter_InsertText(pwszDeadPrefix);
	LocalChatWriter_InsertText(pwszTeamPrefix);
	LocalChatWriter_InsertText(pszName, strlen(pszName));

	if (!bAnonymous)
	{
		LocalChatWriter_InsertSwatchColorChange(EChatSwatch::MAIN_TEXT);
		LocalChatWriter_InsertChar(L':');
		LocalChatWriter_InsertChar(L' ');
	}

	LocalChatWriter_Write(pszText);

	char szDeadPrefix[CHAT_PREFIX_UTF8_SIZE];
	char szTeamPrefix[CHAT_PREFIX_UTF8_SIZE];
	HudChat_PrefixToUTF8(pwszDeadPrefix, szDeadPrefix);
	HudChat_PrefixToUTF8(pwszTeamPrefix, szTeamPrefix);

	char szEcho[CHAT_ECHO_SIZE];
	snprintf(szEcho, sizeof(szEcho), "%s%s%s%s%s", szDeadPrefix, szTeamPrefix, pszName, bAnonymous ? "" : ": ", pszText);

	Msg(eDLL_T::NONE, "*** CHAT *** %s\n", szEcho);
}

//-----------------------------------------------------------------------------
// Purpose: 'SayText' (byte sender, string text, bit team, bit dead), as the
//          R1Delta server sends it; the stock handler reads at most 127
//          characters, drops the dead flag and only feeds the Coherent UI chat
//-----------------------------------------------------------------------------
void CBaseHudChat::MsgFunc_SayText(CUserMessageReader* pMsg)
{
	const int nSender = pMsg->ReadByte();

	char szText[SAYTEXT_MAX_LENGTH];

	if (!pMsg->ReadString(szText, sizeof(szText)))
		return;

	const bool bTeam = pMsg->ReadOneBit();
	const bool bDead = pMsg->ReadOneBit();

	// Sender 0 is the server itself, no player to look up.
	if (nSender > 0 && v_IsPlayerMuted(nSender - 1))
		return;

	HudChat_DisplayMessage(szText, nSender, bTeam, bDead);
}

//-----------------------------------------------------------------------------
// Purpose: the chat entry only takes ASCII characters; allow the others
//-----------------------------------------------------------------------------
void* CBaseHudChatInputLine::Construct(void* pParent)
{
	void* const pResult = CBaseHudChatInputLine__CBaseHudChatInputLine(this, pParent);
	Input()->AllowNonAsciiCharacters() = true;

	return pResult;
}

ON_DLL_LOAD_CLIENT("client.dll", VHudChatBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ClientDll, 0x4B78A0, "48 83 EC 28 FF C1 83 F9 FE 7F 1C B8 FE 0F 00 00 48 8D 15").GetPtr(v_IsPlayerMuted);
	LogFunAdr("IsPlayerMuted", v_IsPlayerMuted);
});

DECLARE_HOOK(VHudChat_CBaseHudChat__MsgFunc_SayText, "client.dll + 0x1E2EF0 : 40 55 56 57 48 81 EC 50 03 00 00 48 C7 44 24 70 FE FF FF FF", &CBaseHudChat__MsgFunc_SayText, &CBaseHudChat::MsgFunc_SayText);

DECLARE_HOOK(VHudChat_CBaseHudChatInputLine__CBaseHudChatInputLine, "client.dll + 0x1E1BF0 : 4C 89 44 24 18 48 89 4C 24 08 57 48 83 EC 30 48 C7 44 24 20", &CBaseHudChatInputLine__CBaseHudChatInputLine, &CBaseHudChatInputLine::Construct);
ON_DLL_LOAD_CLIENT("client.dll", VChatCommandsBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ClientDll, 0x1E2A90, "40 56 48 83 EC 20 83 B9 BC 02 00 00 03 48 8B F1 0F 84").GetPtr(CBaseHudChat__StartMessageModeAlwaysOn);
	LogFunAdr("CBaseHudChat::StartMessageModeAlwaysOn", CBaseHudChat__StartMessageModeAlwaysOn);
});
