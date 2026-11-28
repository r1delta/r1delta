//=============================================================================//
//
// Purpose: Anonymous script error reports: the report a captured script error
//          becomes, its sanitisation and its upload.
//
//=============================================================================//
#ifndef SCRIPTERROR_REPORT_H
#define SCRIPTERROR_REPORT_H

#include "tier0/platform.h"
#include "networksystem/scripterror_modding.h"

enum class SQCONTEXT : int;

constexpr char SCRIPT_ERROR_DEFAULT_SERVICE_URL[] = "https://r1delta-script-errors.r3muxd.workers.dev";

// Longest service URL taken from 'delta_script_error_service_url'; a longer
// value falls back to the default service.
constexpr size_t SCRIPT_ERROR_MAX_SERVICE_URL_LEN = 512;

// Call stack frames sent per report.
constexpr size_t SCRIPT_ERROR_MAX_FRAMES = 32;

// Wire schemas of 'POST /v1/reports'. A service lists the ones it accepts in
// the answer to 'GET /health'. Schema 1 is the report as every deployed
// service understands it; schema 2 adds the modded classification.
constexpr int SCRIPT_ERROR_SCHEMA_LEGACY = 1;
constexpr int SCRIPT_ERROR_SCHEMA_MODDED = 2;

constexpr size_t SCRIPT_ERROR_MAX_PAYLOAD_LEN = 16 * 1024;

struct ScriptErrorFrame_t
{
	string m_svFunction;
	string m_svSource; // Relative to 'scripts/vscripts/' when it lies there.
	int m_nLine = 0;
	bool m_bModded = false; // Schema 2 only.
};

struct ScriptErrorReport_t
{
	SQCONTEXT m_Context{};
	const char* m_pszVmContext = nullptr;   // "SERVER", "CLIENT" or "UI".
	uint64 m_nSequence = 0;
	const char* m_pszProcessMode = nullptr; // "DEDICATED", "LISTEN" or "CLIENT".
	bool m_bCascade = false;                // Another script error came within 30 seconds before.
	string m_svError;                       // Sanitised.
	vector<ScriptErrorFrame_t> m_Frames;    // Sanitised; at most SCRIPT_ERROR_MAX_FRAMES.
	string m_svServiceUrl;
	ScriptModding::ReasonMask_t m_nModdedReasons = 0; // Schema 2 only.
	int m_nSchema = SCRIPT_ERROR_SCHEMA_LEGACY;       // Chosen when the report is posted.
};

std::string_view ScriptError_Trim(std::string_view svText);
bool ScriptError_StartsWith(const std::string_view svText, const std::string_view svPrefix);

// Turns a script error message into ASCII of at most 1024 characters without
// personal data: quoted values become <redacted>, absolute paths <path>,
// UUIDs, long hex numbers and runs of 7 or more digits <id>, IP addresses
// <ip>; everything from a locals or diagnostics section on is dropped.
string ScriptError_SanitizeError(const std::string_view svText);

// Parses a call stack line "*FUNCTION [name()] source line [N]" into a
// sanitised frame; false when the line has another form.
bool ScriptError_ParseFrame(std::string_view svLine, ScriptErrorFrame_t& frame);

// The JSON body of 'report' in wire schema 'nSchema'; drops frames from the
// end, then shortens the error until it fits SCRIPT_ERROR_MAX_PAYLOAD_LEN
// (the shortened error is written back to the report). Empty when it cannot
// fit.
string ScriptError_BuildPayload(ScriptErrorReport_t& report, const int nSchema);

// The newest schema a service advertises in its 'GET /health' answer
// ({"status":"ok","schemas":[1,2]}). A service without a "schemas" list, or
// an answer that is not that JSON, selects schema 1.
int ScriptError_SelectSchema(const std::string_view svHealthResponse);

// Classifies the report: sets the modded flag of each frame and the game
// level reasons, and logs the verdict. Blocks until the one-per-process scan
// of the game tree finished and reads the filesystem; call from a worker
// thread only.
void ScriptError_Classify(ScriptErrorReport_t& report);

// Posts the report to the service and returns the report code it assigned.
// Blocks for up to a few seconds; never call it on a game thread. May shorten
// the report to fit the size limit of the service.
bool ScriptError_Upload(ScriptErrorReport_t& report, string& svCode, bool& bIsNew);

// Registers the capture of script errors; once at start-up.
void ScriptErrorTelemetry_Init(void);

#endif // SCRIPTERROR_REPORT_H
