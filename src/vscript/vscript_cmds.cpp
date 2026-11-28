//=============================================================================//
//
// Purpose: Console commands that run script code
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "vscript/vscript.h"

//---------------------------------------------------------------------------------
// Purpose: gets the code of a script command: everything after the command
//          name as typed, so quotes and separators inside the code survive
//          the tokenizer
//---------------------------------------------------------------------------------
static string Script_GetCommandCode(const CCommand& args)
{
	const char* const pszCommand = args.GetCommandString();
	const char* const pszName = args.Arg(0);
	const size_t nNameLen = strlen(pszName);

	if (pszCommand && _strnicmp(pszCommand, pszName, nNameLen) == 0)
	{
		const char* pszCode = pszCommand + nNameLen;

		while (*pszCode && isspace(static_cast<unsigned char>(*pszCode)))
			++pszCode;

		return pszCode;
	}

	return args.ArgS();
}

static void Script_RunCommand(const CCommand& args, const SQCONTEXT context)
{
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "Usage: %s <squirrel code>\n", args.Arg(0));
		return;
	}

	const string svCode = Script_GetCommandCode(args);
	Script_Execute(svCode.c_str(), context);
}

static void Script_ServerCommand(const CCommand& args)
{
	Script_RunCommand(args, SQCONTEXT::SERVER);
}

static void Script_ClientCommand(const CCommand& args)
{
	Script_RunCommand(args, SQCONTEXT::CLIENT);
}

static void Script_UICommand(const CCommand& args)
{
	Script_RunCommand(args, SQCONTEXT::UI);
}

// Intentionally omits FCVAR_GAMEDLL so remote clients can never dispatch 'script' even with sv_cheats 1.
static ConCommand script("script", Script_ServerCommand, "Execute Squirrel code in server context", FCVAR_CHEAT);
static ConCommand script_client("script_client", Script_ClientCommand, "Execute Squirrel code in client context", FCVAR_NONE);
static ConCommand script_ui("script_ui", Script_UICommand, "Execute Squirrel code in UI context", FCVAR_NONE);
