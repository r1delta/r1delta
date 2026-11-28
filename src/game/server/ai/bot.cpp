//=============================================================================//
//
// Purpose: Dummy bots: 'bot_dummy -team <n> [-name <name>]' adds a fake client
//          on team n, named <name> or Bot01, Bot02, ...; 'spawnDummyPilot
//          [name]' and 'spawnDummyTitan [name]' pass their name to the
//          bot_dummy their script issues.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include <cerrno>
#include <climits>
#include "tier1/convar.h"
#include "vpc/interfaces.h"
#include "game/server/ai/bot.h"
#include "game/server/gameinterface.h"


static ConVar bot_kick_on_death("bot_kick_on_death", "1", FCVAR_GAMEDLL | FCVAR_CHEAT, "Enable/disable bots getting kicked on death.");

// Number of the next dummy bot's name.
static int s_nBotCounter = 1;

// While set, a player that changes team joins s_nBotTeam instead.
static bool s_bCreatingBot = false;
static int s_nBotTeam = 0;

// Longest bot name: the engine's player name buffer holds 32 bytes with the
// terminator.
constexpr size_t BOT_NAME_MAX_LENGTH = 31;

// Name for the next 'bot_dummy' without -name: set by spawnDummyPilot and
// spawnDummyTitan, whose script issues that bot_dummy from the command buffer
// later. Empty when none is waiting.
static char s_szPendingBotName[BOT_NAME_MAX_LENGTH + 1] = "";

//-----------------------------------------------------------------------------
// Purpose: true when the name fits the name buffer and has only printable
//          characters that survive a console command line; a message otherwise
//-----------------------------------------------------------------------------
static bool Bot_IsValidName(const char* const pszName)
{
	const size_t nLength = strlen(pszName);
	if (nLength == 0 || nLength > BOT_NAME_MAX_LENGTH)
	{
		Warning(eDLL_T::SERVER, "Bot name must be 1 to %zu characters: %s\n", BOT_NAME_MAX_LENGTH, pszName);
		return false;
	}

	for (size_t i = 0; i < nLength; ++i)
	{
		const unsigned char c = static_cast<unsigned char>(pszName[i]);
		if (c < 0x21 || c > 0x7E || c == '"' || c == ';')
		{
			Warning(eDLL_T::SERVER, "Bot name may only use printable characters without spaces, '\"' or ';': %s\n", pszName);
			return false;
		}
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: puts the dummy bot being created on the requested team
//-----------------------------------------------------------------------------
int Bot_GetRequestedTeam(int iTeamNum)
{
	if (s_bCreatingBot)
		iTeamNum = s_nBotTeam;

	return iTeamNum;
}

//-----------------------------------------------------------------------------
// Purpose: parses a team index like std::stoi; false with a message on
//          invalid input
//-----------------------------------------------------------------------------
static bool Bot_ParseTeam(const char* const pszTeam, int& nTeam)
{
	char* pszEnd = nullptr;
	errno = 0;
	const long nValue = strtol(pszTeam, &pszEnd, 10);

	if (pszEnd == pszTeam)
	{
		Warning(eDLL_T::SERVER, "Invalid team index: %s\n", pszTeam);
		return false;
	}

	if (errno == ERANGE || nValue < INT_MIN || nValue > INT_MAX)
	{
		Warning(eDLL_T::SERVER, "Team index out of range: %s\n", pszTeam);
		return false;
	}

	nTeam = static_cast<int>(nValue);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: bot_dummy -team <team index> [-name <name>]
//-----------------------------------------------------------------------------
static void Bot_Dummy_f(const CCommand& args)
{
	const bool bNamed = args.ArgC() == 5 && strcmp(args.Arg(3), "-name") == 0;
	if ((args.ArgC() != 3 && !bNamed) || strcmp(args.Arg(1), "-team") != 0)
	{
		Warning(eDLL_T::SERVER, "Usage: bot_dummy -team <team index> [-name <name>]\n");
		return;
	}

	int nTeam = 0;

	if (!Bot_ParseTeam(args.Arg(2), nTeam))
		return;

	// An explicit -name wins; otherwise a name waiting from spawnDummyPilot /
	// spawnDummyTitan is used once; otherwise BotNN.
	char szBotName[BOT_NAME_MAX_LENGTH + 1];
	if (bNamed)
	{
		if (!Bot_IsValidName(args.Arg(4)))
			return;
		strcpy_s(szBotName, args.Arg(4));
	}
	else if (s_szPendingBotName[0])
	{
		strcpy_s(szBotName, s_szPendingBotName);
		s_szPendingBotName[0] = '\0';
	}
	else
	{
		snprintf(szBotName, sizeof(szBotName), "Bot%02d", s_nBotCounter++);
	}

	if (!g_ServerDll.IsLoaded())
	{
		Warning(eDLL_T::SERVER, "Failed to get handle for %s\n", g_ServerDll.GetModuleName().c_str());
		return;
	}

	const CreateInterfaceFn pfnCreateInterface = Sys_GetFactory(g_ServerDll);

	if (!pfnCreateInterface)
	{
		Warning(eDLL_T::SERVER, "Failed to get CreateInterface function from %s\n", g_ServerDll.GetModuleName().c_str());
		return;
	}

	IBotManager* const pBotManager = static_cast<IBotManager*>(pfnCreateInterface(BOTMANAGER_INTERFACE_VERSION, nullptr));

	if (!pBotManager)
	{
		Warning(eDLL_T::SERVER, "Failed to retrieve %s interface\n", BOTMANAGER_INTERFACE_VERSION);
		return;
	}

	s_nBotTeam = nTeam;
	s_bCreatingBot = true;
	edict_t* const pBot = pBotManager->CreateBot(szBotName);
	s_bCreatingBot = false;

	if (!pBot)
	{
		Warning(eDLL_T::SERVER, "Failed to create dummy bot with name: %s\n", szBotName);
		return;
	}

	CServerGameClients::ClientFullyConnect(nullptr, pBot);

	Msg(eDLL_T::SERVER, "Dummy bot '%s' has been successfully created and assigned to team %d.\n", szBotName, nTeam);
}

static ConCommand bot_dummy("bot_dummy", Bot_Dummy_f, "Adds a bot. Usage: bot_dummy -team <team index> [-name <name>]", FCVAR_GAMEDLL | FCVAR_CHEAT);

//-----------------------------------------------------------------------------
// Purpose: 'spawnDummyPilot [name]' / 'spawnDummyTitan [name]': keeps the name
//          for the bot_dummy the script callback issues, then runs the stock
//          command (the script picks the team and pilot or titan). False when
//          the name is invalid, so nothing spawns.
//-----------------------------------------------------------------------------
static bool Bot_SetPendingName(const CCommand& args)
{
	s_szPendingBotName[0] = '\0';
	if (args.ArgC() < 2)
		return true;

	if (!Bot_IsValidName(args.Arg(1)))
		return false;

	strcpy_s(s_szPendingBotName, args.Arg(1));
	return true;
}

DECLARE_HOOK(SpawnDummyPilot,
	"server_local.dll + 0x281150 : 40 53 48 83 EC 50 48 8B 0D AB 01 9B 00 48 8D 15 BC 7A 60 00 45 33 C0 48",
	[](auto& hook, const CCommand& args) -> void
{
	if (Bot_SetPendingName(args))
		hook.Original(args);
});

DECLARE_HOOK(SpawnDummyTitan,
	"server_local.dll + 0x2811D0 : 40 53 48 83 EC 50 48 8B 0D 2B 01 9B 00 48 8D 15 3C 7A 60 00 45 33 C0 48",
	[](auto& hook, const CCommand& args) -> void
{
	if (Bot_SetPendingName(args))
		hook.Original(args);
});
