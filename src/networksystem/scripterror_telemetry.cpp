//=============================================================================//
//
// Purpose: Anonymous script error telemetry.
//
// Every script error report a VM prints ("SCRIPT ERROR:" or "SCRIPT ASSERT:",
// the offending source line, "CALLSTACK" with up to 32 "*FUNCTION [name()]
// source line [N]" frames, then LOCALS and DIAGPRINTS) is captured from the
// script error callbacks. The error message and the call stack are
// sanitised; locals and diagnostic prints are never read. With
// 'delta_script_error_reporting' 1 a worker thread posts the report to
// 'delta_script_error_service_url' and the code the service assigns shows in
// the console and in the script error toast. With 0 nothing is sent.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/cvar.h"
#include "engine/host.h"
#include "vscript/languages/squirrel_re/include/sqvm.h"
#include "networksystem/scripterror_report.h"
#include "networksystem/scripterror_telemetry.h"
#include "networksystem/scripterror_modstate.h"

#include <condition_variable>
#include <deque>

static ConVar delta_script_error_reporting("delta_script_error_reporting", "1", FCVAR_ARCHIVE_PLAYERPROFILE,
	"Anonymously report sanitized script errors to R1Delta");
static ConVar delta_script_error_service_url("delta_script_error_service_url", SCRIPT_ERROR_DEFAULT_SERVICE_URL, FCVAR_ARCHIVE_PLAYERPROFILE,
	"HTTPS service used for anonymous R1Delta script error reports");

constexpr int SCRIPT_ERROR_CONTEXTS = static_cast<int>(SQCONTEXT::COUNT);

// Reports waiting for upload; the oldest is dropped when another comes.
constexpr size_t SCRIPT_ERROR_MAX_QUEUED = 16;

// A script error within this time after the previous one is a cascade.
constexpr uint64 SCRIPT_ERROR_CASCADE_WINDOW_MS = 30000;

static constexpr std::string_view SCRIPT_ERROR_MARKER = "SCRIPT ERROR:";
static constexpr std::string_view SCRIPT_ASSERT_MARKER = "SCRIPT ASSERT:";

// The game prints this for an error object that is not a string.
static constexpr std::string_view SCRIPT_ERROR_UNKNOWN = "[unknown]";

enum class EScriptErrorCapturePhase
{
	IDLE,            // Before the error line.
	AWAIT_CALLSTACK, // After the error line: the offending source line.
	CALLSTACK,       // Frames.
	DETAILS          // Locals and diagnostic prints: ignored.
};

struct ScriptErrorCapture_t
{
	EScriptErrorCapturePhase m_Phase = EScriptErrorCapturePhase::IDLE;
	ScriptErrorReport_t m_Report;
	bool m_bEligible = false; // Reporting was on when the error came.
};

struct ScriptErrorSettings_t
{
	bool m_bEnabled;
	string m_svServiceUrl;
};

// Guards the sequence, the cascade clock and the status of each VM.
static std::mutex s_StateMutex;
static uint64 s_nLastSequence = 0;
static uint64 s_nLastErrorAtMs = 0;
static ScriptErrorReportStatus_t s_Status[SCRIPT_ERROR_CONTEXTS];

// Upload queue and its worker. Heap-allocated so a fatal exit without
// Host_Shutdown does not terminate; Host_Shutdown stops and joins it before
// static destructors tear down the queue and condition variable.
static std::mutex s_QueueMutex;
static std::condition_variable s_QueueReady;
static std::deque<ScriptErrorReport_t> s_Queue;
static std::thread* s_pTelemetryWorker = nullptr;
static bool s_bStopTelemetryWorker = false;

//-----------------------------------------------------------------------------
// Purpose: whether reports are sent, and where to; any thread
//-----------------------------------------------------------------------------
static ScriptErrorSettings_t ScriptErrorTelemetry_ReadSettings()
{
	ScriptErrorSettings_t settings;

	// Before registration the convar holds its default, not the player's
	// archived choice.
	settings.m_bEnabled = ConVar_IsRegistered() && delta_script_error_reporting.GetBool();

	const char* const pszServiceUrl = delta_script_error_service_url.GetString();
	const size_t nServiceUrlLen = strnlen_s(pszServiceUrl, SCRIPT_ERROR_MAX_SERVICE_URL_LEN + 1);

	if (nServiceUrlLen > 0 && nServiceUrlLen <= SCRIPT_ERROR_MAX_SERVICE_URL_LEN)
		settings.m_svServiceUrl.assign(pszServiceUrl, nServiceUrlLen);
	else
		settings.m_svServiceUrl = SCRIPT_ERROR_DEFAULT_SERVICE_URL;

	return settings;
}

static const char* ScriptErrorTelemetry_GetProcessMode(const SQCONTEXT context)
{
	if (IsDedicated())
		return "DEDICATED";

	return context == SQCONTEXT::SERVER ? "LISTEN" : "CLIENT";
}

//-----------------------------------------------------------------------------
// Purpose: finds the message of a "SCRIPT ERROR:" or "SCRIPT ASSERT:" line
//-----------------------------------------------------------------------------
static bool ScriptErrorTelemetry_FindErrorText(std::string_view svLine, std::string_view& svErrorText)
{
	svLine = ScriptError_Trim(svLine);

	for (const std::string_view svMarker : { SCRIPT_ERROR_MARKER, SCRIPT_ASSERT_MARKER })
	{
		if (ScriptError_StartsWith(svLine, svMarker))
		{
			svErrorText = ScriptError_Trim(svLine.substr(svMarker.size()));
			return true;
		}
	}

	return false;
}

static bool ScriptErrorTelemetry_IsSection(std::string_view svLine, const std::string_view svName)
{
	svLine = ScriptError_Trim(svLine);

	return svLine == svName
		|| (svLine.size() > svName.size() && ScriptError_StartsWith(svLine, svName) && svLine[svName.size()] == ' ');
}

// The sections after the call stack, which hold the locals and the
// diagnostic prints of the script.
static bool ScriptErrorTelemetry_IsDetailSection(const std::string_view svLine)
{
	return ScriptErrorTelemetry_IsSection(svLine, "LOCALS") || ScriptErrorTelemetry_IsSection(svLine, "DIAGPRINTS");
}

//-----------------------------------------------------------------------------
// Purpose: starts the report of an error line; s_StateMutex held
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_BeginReport(const SQCONTEXT context, ScriptErrorCapture_t& capture,
	const std::string_view svErrorText, const ScriptErrorSettings_t& settings)
{
	capture.m_Phase = EScriptErrorCapturePhase::AWAIT_CALLSTACK;
	capture.m_bEligible = settings.m_bEnabled;
	capture.m_Report = ScriptErrorReport_t{};

	ScriptErrorReport_t& report = capture.m_Report;
	report.m_Context = context;
	report.m_pszVmContext = SQVM_GetContextName(context);
	report.m_nSequence = ++s_nLastSequence;
	report.m_pszProcessMode = ScriptErrorTelemetry_GetProcessMode(context);

	const uint64 nNowMs = GetTickCount64();
	report.m_bCascade = s_nLastErrorAtMs != 0 && nNowMs - s_nLastErrorAtMs <= SCRIPT_ERROR_CASCADE_WINDOW_MS;
	s_nLastErrorAtMs = nNowMs;

	report.m_svError = ScriptError_SanitizeError(svErrorText);
	report.m_svServiceUrl = settings.m_svServiceUrl;
	report.m_Frames.reserve(SCRIPT_ERROR_MAX_FRAMES);

	ScriptErrorReportStatus_t& status = s_Status[static_cast<int>(context)];
	status = ScriptErrorReportStatus_t{};
	status.m_nSequence = report.m_nSequence;
}

//-----------------------------------------------------------------------------
// Purpose: hands the report being built to 'completed' when it is to be sent
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_FinishReport(ScriptErrorCapture_t& capture, vector<ScriptErrorReport_t>& completed)
{
	if (capture.m_Phase != EScriptErrorCapturePhase::IDLE && capture.m_bEligible)
		completed.push_back(std::move(capture.m_Report));

	capture.m_Report = ScriptErrorReport_t{};
	capture.m_Phase = EScriptErrorCapturePhase::IDLE;
	capture.m_bEligible = false;
}

//-----------------------------------------------------------------------------
// Purpose: feeds one line of a printed error report; s_StateMutex held
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_ProcessLine(const SQCONTEXT context, ScriptErrorCapture_t& capture, std::string_view svLine,
	const ScriptErrorSettings_t& settings, vector<ScriptErrorReport_t>& completed)
{
	svLine = ScriptError_Trim(svLine);

	// Nothing after the start of the locals is read.
	if (capture.m_Phase == EScriptErrorCapturePhase::DETAILS)
		return;

	std::string_view svErrorText;

	if (ScriptErrorTelemetry_FindErrorText(svLine, svErrorText))
	{
		ScriptErrorTelemetry_FinishReport(capture, completed);
		ScriptErrorTelemetry_BeginReport(context, capture, svErrorText, settings);

		// Nothing to report about an error without a message.
		if (svErrorText == SCRIPT_ERROR_UNKNOWN)
			ScriptErrorTelemetry_FinishReport(capture, completed);

		return;
	}

	if (capture.m_Phase == EScriptErrorCapturePhase::IDLE)
		return;

	if (ScriptErrorTelemetry_IsDetailSection(svLine))
	{
		ScriptErrorTelemetry_FinishReport(capture, completed);
		capture.m_Phase = EScriptErrorCapturePhase::DETAILS;
		return;
	}

	if (capture.m_Phase == EScriptErrorCapturePhase::AWAIT_CALLSTACK)
	{
		if (svLine == "CALLSTACK")
			capture.m_Phase = EScriptErrorCapturePhase::CALLSTACK;

		return;
	}

	if (svLine.empty())
		return;

	if (ScriptError_StartsWith(svLine, "*FUNCTION ["))
	{
		if (capture.m_bEligible && capture.m_Report.m_Frames.size() < SCRIPT_ERROR_MAX_FRAMES)
		{
			ScriptErrorFrame_t frame;

			if (ScriptError_ParseFrame(svLine, frame))
				capture.m_Report.m_Frames.push_back(std::move(frame));
		}

		return;
	}

	// Any other line ends the call stack.
	ScriptErrorTelemetry_FinishReport(capture, completed);
}

//-----------------------------------------------------------------------------
// Purpose: uploads queued reports, one at a time
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_WorkerThread()
{
	for (;;)
	{
		ScriptErrorReport_t report;

		{
			std::unique_lock<std::mutex> lock(s_QueueMutex);
			s_QueueReady.wait(lock, [] { return s_bStopTelemetryWorker || !s_Queue.empty(); });

			if (s_bStopTelemetryWorker)
				return;

			report = std::move(s_Queue.front());
			s_Queue.pop_front();
		}

		// The player may have turned reporting off since the error.
		if (!delta_script_error_reporting.GetBool())
			continue;

		string svCode;
		bool bIsNew = false;
		bool bUploaded = false;

		try
		{
			ScriptError_Classify(report);
			bUploaded = ScriptError_Upload(report, svCode, bIsNew);
		}
		catch (const std::exception& e)
		{
			DevWarning(eDLL_T::ENGINE, "Script error report upload failed: %s\n", e.what());
		}

		if (!bUploaded)
			continue;

		Msg(eDLL_T::ENGINE, "Script error report uploaded as #%s%s%s.\n", svCode.c_str(), bIsNew ? "" : " (existing report)",
			report.m_nSchema >= SCRIPT_ERROR_SCHEMA_MODDED
				? (" [schema 2, modded: " + ScriptModding::ReasonText(report.m_nModdedReasons) + "]").c_str() : "");

		std::lock_guard<std::mutex> lock(s_StateMutex);
		ScriptErrorReportStatus_t& status = s_Status[static_cast<int>(report.m_Context)];

		// A newer error of this VM took the slot.
		if (status.m_nSequence != report.m_nSequence)
			continue;

		status.m_bHasCode = true;
		status.m_bIsNew = bIsNew;
		strncpy_s(status.m_szCode, svCode.c_str(), _TRUNCATE);
	}
}

//-----------------------------------------------------------------------------
// Purpose: queues a report for upload and starts the worker on first use
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_Enqueue(ScriptErrorReport_t&& report)
{
	std::lock_guard<std::mutex> lock(s_QueueMutex);

	if (s_bStopTelemetryWorker)
		return;

	if (s_Queue.size() == SCRIPT_ERROR_MAX_QUEUED)
		s_Queue.pop_front();

	s_Queue.push_back(std::move(report));

	if (!s_pTelemetryWorker)
	{
		s_pTelemetryWorker = new std::thread(&ScriptErrorTelemetry_WorkerThread);
		SetThreadDescription(s_pTelemetryWorker->native_handle(), L"ScriptErrorTelemetry");
	}

	s_QueueReady.notify_one();
}

//-----------------------------------------------------------------------------
// Purpose: stops the upload worker before static destructors run
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_OnHostShutdown()
{
	std::thread* pWorker = nullptr;
	{
		std::lock_guard<std::mutex> lock(s_QueueMutex);
		s_bStopTelemetryWorker = true;
		s_Queue.clear();
		pWorker = s_pTelemetryWorker;
		s_pTelemetryWorker = nullptr;
	}

	s_QueueReady.notify_all();

	if (pWorker)
	{
		if (pWorker->joinable())
			pWorker->join();
		delete pWorker;
	}
}

//-----------------------------------------------------------------------------
// Purpose: captures the reports in what the game printed for a script error;
//          on the thread of the VM
//-----------------------------------------------------------------------------
static void ScriptErrorTelemetry_OnScriptError(const ScriptErrorInfo_t& info)
{
	const int nContext = static_cast<int>(info.m_Context);

	if (!info.m_pszReport || nContext < 0 || nContext >= SCRIPT_ERROR_CONTEXTS)
		return;

	// Runs inside the game's error handler: nothing may unwind into it.
	try
	{
		const ScriptErrorSettings_t settings = ScriptErrorTelemetry_ReadSettings();
		vector<ScriptErrorReport_t> completed;

		{
			std::lock_guard<std::mutex> lock(s_StateMutex);

			ScriptErrorCapture_t capture;
			std::string_view svText = info.m_pszReport;

			while (!svText.empty())
			{
				const size_t nNewline = svText.find('\n');
				ScriptErrorTelemetry_ProcessLine(info.m_Context, capture, svText.substr(0, nNewline), settings, completed);

				if (nNewline == std::string_view::npos)
					break;

				svText.remove_prefix(nNewline + 1);
			}

			ScriptErrorTelemetry_FinishReport(capture, completed);
		}

		for (ScriptErrorReport_t& report : completed)
			ScriptErrorTelemetry_Enqueue(std::move(report));
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::ENGINE, "Script error report capture failed: %s\n", e.what());
	}
}

//-----------------------------------------------------------------------------
bool ScriptErrorTelemetry_GetStatus(const SQCONTEXT context, ScriptErrorReportStatus_t& status)
{
	const int nContext = static_cast<int>(context);

	if (nContext < 0 || nContext >= SCRIPT_ERROR_CONTEXTS)
		return false;

	std::lock_guard<std::mutex> lock(s_StateMutex);
	status = s_Status[nContext];

	return status.m_nSequence != 0;
}

//-----------------------------------------------------------------------------
void ScriptErrorTelemetry_Init(void)
{
	ScriptModState_Init();
	SQVM_AddErrorCallback(&ScriptErrorTelemetry_OnScriptError);
	Host_AddShutdownCallback(&ScriptErrorTelemetry_OnHostShutdown);
}
