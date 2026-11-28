//=============================================================================//
//
// Purpose: Helpers shared by the client/server parity checks.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/cvar.h"
#include "game/server/util_server.h"
#include "engine/host_transition_trace.h"
#include "engine/common.h"
#include "engine/host_cmd.h"
#include "game/shared/parity_common.h"

// The engine formats a client command into 1024 bytes and runs it as one
// CCommand (511 characters).
constexpr size_t PARITY_MAX_NAMES_PAYLOAD = 400;
constexpr size_t PARITY_COMMAND_SIZE = 512;

static int Parity_HexDigit(const char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static bool Parity_IsPlainNameChar(const unsigned char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		|| c == '_' || c == '.' || c == '-' || c == '/';
}

static bool Parity_DecodeName(const char* const pszBegin, const char* const pszEnd, string& svOut)
{
	svOut.clear();

	for (const char* c = pszBegin; c < pszEnd; ++c)
	{
		if (*c != '%')
		{
			svOut.push_back(*c);
			continue;
		}

		if (pszEnd - c < 3 || Parity_HexDigit(c[1]) < 0 || Parity_HexDigit(c[2]) < 0)
			return false;

		svOut.push_back(static_cast<char>(Parity_HexDigit(c[1]) * 16 + Parity_HexDigit(c[2])));
		c += 2;
	}

	return !svOut.empty();
}

void Parity_AppendEncodedName(string& svOut, const char* const pszName)
{
	static const char s_szHex[] = "0123456789ABCDEF";

	for (const unsigned char* c = reinterpret_cast<const unsigned char*>(pszName); *c; ++c)
	{
		if (Parity_IsPlainNameChar(*c))
		{
			svOut.push_back(static_cast<char>(*c));
			continue;
		}

		svOut.push_back('%');
		svOut.push_back(s_szHex[*c >> 4]);
		svOut.push_back(s_szHex[*c & 15]);
	}
}

vector<string> Parity_DecodeNameList(const char* const pszList, const size_t nMaxNames)
{
	vector<string> names;
	string svName;

	for (const char* c = pszList; c && *c;)
	{
		const char* pszEnd = strchr(c, ' ');

		if (!pszEnd)
			pszEnd = c + strlen(c);

		if (names.size() < nMaxNames && Parity_DecodeName(c, pszEnd, svName))
			names.push_back(svName);

		c = *pszEnd ? pszEnd + 1 : pszEnd;
	}

	return names;
}

void Parity_SendEncodedNames(const int nSlot, const char* const pszCommandPrefix, const vector<const char*>& names)
{
	string svPayload;
	const auto flush = [&]()
	{
		if (svPayload.empty())
			return;

		char szCommand[PARITY_COMMAND_SIZE];
		snprintf(szCommand, sizeof(szCommand), "%s \"%s\"", pszCommandPrefix, svPayload.c_str());
		UTIL_ClientCommand(nSlot, szCommand);
		svPayload.clear();
	};

	string svEncoded;
	for (const char* const pszName : names)
	{
		svEncoded.clear();
		Parity_AppendEncodedName(svEncoded, pszName);

		if (!svPayload.empty() && svPayload.size() + 1 + svEncoded.size() > PARITY_MAX_NAMES_PAYLOAD)
			flush();

		if (!svPayload.empty())
			svPayload.push_back(' ');

		svPayload += svEncoded;
	}

	flush();
}

string Parity_QuotedList(const vector<string>& names, const size_t nBudget)
{
	string svOut;
	size_t nShown = 0;

	for (const string& svName : names)
	{
		const string svItem = (nShown ? ", \"" : "\"") + svName + "\"";

		if (nShown && svOut.size() + svItem.size() > nBudget)
			break;

		svOut += svItem;
		++nShown;
	}

	if (nShown < names.size())
		svOut += " and " + std::to_string(names.size() - nShown) + " more";

	return svOut;
}

bool Parity_ServerConVarEnabled(const char* const pszName)
{
	const ConVar* const pVar = g_pCVar ? g_pCVar->FindVar(pszName) : nullptr;
	return !pVar || pVar->GetInt() != 0;
}

void Parity_DisconnectWithReason(const char* const pszReason)
{
	COM_ExplainDisconnection(true, "%s\n", pszReason);
	Host_Disconnect(true, nullptr);
}

void Parity_Report(const bool bWarning, const char* const pszFormat, ...)
{
	char szLine[1024];
	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szLine, sizeof(szLine), pszFormat, args);
	va_end(args);

	OutputDebugStringA(szLine);

	if (bWarning)
		Warning(eDLL_T::COMMON, "%s", szLine);
	else
		Msg(eDLL_T::COMMON, "%s", szLine);
}

