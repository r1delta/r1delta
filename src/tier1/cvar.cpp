//=============================================================================//
//
// Purpose: Console variable system access and the console commands that
//          describe and search commands and variables.
//
//=============================================================================//
#include <algorithm>

#include "tier1/convar.h"
#include "tier1/cvar.h"

ICvar* g_pCVar = nullptr;

//-----------------------------------------------------------------------------
// Purpose: case insensitive substring test
//-----------------------------------------------------------------------------
static bool ConVar_ContainsNoCase(const char* const pszText, const char* const pszSearch)
{
	const size_t nSearchLen = strlen(pszSearch);

	for (const char* pszCur = pszText; *pszCur; ++pszCur)
	{
		if (!_strnicmp(pszCur, pszSearch, nSearchLen))
		{
			return true;
		}
	}

	return nSearchLen == 0;
}

/*
=====================
ConVar_Find_f

  Lists every command and
  variable whose name or
  help text contains the
  string, sorted by name.
=====================
*/
static void ConVar_Find_f(const CCommand& args)
{
	if (args.ArgC() != 2)
	{
		Msg(eDLL_T::COMMON, "Usage:  find <string>\n");
		return;
	}

	// Get substring to find
	const char* const pszSearch = args[1];
	vector<const ConCommandBase*> vMatches;

	// Loop through vars and print out findings
	ICvar::Iterator iter(g_pCVar);
	for (iter.SetFirst(); iter.IsValid(); iter.Next())
	{
		const ConCommandBase* const pVar = iter.Get();

		if (pVar->IsFlagSet(FCVAR_DEVELOPMENTONLY) || pVar->IsFlagSet(FCVAR_HIDDEN))
			continue;

		if (!ConVar_ContainsNoCase(pVar->GetName(), pszSearch) &&
			!ConVar_ContainsNoCase(pVar->GetHelpText(), pszSearch))
			continue;

		vMatches.push_back(pVar);
	}

	std::sort(vMatches.begin(), vMatches.end(), [](const ConCommandBase* const pLhs, const ConCommandBase* const pRhs)
		{
			return _stricmp(pLhs->GetName(), pRhs->GetName()) < 0;
		});

	for (const ConCommandBase* const pVar : vMatches)
	{
		ConVar_PrintDescription(pVar);
	}
}

/*
=====================
ConVar_Help_f

  Prints the description
  of one command or
  variable.
=====================
*/
static void ConVar_Help_f(const CCommand& args)
{
	if (args.ArgC() != 2)
	{
		Msg(eDLL_T::COMMON, "Usage:  help <cvarname>\n");
		return;
	}

	// Get name of var to find
	const char* const pszSearch = args[1];

	// Search for it
	const ConCommandBase* const pVar = g_pCVar->FindCommandBase(pszSearch);
	if (!pVar)
	{
		Msg(eDLL_T::COMMON, "help:  no cvar or command named %s\n", pszSearch);
		return;
	}

	ConVar_PrintDescription(pVar);
}

// Registered before any game module registers its commands, so these take the
// place of the client's 'find' and the engine's 'help': the cvar system keeps
// the first command of a name. The client's 'find' only lists matches through
// ICvar::PrintMatching and the engine's 'help' is development only; both end
// in a description printer whose output is compiled out.
static ConCommand find("find", ConVar_Find_f, "Find concommands with the specified string in their name/help text.", FCVAR_NONE);
static ConCommand help("help", ConVar_Help_f, "Find help about a convar/concommand.", FCVAR_NONE);

