//=============================================================================//
//
// Purpose: Access to the game's command line object and the SDK's additions
//          to the command line the launcher creates.
//
//=============================================================================//
#include "tier0/icommandline.h"

// The game's CCommandLine::CreateCmdLine copies at most this many characters
// and drops the rest without a message.
constexpr size_t COMMANDLINE_MAX_LENGTH = 4095;

// Number of entries in the game's CCommandLine vtable.
constexpr size_t COMMANDLINE_VTABLE_SIZE = 16;
constexpr size_t COMMANDLINE_VTABLE_CREATECMDLINE = 1;

typedef void (*CCommandLine_CreateCmdLine_t)(ICommandLine* thisptr, const char* pszCommandLine);

static ICommandLine* s_pCommandLine = nullptr;
static CCommandLine_CreateCmdLine_t CCommandLine__CreateCmdLine = nullptr;
static void* s_CommandLineVTable[COMMANDLINE_VTABLE_SIZE];

static string s_svModDir;
static string s_svSdkParms;

//-----------------------------------------------------------------------------
// Purpose: gets the game's command line object
//-----------------------------------------------------------------------------
ICommandLine* CommandLine()
{
	return s_pCommandLine;
}

//-----------------------------------------------------------------------------
// Purpose: exact-token test on a raw command line string
// Input  : *pszCmdLine - 
//          *pszParm    - parameter including its leading '-' or '+'
//-----------------------------------------------------------------------------
bool CommandLine_HasRawParm(const char* pszCmdLine, const char* pszParm)
{
	const size_t nParmLen = strlen(pszParm);

	for (const char* pszFound = strstr(pszCmdLine, pszParm); pszFound; pszFound = strstr(pszFound + 1, pszParm))
	{
		const char cEnd = pszFound[nParmLen];
		const bool bStartsToken = pszFound == pszCmdLine || pszFound[-1] == ' ' || pszFound[-1] == '"';

		if (bStartsToken && (cEnd == '\0' || cEnd == ' ' || cEnd == '"'))
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: appends each space separated parameter of 'svParms' that the
//          command line does not have yet
//-----------------------------------------------------------------------------
static void CommandLine_AppendMissingParms(string& svCmdLine, const string& svParms)
{
	size_t nPos = 0;

	while (nPos < svParms.length())
	{
		const size_t nEnd = Min(svParms.find(' ', nPos), svParms.length());
		const string svParm = svParms.substr(nPos, nEnd - nPos);

		if (!svParm.empty() && !CommandLine_HasRawParm(svCmdLine.c_str(), svParm.c_str()))
		{
			svCmdLine += ' ';
			svCmdLine += svParm;
		}

		nPos = nEnd + 1;
	}
}

//-----------------------------------------------------------------------------
// Purpose: replaces CCommandLine::CreateCmdLine(const char*). The launcher
//          calls it with the process command line; with '-makereslists' it
//          calls it again with a command line derived from the previous one,
//          so every addition is made only when missing.
//-----------------------------------------------------------------------------
void ICommandLine::CreateCmdLine(ICommandLine* thisptr, const char* pszCommandLine)
{
	string svCmdLine = pszCommandLine;

	// Must be present before the launcher looks: it appends its own default
	// game directory otherwise.
	if (!CommandLine_HasRawParm(svCmdLine.c_str(), "-game"))
	{
		svCmdLine += " -game \"" + s_svModDir + "\"";
	}

	CommandLine_AppendMissingParms(svCmdLine, s_svSdkParms);

	if (svCmdLine.length() > COMMANDLINE_MAX_LENGTH)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The command line is %zu characters long; the game supports %zu\n",
			svCmdLine.length(), COMMANDLINE_MAX_LENGTH);
	}

	CCommandLine__CreateCmdLine(thisptr, svCmdLine.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: binds the game's command line object and wraps its creation
// Input  : *pszModDir   - game directory used when '-game' is absent
//          *pszSdkParms - space separated parameters to add when absent
//-----------------------------------------------------------------------------
void CommandLine_Init(const char* pszModDir, const char* pszSdkParms)
{
	s_svModDir = pszModDir;
	s_svSdkParms = pszSdkParms;

	ICommandLine* (*const v_CommandLine)() = g_Tier0Dll.GetExportedSymbol("CommandLine").RCast<ICommandLine* (*)()>();

	if (!v_CommandLine)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%s does not export 'CommandLine'\n", g_Tier0Dll.GetModuleName().c_str());
	}

	s_pCommandLine = v_CommandLine();

	// CCommandLine vftable and CCommandLine::CreateCmdLine(const char*).
	const CMemory pVTable = g_Tier0Dll.Offset(0x4ED40);
	const CMemory pCreateCmdLine = Module_CheckedRVA(g_Tier0Dll, 0xBF60, "40 53 55 56 57 41 56 B8 40 10 00 00");

	void** const ppObjectVTable = reinterpret_cast<void**>(s_pCommandLine);

	if (*ppObjectVTable != pVTable.RCast<void*>() ||
		pVTable.RCast<void**>()[COMMANDLINE_VTABLE_CREATECMDLINE] != pCreateCmdLine.RCast<void*>())
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The command line object of %s is not the supported build\n",
			g_Tier0Dll.GetModuleName().c_str());
	}

	// The object lives in writable data, so its vtable pointer is swapped for
	// a copy with one replaced entry instead of patching read-only memory.
	memcpy(s_CommandLineVTable, pVTable.RCast<void**>(), sizeof(s_CommandLineVTable));
	CCommandLine__CreateCmdLine = pCreateCmdLine.RCast<CCommandLine_CreateCmdLine_t>();
	s_CommandLineVTable[COMMANDLINE_VTABLE_CREATECMDLINE] = static_cast<CCommandLine_CreateCmdLine_t>(&ICommandLine::CreateCmdLine);

	*ppObjectVTable = s_CommandLineVTable;
}
