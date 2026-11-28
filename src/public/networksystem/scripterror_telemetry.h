//=============================================================================//
//
// Purpose: Anonymous script error telemetry (delta_script_error_reporting):
//          the report code of the latest script error of each script VM.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_SCRIPTERROR_TELEMETRY_H
#define NETWORKSYSTEM_SCRIPTERROR_TELEMETRY_H
#include "tier0/platform.h"

enum class SQCONTEXT : int;

// Longest report code the service hands out.
constexpr size_t SCRIPT_ERROR_MAX_CODE_LEN = 52;

struct ScriptErrorReportStatus_t
{
	// Counts the captured script errors of all VMs; 0 before the first error
	// of this VM.
	uint64 m_nSequence;

	// The upload of error 'm_nSequence' returned 'm_szCode'; 'm_bIsNew' when
	// the service had not seen this error before.
	bool m_bHasCode;
	bool m_bIsNew;
	char m_szCode[SCRIPT_ERROR_MAX_CODE_LEN + 1];
};

// Fills 'status' for the latest script error captured on the VM of 'context';
// false when that VM had none. Any thread.
bool ScriptErrorTelemetry_GetStatus(const SQCONTEXT context, ScriptErrorReportStatus_t& status);

#endif // NETWORKSYSTEM_SCRIPTERROR_TELEMETRY_H
