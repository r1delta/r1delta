//=============================================================================//
//
// Purpose: kick and kickid with name matching and result lines.
//
// The engine's kick needs the exact name and both commands print nothing
// (their output is compiled out). They are replaced: kick takes an exact
// name, else a unique part of a name, else lists the players that match;
// kickid takes a userid or a network id (the platform_user_id); both report
// who was kicked. The engine's rules are kept: the disconnect reason is
// "Kicked by <issuer>", and a listen server's host is not kicked.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "tier1/cmd.h"
#include "engine/host_cmd.h"
#include "engine/host.h"
#include "engine/crash_notify.h"
#include "game/shared/persistentdata.h"
#include "engine/baseserver.h"
#include "engine/baseclientstate.h"
#include "engine/common.h"
#include "game/shared/dlc_ownership.h"
#include "engine/host_transition_trace.h"
#include "security/command_policy.h"
#include "security/guard.h"

static constexpr size_t KICK_NAME_MAX = 128;
static constexpr size_t KICK_REASON_MAX = 256;

// What a kicked player's identity is reported as; copied before the
// disconnect clears the client.
struct KickTarget_t
{
	IClient* m_pClient;
	int      m_nUserID;
	char     m_szName[KICK_NAME_MAX];
	char     m_szNetworkId[64];
};

static KickTarget_t SV_GetKickTarget(IClient* const pClient)
{
	KickTarget_t target;
	target.m_pClient = pClient;
	target.m_nUserID = pClient->GetUserID();
	snprintf(target.m_szName, sizeof(target.m_szName), "%s", pClient->GetClientName());
	snprintf(target.m_szNetworkId, sizeof(target.m_szNetworkId), "%s", pClient->GetNetworkIDString());
	return target;
}

//-----------------------------------------------------------------------------
// Purpose: drops the client unless it is the listen server's host (the
//          engine's rule); 'pszReason' null gives "Kicked by <issuer>"
// Output : true when the client was dropped
//-----------------------------------------------------------------------------
static bool SV_KickClient(const char* const pszCommand, const KickTarget_t& target, const char* const pszReason)
{
	if (!IsDedicated() && target.m_pClient == SV_GetHostClient())
	{
		Msg(eDLL_T::ENGINE, "%s: \"%s\" is the host of this listen server and cannot be kicked.\n", pszCommand, target.m_szName);
		return false;
	}

	char szReason[KICK_REASON_MAX];

	if (pszReason && pszReason[0])
		snprintf(szReason, sizeof(szReason), "%s", pszReason);
	else
		snprintf(szReason, sizeof(szReason), "Kicked by %s", SV_GetCommandIssuerName());

	{
		CCrashNotifyAdminKickScope adminKickScope;
		target.m_pClient->Disconnect(SV_CLIENT_DISCONNECT_REASON_ADMIN, "%s", szReason);
	}

	Msg(eDLL_T::ENGINE, "Kick issued for \"%s\" (userid %d, %s).\n", target.m_szName, target.m_nUserID, target.m_szNetworkId);
	return true;
}

void SV_CopyTrimmed(const char* pszText, char* const pszOut, const size_t nOutSize)
{
	while (*pszText && isspace(static_cast<unsigned char>(*pszText)))
		++pszText;

	snprintf(pszOut, nOutSize, "%s", pszText);

	size_t nLen = strlen(pszOut);
	while (nLen > 0 && isspace(static_cast<unsigned char>(pszOut[nLen - 1])))
		pszOut[--nLen] = '\0';

	if (nLen >= 2 && pszOut[0] == '"' && pszOut[nLen - 1] == '"')
	{
		memmove(pszOut, pszOut + 1, nLen - 2);
		pszOut[nLen - 2] = '\0';
	}
}

//-----------------------------------------------------------------------------
// Purpose: case-insensitive substring test
//-----------------------------------------------------------------------------
static bool SV_ContainsNoCase(const char* const pszText, const char* const pszPart)
{
	const size_t nPartLen = strlen(pszPart);

	for (const char* p = pszText; *p; ++p)
	{
		if (_strnicmp(p, pszPart, nPartLen) == 0)
			return true;
	}

	return nPartLen == 0;
}

IClient* SV_FindClientByNameArgument(const char* const pszCommand, const char* const pszName, const char* const pszIdCommand)
{
	std::vector<IClient*> vecMatches;

	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (!pClient->IsConnected())
			continue;

		const char* const pszClientName = pClient->GetClientName();

		if (strcmp(pszClientName, pszName) == 0)
			return pClient;

		if (SV_ContainsNoCase(pszClientName, pszName))
			vecMatches.push_back(pClient);
	}

	if (vecMatches.empty())
	{
		Msg(eDLL_T::ENGINE, "%s: player \"%s\" was not found.\n", pszCommand, pszName);
		return nullptr;
	}

	if (vecMatches.size() == 1)
		return vecMatches[0];

	Msg(eDLL_T::ENGINE, "%s: %zu players match \"%s\":\n", pszCommand, vecMatches.size(), pszName);

	for (IClient* const pClient : vecMatches)
	{
		Msg(eDLL_T::ENGINE, "  \"%s\" (userid %d, %s)\n",
			pClient->GetClientName(), pClient->GetUserID(), pClient->GetNetworkIDString());
	}

	Msg(eDLL_T::ENGINE, "Use the full name, or %s <userid>.\n", pszIdCommand);
	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: kick <name>
//-----------------------------------------------------------------------------
DECLARE_HOOK(Host_Kick_f, "engine.dll + 0x187A70 : 4C 8B DC 41 56 48 83 EC 70 83 39 01 4C 8D 35 ?? ?? ?? ?? 0F 8E 1D 02 00 00",
	[](auto&, const CCommand& args) -> void
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "Usage: kick <name>\n");
		return;
	}

	// The whole argument string is the name, as for the engine's kick.
	char szName[KICK_NAME_MAX];
	SV_CopyTrimmed(args.ArgS(), szName, sizeof(szName));

	if (!szName[0])
	{
		Msg(eDLL_T::ENGINE, "Usage: kick <name>\n");
		return;
	}

	IClient* const pClient = SV_FindClientByNameArgument("kick", szName, "kickid");

	if (pClient)
		SV_KickClient("kick", SV_GetKickTarget(pClient), nullptr);
});

//-----------------------------------------------------------------------------
// Purpose: the connected client a kickid argument names: a userid, else a
//          human client's network id
//-----------------------------------------------------------------------------
static IClient* SV_FindKickIdTarget(const char* const pszId)
{
	char* pszEnd = nullptr;
	const long nUserID = strtol(pszId, &pszEnd, 10);
	const bool bUserID = pszEnd != pszId && !*pszEnd && nUserID >= 0 && nUserID <= INT_MAX;

	for (int i = 0; bUserID && i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (pClient->IsConnected() && pClient->GetUserID() == static_cast<int>(nUserID))
			return pClient;
	}

	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (pClient->IsConnected() && !pClient->IsFakeClient()
			&& _stricmp(pClient->GetNetworkIDString(), pszId) == 0)
		{
			return pClient;
		}
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: kickid <userid | uniqueid> [reason]
//-----------------------------------------------------------------------------
DECLARE_HOOK(kickid, "engine.dll + 0x1875F0 : 48 89 5C 24 10 48 89 6C 24 18 57 41 54 41 55 41 56 41 57 48 81 EC B0 00 00 00",
	[](auto&, const CCommand& args) -> void
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "Usage: kickid <userid | uniqueid> [reason]\n");
		return;
	}

	const char* const pszId = args.Arg(1);

	// The reason is the rest of the argument string after the id.
	const char* pszRest = args.ArgS();
	while (*pszRest && isspace(static_cast<unsigned char>(*pszRest)))
		++pszRest;

	if (*pszRest == '"')
	{
		const char* const pszClose = strchr(pszRest + 1, '"');
		pszRest = pszClose ? pszClose + 1 : pszRest + strlen(pszRest);
	}
	else
	{
		pszRest += std::min(strlen(pszId), strlen(pszRest));
	}

	char szReason[KICK_REASON_MAX];
	SV_CopyTrimmed(pszRest, szReason, sizeof(szReason));

	IClient* const pClient = SV_FindKickIdTarget(pszId);

	if (!pClient)
	{
		Msg(eDLL_T::ENGINE, "kickid: player \"%s\" was not found.\n", pszId);
		return;
	}

	SV_KickClient("kickid", SV_GetKickTarget(pClient), szReason);
});


// Largest text of one printer call.
constexpr size_t STATUS_TEXT_MAX = 2048;

// The line after which the map line goes.
constexpr char STATUS_ADDRESS_LINE_PREFIX[] = "udp/ip";


// 'status' runs on the main thread (console and RCON are drained there).
static std::string s_svStatusLine;

//-----------------------------------------------------------------------------
// Purpose: logs one complete line of 'status'
//-----------------------------------------------------------------------------
static void SV_Status_EmitLine(const std::string& svLine)
{
	Msg(eDLL_T::NONE, "%s\n", svLine.c_str());

	if (IsDedicated() && g_pServer->GetState() >= ss_active
		&& svLine.compare(0, sizeof(STATUS_ADDRESS_LINE_PREFIX) - 1, STATUS_ADDRESS_LINE_PREFIX) == 0)
	{
		Msg(eDLL_T::NONE, "map     : %s\n", g_pServer->m_szMapname);
	}
}

//-----------------------------------------------------------------------------
// Purpose: the console printer of 'status'
// Input  : *pszFormat - printf format
//-----------------------------------------------------------------------------
// Native variadic ABI: MSVC cannot convert a variadic lambda to a function pointer.
static void Host_Client_PrintfStub(const char* pszFormat, ...)
{
	char szText[STATUS_TEXT_MAX];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szText, sizeof(szText), pszFormat, args);
	va_end(args);

	s_svStatusLine += szText;

	size_t nNewline;

	while ((nNewline = s_svStatusLine.find('\n')) != std::string::npos)
	{
		SV_Status_EmitLine(s_svStatusLine.substr(0, nNewline));
		s_svStatusLine.erase(0, nNewline + 1);
	}
}


DECLARE_HOOK(VSV_Status_v_Host_Client_PrintfStub, "engine.dll + 0x185900 : 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 C3", &v_Host_Client_PrintfStub, Host_Client_PrintfStub);

DECLARE_HOOK(Host_Quit_f, "engine.dll + 0x1854E0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 63 35 ?? ?? ?? ?? 33 DB",
	[](auto& hook, const CCommand& args) -> void
{
	PData_Flush(false);
	hook.Original(args);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(disconnect, "engine.dll + 0x187100 : 48 83 EC 28 C7 05 ?? ?? ?? ?? FF FF FF FF 8B 01 83 F8 01 7E 11 48 8B 91",
	[](auto& hook, const CCommand& args) -> void
{
	PData_Flush(false);
	hook.Original(args);
}, [] { return !IsDedicated(); });

static void(*v_Host_Disconnect)(bool bShowMainMenu, const char* pszReason);

void Host_Disconnect(const bool bShowMainMenu, const char* const pszReason)
{
	// CNetChan::Shutdown sends net_disconnect only when given a reason; the
	// engine's disconnect command, changelevel and shutdown callers pass null.
	// A null reason therefore left the server to time the client out.
	const char* const pszActualReason = (pszReason && *pszReason) ? pszReason : "Disconnect by user.";
	HostTransition_LogDisconnect(bShowMainMenu, pszActualReason);
	if (!IsDedicated() && g_pClientState && g_pClientState->GetSignonState() >= SIGNONSTATE::SIGNONSTATE_CHALLENGE)
		CL_AccountHold_NoteVoluntaryDisconnect();
	v_Host_Disconnect(bShowMainMenu, pszActualReason);
}

DECLARE_HOOK(Host_Disconnect,
	"engine.dll + 0x186DC0 : 40 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 50 48 C7 44 24 20 FE FF FF",
	&v_Host_Disconnect, &Host_Disconnect);

DECLARE_HOOK(Host_Changelevel2_f,
	"engine.dll + 0x186C70 : 40 53 48 83 EC 20 8B 01 48 8B D9 83 F8 02 0F 8C E1 00 00 00",
	[](auto& hook, const CCommand& args) -> void
{
	if (args.ArgC() >= 2 && args.Arg(1)[0] && g_pServer->GetState() >= ss_active)
		Dlc_OnServerMapStart(args.Arg(1));
	hook.Original(args);
});

DECLARE_HOOK(Host_Changelevel_f,
	"engine.dll + 0x186B60 : 40 53 48 83 EC 20 8B 01 48 8B D9 83 F8 02",
	[](auto& hook, const CCommand& args) -> void
{
	HostTransition_LogChangelevel(args);
	if (args.ArgC() >= 2 && args.Arg(1)[0] && g_pServer->GetState() >= ss_active)
		Dlc_OnServerMapStart(args.Arg(1));
	hook.Original(args);
});

// Restrict net_writeStatsFile custom filenames to plain .txt basenames so an
// attacker or script cannot overwrite cfg/autoexec.cfg or arbitrary files.
DECLARE_HOOK(Net_WriteStatsFile_f,
	"engine.dll + 0x17F340 : 83 39 02 74 0C 48 8D 0D EC 66 3E 00 E9 3F E3 05 00 48 8B 89 18 04 00 00",
	[](auto& hook, const CCommand& args) -> void
{
	if (args.ArgC() == 2 && !Sec_GuardDisabled("file_write_path")
		&& !SecFile_IsSafeExtensionFileName(args.Arg(1), ".txt"))
	{
		Sec_Refused("file_write_path", "net_writeStatsFile '%.64s' refused (plain .txt filename required)", args.Arg(1));
		return;
	}
	hook.Original(args);
});
