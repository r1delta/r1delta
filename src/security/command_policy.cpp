//=============================================================================//
//
// Purpose: SDK command-text, convar and remote-console admission policy; engine-free.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/command_policy.h"
#include <algorithm>

// Break characters of the command tokenizer (built from "{}()':" by
// CBaseClientState::InternalProcessStringCmd and ExecuteStringCommand).
static constexpr char SECCMD_BREAK_SET[] = "{}()':";

static bool SecCmd_IsBreak(const char c)
{
	return c != '\0' && strchr(SECCMD_BREAK_SET, c) != nullptr;
}

// CUtlBuffer::EatWhiteSpace: 9..13 and 32.
static bool SecCmd_IsWhiteSpace(const unsigned char c)
{
	return (c >= '\t' && c <= '\r') || c == ' ';
}

//-----------------------------------------------------------------------------
// Purpose: splits text into commands like CCommandBuffer::AddText
//-----------------------------------------------------------------------------
void SecCmd_Split(const char* const pszText, std::vector<SecCmdSpan_t>& commands)
{
	commands.clear();
	const size_t nTotal = strlen(pszText);
	size_t nStart = 0;

	while (nStart < nTotal)
	{
		const char* const p = pszText + nStart;
		const size_t nRemaining = nTotal - nStart;
		bool bQuoted = false;
		bool bComment = false;
		size_t nLength = 0;
		size_t i = 0;

		for (; i < nRemaining; i++)
		{
			const char c = p[i];

			if (!bComment)
			{
				if (c == '"')
				{
					bQuoted = !bQuoted;
					nLength++;
					continue;
				}

				if (!bQuoted)
				{
					if (c == '/')
					{
						if (i + 1 < nRemaining && p[i + 1] == '/')
						{
							bComment = true;
							i++;
						}
						else
						{
							nLength++;
						}
						continue;
					}

					if (c == ';')
						break;
				}
			}

			if (c == '\n')
				break;

			if (!bComment)
				nLength++;
		}

		std::string svToken;
		if (nLength > 0 && SecCmd_FirstToken(p, nLength, svToken))
			commands.push_back({ nStart, nLength });

		nStart += i + 1;
	}
}

//-----------------------------------------------------------------------------
// Purpose: first token of a command like CUtlBuffer::ParseToken in text mode
//-----------------------------------------------------------------------------
bool SecCmd_FirstToken(const char* const pszCommand, const size_t nLength, std::string& svToken)
{
	svToken.clear();
	size_t i = 0;

	const auto getChar = [&]() -> char
	{
		return i < nLength ? pszCommand[i++] : (i++, '\0');
	};

	for (;;)
	{
		while (i < nLength && SecCmd_IsWhiteSpace(static_cast<unsigned char>(pszCommand[i])))
			i++;

		if (i + 1 < nLength && pszCommand[i] == '/' && pszCommand[i + 1] == '/')
		{
			i += 2;
			char c;
			do
			{
				if (i >= nLength)
					return false;
				c = getChar();
			} while (c != '\n');
			continue;
		}
		break;
	}

	char c = getChar();
	if (c == '\0')
		return false;

	if (c == '"')
	{
		while (i < nLength)
		{
			c = getChar();
			if (c == '\\')
				c = getChar();
			else if (c == '"')
				break;

			if (c == '\0')
				break;

			svToken.push_back(c);
		}
		return !svToken.empty();
	}

	svToken.push_back(c);
	if (SecCmd_IsBreak(c))
		return true;

	while (i < nLength)
	{
		c = pszCommand[i];
		if (SecCmd_IsBreak(c) || c == '"' || static_cast<unsigned char>(c) <= ' ')
			break;
		svToken.push_back(c);
		i++;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: true when every command of the text names an allowed command
//-----------------------------------------------------------------------------
bool SecCmd_AllCommandsAllowed(const char* const pszText, const char* const* const ppszAllowed, const size_t nAllowed)
{
	std::vector<SecCmdSpan_t> commands;
	SecCmd_Split(pszText, commands);

	for (const SecCmdSpan_t& command : commands)
	{
		std::string svToken;
		SecCmd_FirstToken(pszText + command.m_nOffset, command.m_nLength, svToken);

		bool bAllowed = false;
		for (size_t i = 0; i < nAllowed && !bAllowed; i++)
			bAllowed = _stricmp(svToken.c_str(), ppszAllowed[i]) == 0;

		if (!bAllowed)
			return false;
	}

	return true;
}

// Wire entries the SDK's client writes that are not convars.
static const char* const s_SdkWirePrefixes[] =
{
	"_r1dp",
	"_r1snd",
};

bool SecConnect_KeepConVar(const char* const pszName, const bool bKnown, const bool bUserInfo)
{
	if (_stricmp(pszName, "networkid_force") == 0)
		return false;

	for (const char* const pszPrefix : s_SdkWirePrefixes)
	{
		if (strncmp(pszName, pszPrefix, strlen(pszPrefix)) == 0)
			return true;
	}

	return !bKnown || bUserInfo;
}

bool SecConVar_IsSafeValue(const char* const pszValue)
{
	return pszValue && strpbrk(pszValue, "\";\r\n") == nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: offset past the NUL terminated string at 'nOffset', -1 if the data
//          ends first
//-----------------------------------------------------------------------------
static int SecRCon_SkipString(const char* const pData, const int nDataLen, const int nOffset)
{
	if (nOffset >= nDataLen)
		return -1;

	const void* const pEnd = memchr(pData + nOffset, '\0', size_t(nDataLen - nOffset));
	return pEnd ? int(static_cast<const char*>(pEnd) - pData) + 1 : -1;
}

void SecRCon_SplitRequests(const char* const pData, const int nDataLen, std::vector<RConRequest_t>& requests)
{
	requests.clear();
	int nOffset = 0;

	// Same loop bound as the engine's parser.
	while (nOffset < nDataLen - RCON_REQUEST_HEADER_SIZE)
	{
		RConRequest_t request;
		memcpy(&request.m_nId, pData + nOffset, sizeof(request.m_nId));
		memcpy(&request.m_nType, pData + nOffset + sizeof(request.m_nId), sizeof(request.m_nType));

		const int nBody = nOffset + RCON_REQUEST_HEADER_SIZE;
		int nNext;

		switch (request.m_nType)
		{
		case RCON_REQUEST_VALUE:
		case RCON_SET_VALUE:
		case RCON_EXEC_COMMAND:
		case RCON_AUTH:
		{
			const int nSecond = SecRCon_SkipString(pData, nDataLen, nBody);
			nNext = nSecond < 0 ? -1 : SecRCon_SkipString(pData, nDataLen, nSecond);
			break;
		}
		case RCON_TAKE_SCREENSHOT:
		case RCON_SEND_CONSOLE_LOG:
		case RCON_SEND_REMOTEBUG:
			nNext = nBody;
			break;
		default:
			nNext = -1;
			break;
		}

		if (nNext < 0)
			break;

		request.m_nOffset = nOffset;
		request.m_nEnd = nNext;
		requests.push_back(request);
		nOffset = nNext;
	}
}

ERConAction SecRCon_Classify(const int nType, const bool bAuthenticated, const bool bAuthSeen,
	const bool bEnforceUnauthTypes, const bool bEnforceAuthPerPacket)
{
	switch (nType)
	{
	case RCON_AUTH:
		return (bAuthSeen && bEnforceAuthPerPacket) ? ERConAction::DROP_REST : ERConAction::AUTHENTICATE;
	case RCON_TAKE_SCREENSHOT:
	case RCON_SEND_CONSOLE_LOG:
	case RCON_SEND_REMOTEBUG:
		return (!bAuthenticated && bEnforceUnauthTypes) ? ERConAction::DROP : ERConAction::FORWARD;
	default:
		return ERConAction::FORWARD;
	}
}

bool SecRCon_PasswordMatches(const char* const pszGiven, const char* const pszExpected)
{
	const size_t nGiven = strlen(pszGiven);
	const size_t nExpected = strlen(pszExpected);
	const size_t nLongest = std::max(nGiven, nExpected);

	unsigned int nDiff = static_cast<unsigned int>(nGiven ^ nExpected);

	for (size_t i = 0; i < nLongest; i++)
	{
		const unsigned char cGiven = i < nGiven ? static_cast<unsigned char>(pszGiven[i]) : 0;
		const unsigned char cExpected = i < nExpected ? static_cast<unsigned char>(pszExpected[i]) : 0;
		nDiff |= static_cast<unsigned int>(cGiven ^ cExpected);
	}

	return nDiff == 0;
}

static const char* const s_AllowedClientCommands[] =
{
	"status",
	"ping",
	"pause",
	"setpause",
	"unpause",
	"resetidletimer",
};

bool SecStringCmd_IsCommandAllowed(const char* const pszName)
{
	for (const char* const pszAllowed : s_AllowedClientCommands)
	{
		if (_stricmp(pszName, pszAllowed) == 0)
			return true;
	}

	return false;
}

bool SecTokenBucket_Take(SecTokenBucket_t& bucket, const double flNow, const double flRate, const double flBurst)
{
	if (!bucket.m_bStarted)
	{
		bucket.m_bStarted = true;
		bucket.m_flTokens = flBurst;
		bucket.m_flLastTime = flNow;
	}

	const double flElapsed = flNow > bucket.m_flLastTime ? flNow - bucket.m_flLastTime : 0.0;
	bucket.m_flTokens = std::min(flBurst, bucket.m_flTokens + flElapsed * flRate);
	bucket.m_flLastTime = flNow;

	if (bucket.m_flTokens < 1.0)
		return false;

	bucket.m_flTokens -= 1.0;
	return true;
}

// Commands a server may make a client run. Never accept retry: a hostile server
// could trap a client in an endless disconnect/reconnect loop.
static const char* const s_AllowedServerCommands[] =
{
	"__",
	"r1d_sndscript",
	"r1d_scriptsync",
	"r1d_insignia",
	"+remote_view",
	"-remote_view",
};

// Stock commands among them; the SDK's own are registered with the flag.
static const char* const s_StockServerCommands[] =
{
	"+remote_view",
	"-remote_view",
};

bool SecServerCmd_IsTextAllowed(const char* const pszText)
{
	return SecCmd_AllCommandsAllowed(pszText, s_AllowedServerCommands, std::size(s_AllowedServerCommands));
}

bool SecServerCmd_NeedsServerCanExecute(const char* const pszName)
{
	for (const char* const pszStock : s_StockServerCommands)
	{
		if (_stricmp(pszName, pszStock) == 0)
			return true;
	}

	return false;
}

static bool SecAscii_IsAlnum(const unsigned char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool SecConnect_IsSafeTarget(const char* const pszTarget)
{
	if (!pszTarget || !pszTarget[0])
		return false;

	size_t nLen = 0;
	for (const char* p = pszTarget; *p; ++p, ++nLen)
	{
		if (nLen >= 256)
			return false;

		const unsigned char c = static_cast<unsigned char>(*p);
		const bool bOk = SecAscii_IsAlnum(c) || c == '.' || c == ':' || c == '-' || c == '_' || c == '[' || c == ']';
		if (!bOk)
			return false;
	}

	return nLen > 0;
}

bool SecFile_IsSafePlainBaseName(const char* const pszName)
{
	if (!pszName || !pszName[0])
		return false;

	if (pszName[0] == '.')
		return false;

	size_t nLen = 0;
	for (const char* p = pszName; *p; ++p, ++nLen)
	{
		if (nLen >= 64)
			return false;

		const unsigned char c = static_cast<unsigned char>(*p);
		if (!(SecAscii_IsAlnum(c) || c == '_' || c == '-' || c == '.'))
			return false;

		if (c == '.' && p[1] == '.')
			return false;
	}

	if (nLen == 0 || pszName[nLen - 1] == '.')
		return false;

	return true;
}

bool SecFile_IsSafeExtensionFileName(const char* const pszName, const char* const pszRequiredExt)
{
	if (!SecFile_IsSafePlainBaseName(pszName) || !pszRequiredExt || !pszRequiredExt[0])
		return false;

	const size_t nNameLen = strlen(pszName);
	const size_t nExtLen = strlen(pszRequiredExt);
	if (nNameLen <= nExtLen)
		return false;

	return _stricmp(pszName + nNameLen - nExtLen, pszRequiredExt) == 0;
}

bool SecFile_IsSafeLangName(const char* const pszName)
{
	if (!pszName)
		return false;

	size_t nLen = 0;
	for (const char* p = pszName; *p; ++p, ++nLen)
	{
		if (nLen >= 32)
			return false;

		const unsigned char c = static_cast<unsigned char>(*p);
		if (!(SecAscii_IsAlnum(c) || c == '_' || c == '-'))
			return false;
	}

	return true;
}

bool SecExec_IsAllowedPathId(const char* const pszPathId)
{
	if (!pszPathId || !pszPathId[0])
		return false;

	// 'T' in TFO Cmd_Exec_f formats "T:/cfg/%s" and skips all path sanitization.
	if (_stricmp(pszPathId, "T") == 0)
		return false;

	size_t nLen = 0;
	for (const char* p = pszPathId; *p; ++p, ++nLen)
	{
		if (nLen >= 32)
			return false;

		const unsigned char c = static_cast<unsigned char>(*p);
		if (!(SecAscii_IsAlnum(c) || c == '_' || c == '*'))
			return false;
	}

	return true;
}

bool SecExec_IsSafeConfigName(const char* const pszFileName)
{
	if (!pszFileName || !pszFileName[0])
		return false;

	if (pszFileName[0] == '/' || pszFileName[0] == '\\')
		return false;

	size_t nLen = 0;
	for (const char* p = pszFileName; *p; ++p, ++nLen)
	{
		if (nLen >= 256)
			return false;

		const unsigned char c = static_cast<unsigned char>(*p);
		if (c < 0x20 || c == ':' || c == '\\')
			return false;

		if (c == '.' && p[1] == '.')
			return false;
	}

	return true;
}

bool SecJson_CheckNestingDepth(const char* const pszText, const size_t nLength, const int nMaxDepth)
{
	if (!pszText || nMaxDepth < 0)
		return false;

	bool bInString = false;
	bool bEscape = false;
	int nDepth = 0;

	for (size_t i = 0; i < nLength; ++i)
	{
		const char c = pszText[i];
		if (bInString)
		{
			if (bEscape)
			{
				bEscape = false;
			}
			else if (c == '\\')
			{
				bEscape = true;
			}
			else if (c == '"')
			{
				bInString = false;
			}
			continue;
		}

		if (c == '"')
		{
			bInString = true;
		}
		else if (c == '{' || c == '[')
		{
			if (++nDepth > nMaxDepth)
				return false;
		}
		else if (c == '}' || c == ']')
		{
			if (nDepth > 0)
				--nDepth;
		}
	}

	return true;
}
