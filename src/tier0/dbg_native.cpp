#include "core/stdafx.h"
#include "tier0/logging.h"

static decltype(&Tier0_Error) v_Tier0_Error;

// Native Error integration stays separate from the standalone debug runtime.
// Debugger tag in front of the text of a fatal engine error.
static const char* const LOG_TIER0_ERROR_DEBUGGER_TAG = "[r1delta_tier0_error] ";

// Fatal engine errors that are ignored: a script or a mod sending a user
// message the game does not know must not take the server down. Compared
// against the format string.
static const char* const s_IgnoredEngineErrors[] =
{
	"UserMessageBegin:  Unregistered message '%s'\n",
	"MESSAGE_END called with no active message\n",
};

//-----------------------------------------------------------------------------
// Purpose: the game's fatal error function; ignores the errors in
//          s_IgnoredEngineErrors and tags the others for the debugger
//-----------------------------------------------------------------------------
void Tier0_Error(const char* pMsgFormat, ...)
{
	for (const char* const pszIgnored : s_IgnoredEngineErrors)
	{
		if (strcmp(pMsgFormat, pszIgnored) == 0)
			return;
	}

	char szMessage[LOG_MAX_LINE];

	va_list args;
	va_start(args, pMsgFormat);
	vsnprintf(szMessage, sizeof(szMessage), pMsgFormat, args);
	va_end(args);

	// The text follows through the SDK's listener.
	OutputDebugStringA(LOG_TIER0_ERROR_DEBUGGER_TAG);

	// The game tests the format, not the text, for a lone line break.
	if (strcmp(pMsgFormat, "\n") == 0)
		v_Tier0_Error("\n");
	else
		v_Tier0_Error("%s", szMessage);
}
DECLARE_HOOK(Tier0Logging_Error, "tier0.dll + 0xEA30 : 48 89 4C 24 08 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 B8 50 10 00 00",
	&v_Tier0_Error, Tier0_Error);
