//=============================================================================//
//
// Purpose: 'delta_crash_test': forces the fatal conditions the crash handler
//          reports, to check that each one writes a crash report.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/crashhandler.h"
#include "tier0/logging.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"

// Code raised for 'invariant'; inside the 0xE042xxxx range of R1Delta's own
// fatal-invariant exceptions.
constexpr DWORD EXCEPTION_CRASH_TEST_INVARIANT = EXCEPTION_R1DELTA_FATAL_RANGE | 0x0001;

//-----------------------------------------------------------------------------
// Purpose: delta_crash_test <engine_error|invariant>
//-----------------------------------------------------------------------------
static void CrashTest_f(const CCommand& args)
{
	const char* const pszKind = args.ArgC() >= 2 ? args.Arg(1) : "";

	if (_stricmp(pszKind, "engine_error") == 0)
	{
		// The game's 'Error': once the engine's logging listener is registered
		// it ends in the engine's 'Sys_Error' (report, message box, exit 100).
		Msg(eDLL_T::ENGINE, "delta_crash_test: calling the game's Error()\n");
		Tier0_Error("delta_crash_test: forced engine error");
		return;
	}

	if (_stricmp(pszKind, "invariant") == 0)
	{
		Msg(eDLL_T::ENGINE, "delta_crash_test: raising a fatal-invariant exception (0x%08X)\n", EXCEPTION_CRASH_TEST_INVARIANT);
		RaiseException(EXCEPTION_CRASH_TEST_INVARIANT, EXCEPTION_NONCONTINUABLE, 0, nullptr);
		return;
	}

	Msg(eDLL_T::ENGINE, "usage: delta_crash_test <engine_error|invariant>; ends the game with a crash report\n");
}

static ConCommand delta_crash_test("delta_crash_test", CrashTest_f,
	"Force a fatal condition to test the crash report: 'engine_error' (the game's Error()) or 'invariant' (a 0xE042xxxx exception).",
	FCVAR_HIDDEN);
