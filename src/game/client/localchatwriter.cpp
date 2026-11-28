//=============================================================================//
//
// Purpose: Writes coloured text into the client's chat panels, with ANSI SGR
//          escapes selecting the colours.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "game/client/hud_basechat.h"
#include "game/client/localchatwriter.h"


// UTF-16 units converted per RichText insertion.
constexpr size_t CHAT_INSERT_BUFFER_LENGTH = 512;

// SGR parameter values.
constexpr unsigned long SGR_RESET = 0;
constexpr unsigned long SGR_FOREGROUND_DEFAULT = 39;
constexpr unsigned long SGR_FOREGROUND_DARK_FIRST = 30;
constexpr unsigned long SGR_FOREGROUND_EXTENDED = 38;
constexpr unsigned long SGR_FOREGROUND_LIGHT_FIRST = 90;
constexpr unsigned long SGR_SWATCH_FIRST = 110;
constexpr unsigned long SGR_EXTENDED_RGB = 2;
constexpr unsigned long SGR_EXTENDED_256 = 5;

constexpr unsigned long PALETTE_SIZE = 8;
constexpr unsigned long COLOR256_LIGHT_FIRST = 8;
constexpr unsigned long COLOR256_CUBE_FIRST = 16;
constexpr unsigned long COLOR256_GREY_FIRST = 232;
constexpr unsigned long COLOR256_CUBE_SIDE = 6;
constexpr unsigned long COLOR256_CUBE_STEP = 51;
constexpr unsigned long COLOR256_GREY_STEP = 10;
constexpr unsigned long COLOR256_GREY_BASE = 8;
// Values from here on are rejected, as by the original writer.
constexpr unsigned long COLOR_COMPONENT_LIMIT = UCHAR_MAX;

constexpr int COLOR_OPAQUE = 255;

static const Color s_DarkColors[PALETTE_SIZE] =
{
	Color(0, 0, 0, COLOR_OPAQUE),
	Color(205, 49, 49, COLOR_OPAQUE),
	Color(13, 188, 121, COLOR_OPAQUE),
	Color(229, 229, 16, COLOR_OPAQUE),
	Color(36, 114, 200, COLOR_OPAQUE),
	Color(188, 63, 188, COLOR_OPAQUE),
	Color(17, 168, 205, COLOR_OPAQUE),
	Color(229, 229, 229, COLOR_OPAQUE),
};

static const Color s_LightColors[PALETTE_SIZE] =
{
	Color(102, 102, 102, COLOR_OPAQUE),
	Color(241, 76, 76, COLOR_OPAQUE),
	Color(35, 209, 139, COLOR_OPAQUE),
	Color(245, 245, 67, COLOR_OPAQUE),
	Color(59, 142, 234, COLOR_OPAQUE),
	Color(214, 112, 214, COLOR_OPAQUE),
	Color(41, 184, 219, COLOR_OPAQUE),
	Color(255, 255, 255, COLOR_OPAQUE),
};

static const EChatSwatch s_Swatches[] =
{
	EChatSwatch::MAIN_TEXT,
	EChatSwatch::SAME_TEAM_NAME,
	EChatSwatch::ENEMY_TEAM_NAME,
};


//-----------------------------------------------------------------------------
// Purpose: finds a fade ConVar of the client, which registers both before it
//          creates a chat panel
//-----------------------------------------------------------------------------
static ConVar* LocalChatWriter_FindFadeVar(const char* const pszName)
{
	ConVar* const pVar = g_pCVar->FindVar(pszName);

	if (!pVar)
		Error(eDLL_T::CLIENT, 0, "%s: client ConVar '%s' not found; chat lines written by the SDK do not fade\n", __FUNCTION__, pszName);

	return pVar;
}

//-----------------------------------------------------------------------------
// Purpose: restarts the fade of the chat line in every chat panel
//-----------------------------------------------------------------------------
static void LocalChatWriter_InsertDefaultFade()
{
	static ConVar* const s_pShownDuration = LocalChatWriter_FindFadeVar("hudchat_new_message_shown_duration");
	static ConVar* const s_pFadeDuration = LocalChatWriter_FindFadeVar("hudchat_new_message_fade_duration");

	if (!s_pShownDuration || !s_pFadeDuration)
		return;

	const float flSustain = s_pShownDuration->GetFloat();
	const float flLength = s_pFadeDuration->GetFloat();

	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
		pHud->ChatHistory()->InsertFade(flSustain, flLength);
}

void LocalChatWriter_InsertChar(const wchar_t wch)
{
	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
		pHud->ChatHistory()->InsertChar(wch);

	if (wch != L'\n')
		LocalChatWriter_InsertDefaultFade();
}

void LocalChatWriter_InsertText(const wchar_t* const pwszText)
{
	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
		pHud->ChatHistory()->InsertString(pwszText);

	LocalChatWriter_InsertDefaultFade();
}

//-----------------------------------------------------------------------------
// Purpose: inserts UTF-8 text, converted in pieces that end on a character
//          boundary
//-----------------------------------------------------------------------------
void LocalChatWriter_InsertText(const char* const pszText, const size_t nLen)
{
	wchar_t wszBuffer[CHAT_INSERT_BUFFER_LENGTH];
	size_t nOffset = 0;

	while (nOffset < nLen)
	{
		const size_t nRemaining = nLen - nOffset;
		size_t nChunk = nRemaining < CHAT_INSERT_BUFFER_LENGTH - 1 ? nRemaining : CHAT_INSERT_BUFFER_LENGTH - 1;

		// Do not split a multi-byte character, unless the piece is nothing
		// else (invalid input, converted to replacement characters).
		if (nOffset + nChunk < nLen)
		{
			size_t nCut = nChunk;

			while (nCut > 0 && (static_cast<unsigned char>(pszText[nOffset + nCut]) & 0xC0) == 0x80)
				--nCut;

			if (nCut > 0)
				nChunk = nCut;
		}

		const int nWide = MultiByteToWideChar(CP_UTF8, 0, pszText + nOffset, static_cast<int>(nChunk),
			wszBuffer, static_cast<int>(CHAT_INSERT_BUFFER_LENGTH - 1));

		wszBuffer[nWide > 0 ? nWide : 0] = L'\0';

		if (nWide > 0)
			LocalChatWriter_InsertText(wszBuffer);

		nOffset += nChunk;
	}
}

void LocalChatWriter_InsertColorChange(const Color color)
{
	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
		pHud->ChatHistory()->InsertColorChange(color);
}

void LocalChatWriter_InsertSwatchColorChange(const EChatSwatch eSwatch)
{
	for (CBaseHudChat* pHud = *g_ppChatHudListHead; pHud; pHud = pHud->Next())
	{
		Color color;

		switch (eSwatch)
		{
		case EChatSwatch::SAME_TEAM_NAME:
			color = pHud->SameTeamColor();
			break;
		case EChatSwatch::ENEMY_TEAM_NAME:
			color = pHud->EnemyTeamColor();
			break;
		default:
			color = pHud->MainTextColor();
			break;
		}

		pHud->ChatHistory()->InsertColorChange(color);
	}
}

//-----------------------------------------------------------------------------
// Purpose: SGR parameter decoder; one per escape sequence
//-----------------------------------------------------------------------------
class CAnsiEscapeParser
{
public:
	void HandleValue(const unsigned long nValue)
	{
		switch (m_eNext)
		{
		case ENext::CONTROL_TYPE:
			m_eNext = HandleControlType(nValue);
			break;
		case ENext::FOREGROUND_TYPE:
			m_eNext = HandleForegroundType(nValue);
			break;
		case ENext::FOREGROUND_256:
			m_eNext = HandleForeground256(nValue);
			break;
		case ENext::FOREGROUND_R:
		case ENext::FOREGROUND_G:
		case ENext::FOREGROUND_B:
			m_eNext = HandleForegroundComponent(nValue);
			break;
		}
	}

private:
	enum class ENext
	{
		CONTROL_TYPE,
		FOREGROUND_TYPE,
		FOREGROUND_256,
		FOREGROUND_R,
		FOREGROUND_G,
		FOREGROUND_B
	};

	ENext HandleControlType(const unsigned long nValue)
	{
		if (nValue == SGR_RESET || nValue == SGR_FOREGROUND_DEFAULT)
			LocalChatWriter_InsertSwatchColorChange(EChatSwatch::MAIN_TEXT);
		else if (nValue >= SGR_FOREGROUND_DARK_FIRST && nValue < SGR_FOREGROUND_DARK_FIRST + PALETTE_SIZE)
			LocalChatWriter_InsertColorChange(s_DarkColors[nValue - SGR_FOREGROUND_DARK_FIRST]);
		else if (nValue >= SGR_FOREGROUND_LIGHT_FIRST && nValue < SGR_FOREGROUND_LIGHT_FIRST + PALETTE_SIZE)
			LocalChatWriter_InsertColorChange(s_LightColors[nValue - SGR_FOREGROUND_LIGHT_FIRST]);
		else if (nValue >= SGR_SWATCH_FIRST && nValue < SGR_SWATCH_FIRST + std::size(s_Swatches))
			LocalChatWriter_InsertSwatchColorChange(s_Swatches[nValue - SGR_SWATCH_FIRST]);
		else if (nValue == SGR_FOREGROUND_EXTENDED)
			return ENext::FOREGROUND_TYPE;

		return ENext::CONTROL_TYPE;
	}

	ENext HandleForegroundType(const unsigned long nValue)
	{
		if (nValue == SGR_EXTENDED_RGB)
		{
			m_ExpandedColor.SetColor(0, 0, 0, COLOR_OPAQUE);
			return ENext::FOREGROUND_R;
		}

		if (nValue == SGR_EXTENDED_256)
			return ENext::FOREGROUND_256;

		return ENext::CONTROL_TYPE;
	}

	ENext HandleForeground256(const unsigned long nValue)
	{
		if (nValue < COLOR256_LIGHT_FIRST)
		{
			LocalChatWriter_InsertColorChange(s_DarkColors[nValue]);
		}
		else if (nValue < COLOR256_CUBE_FIRST)
		{
			LocalChatWriter_InsertColorChange(s_LightColors[nValue - COLOR256_LIGHT_FIRST]);
		}
		else if (nValue < COLOR256_GREY_FIRST)
		{
			const unsigned long nCode = nValue - COLOR256_CUBE_FIRST;
			const unsigned long nBlue = nCode % COLOR256_CUBE_SIDE;
			const unsigned long nGreen = (nCode / COLOR256_CUBE_SIDE) % COLOR256_CUBE_SIDE;
			const unsigned long nRed = nCode / (COLOR256_CUBE_SIDE * COLOR256_CUBE_SIDE);

			LocalChatWriter_InsertColorChange(Color(int(nRed * COLOR256_CUBE_STEP),
				int(nGreen * COLOR256_CUBE_STEP), int(nBlue * COLOR256_CUBE_STEP), COLOR_OPAQUE));
		}
		else if (nValue < COLOR_COMPONENT_LIMIT)
		{
			const int nBrightness = int((nValue - COLOR256_GREY_FIRST) * COLOR256_GREY_STEP + COLOR256_GREY_BASE);
			LocalChatWriter_InsertColorChange(Color(nBrightness, nBrightness, nBrightness, COLOR_OPAQUE));
		}

		return ENext::CONTROL_TYPE;
	}

	ENext HandleForegroundComponent(const unsigned long nValue)
	{
		if (nValue >= COLOR_COMPONENT_LIMIT)
			return ENext::CONTROL_TYPE;

		const int nComponent = static_cast<int>(m_eNext) - static_cast<int>(ENext::FOREGROUND_R);
		m_ExpandedColor[nComponent] = static_cast<unsigned char>(nValue);

		if (m_eNext != ENext::FOREGROUND_B)
			return static_cast<ENext>(static_cast<int>(m_eNext) + 1);

		LocalChatWriter_InsertColorChange(m_ExpandedColor);
		return ENext::CONTROL_TYPE;
	}

	ENext m_eNext = ENext::CONTROL_TYPE;
	Color m_ExpandedColor;
};

//-----------------------------------------------------------------------------
// Purpose: applies the parameters of one escape sequence
// Input  : *pszEscape - text after "ESC["
// Output : text after the sequence, or where a malformed sequence stopped
//          (that text is then written as is)
//-----------------------------------------------------------------------------
static const char* LocalChatWriter_ApplyAnsiEscape(const char* pszEscape)
{
	CAnsiEscapeParser parser;

	for (;;)
	{
		char* pszAfterValue = nullptr;
		const unsigned long nValue = strtoul(pszEscape, &pszAfterValue, 10);

		if (pszAfterValue == pszEscape)
			return pszEscape;

		parser.HandleValue(nValue);

		// 'm' ends the sequence, ':' or ';' separate values.
		if (*pszAfterValue == 'm')
			return pszAfterValue + 1;

		if (*pszAfterValue != ':' && *pszAfterValue != ';')
			return pszAfterValue;

		pszEscape = pszAfterValue + 1;
	}
}

void LocalChatWriter_Write(const char* const pszText)
{
	const char* pszCursor = pszText;

	for (;;)
	{
		const char* const pszEscape = strstr(pszCursor, "\x1B[");

		if (!pszEscape)
		{
			LocalChatWriter_InsertText(pszCursor, strlen(pszCursor));
			return;
		}

		if (pszEscape != pszCursor)
			LocalChatWriter_InsertText(pszCursor, size_t(pszEscape - pszCursor));

		pszCursor = LocalChatWriter_ApplyAnsiEscape(pszEscape + 2);
	}
}

void LocalChatWriter_WriteLine(const char* const pszText)
{
	LocalChatWriter_InsertChar(L'\n');
	LocalChatWriter_InsertSwatchColorChange(EChatSwatch::MAIN_TEXT);
	LocalChatWriter_Write(pszText);
}

ON_DLL_LOAD_CLIENT("client.dll", VLocalChatWriterBindings, [](CModule&)
{
	g_ppChatHudListHead = g_ClientDll.Offset(0xC70420).RCast<CBaseHudChat**>();
	LogVarAdr("g_ppChatHudListHead", g_ppChatHudListHead);
});
