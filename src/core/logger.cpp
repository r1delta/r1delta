//=============================================================================//
//
// Purpose: Collects every log line of the process and writes it to the SDK's
//          outputs: the external console, the SDK log file, the debugger and
//          the crash report's console tail.
//
// -----------------------------------------------------------------------------
// Lines come from three sources:
//  - the game's logging system (tier0 Msg, Warning, ConMsg, ...), through a
//    listener registered with it;
//  - the SDK's own Msg/Warning/Error/DevMsg, through g_CoreMsgVCallback. They
//    are also logged into the game's logging system, so they show up in the
//    developer console;
//  - the game's file logger ('GetTFOFileLogger'), which does nothing at the
//    default file log level; its message methods are replaced here.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "core/logger.h"
#include "tier0/icommandline.h"
#include "tier0/logging.h"
#include "engine/cmd.h"
#include "tier0/crash_report_context.h"
#include "windows/console.h"

// Colors the engine's developer console gives each severity; the external
// console uses the same ones. A message has the caller's color, else the
// console's default.
const Color LOG_COLOR_UNSPECIFIED(0, 0, 0, 0);
const Color LOG_COLOR_WARNING(255, 90, 90, 255);
const Color LOG_COLOR_ASSERT(255, 20, 20, 255);
const Color LOG_COLOR_ERROR(20, 70, 255, 255);

// Name of the channel the game's Msg, Warning and Error log on.
static const char* const LOG_GENERAL_CHANNEL_NAME = "General";

// Prefix of the lines the game writes to its file logger.
#define LOG_TFO_FILE_LOGGER_PREFIX "[TFO] "

// The SDK's own diagnostics carry one of these markers.
static const char* const s_DiagnosticMarkers[] =
{
	"R1Delta:",
	"[r1delta_core]",
};

// A diagnostic line with one of these tokens reports a real failure and is
// never dropped.
static const char* const s_SevereTokens[] =
{
	"fatal", "Fatal", "FATAL",
	"error", "Error", "ERROR",
	"crash", "Crash", "CRASH",
	"SERVER SCRIPT", "SCRIPT ERROR",
	"[r1delta_tier0_error]",
};

class CSDKLoggingListener : public ILoggingListener
{
public:
	virtual void Log(const LoggingContext_t* pContext, const char* pMessage);
};

static HANDLE s_hLogFile = INVALID_HANDLE_VALUE;
static std::mutex s_LogMutex;

static bool s_bLogToConsole = false;
static bool s_bSuppressDiagnostics = false;

static CSDKLoggingListener s_SDKLoggingListener;
static std::atomic<bool> s_bTier0Ready{ false };
static LoggingChannelID_t s_nGeneralChannel = -1;

// Set while this thread logs an SDK line into the game's logging system; the
// SDK's listener then ignores the line, which already reached the outputs.
static thread_local bool s_bForwardingToEngine = false;

// Line subscribers (Logger_AddLineCallback). Slots fill front to back; the
// count is published after the slot, so readers never see an empty slot.
static std::atomic<LoggerLineCallback_t> s_LineCallbacks[LOGGER_MAX_LINE_CALLBACKS];
static std::atomic<size_t> s_nLineCallbacks{ 0 };
static std::mutex s_LineCallbackAddMutex;

//-----------------------------------------------------------------------------
// Purpose: tests whether a line is SDK diagnostic chatter that a dedicated
//          server keeps off its outputs
//-----------------------------------------------------------------------------
static bool Logger_ShouldSuppress(const char* const pszText)
{
	if (!s_bSuppressDiagnostics)
		return false;

	bool bDiagnostic = false;

	for (const char* const pszMarker : s_DiagnosticMarkers)
	{
		if (strstr(pszText, pszMarker))
		{
			bDiagnostic = true;
			break;
		}
	}

	if (!bDiagnostic)
		return false;

	// Keep real failures visible.
	for (const char* const pszToken : s_SevereTokens)
	{
		if (strstr(pszText, pszToken))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: writes text to the external console in a color; the color ends
//          before the line break so it does not leak into the next line
//-----------------------------------------------------------------------------
static void Logger_WriteConsole(const char* const pszText, size_t nLen, const Color color)
{
	if (color == LOG_COLOR_UNSPECIFIED || !Console_HasAnsiColor())
	{
		Console_Write(pszText, nLen);
		return;
	}

	static const char s_szColorReset[] = "\x1b[0m";

	size_t nLineBreakLen = 0;

	while (nLineBreakLen < nLen && (pszText[nLen - nLineBreakLen - 1] == '\n' || pszText[nLen - nLineBreakLen - 1] == '\r'))
		++nLineBreakLen;

	char szColor[32];
	const int nColorLen = snprintf(szColor, sizeof(szColor), "\x1b[38;2;%u;%u;%um", color.r(), color.g(), color.b());

	Console_Write(szColor, static_cast<size_t>(nColorLen));
	Console_Write(pszText, nLen - nLineBreakLen);
	Console_Write(s_szColorReset, sizeof(s_szColorReset) - 1);
	Console_Write(pszText + nLen - nLineBreakLen, nLineBreakLen);
}

//-----------------------------------------------------------------------------
// Purpose: writes one piece of log text to every output
// Input  : *pszText - 
//          color    - color on the external console
//          bEcho    - false keeps the text off the external console
//-----------------------------------------------------------------------------
static void Logger_Write(const char* const pszText, const Color color, const bool bEcho)
{
	const size_t nLen = strlen(pszText);

	if (!nLen)
		return;

	RecordConsoleTailLine(pszText);
	OutputDebugStringA(pszText);

	const size_t nCallbacks = s_nLineCallbacks.load(std::memory_order_acquire);

	for (size_t i = 0; i < nCallbacks; i++)
		s_LineCallbacks[i].load(std::memory_order_relaxed)(pszText);

	std::lock_guard<std::mutex> lock(s_LogMutex);

	if (bEcho && s_bLogToConsole)
		Logger_WriteConsole(pszText, nLen, color);

	if (s_hLogFile != INVALID_HANDLE_VALUE)
	{
		DWORD nWritten;
		WriteFile(s_hLogFile, pszText, static_cast<DWORD>(nLen), &nWritten, NULL);
	}
}

//-----------------------------------------------------------------------------
// Purpose: adds a subscriber that receives every line written to the outputs
// Input  : pfnCallback - see LoggerLineCallback_t
//-----------------------------------------------------------------------------
void Logger_AddLineCallback(const LoggerLineCallback_t pfnCallback)
{
	std::lock_guard<std::mutex> lock(s_LineCallbackAddMutex);
	const size_t nCount = s_nLineCallbacks.load(std::memory_order_relaxed);

	if (nCount >= LOGGER_MAX_LINE_CALLBACKS)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Too many log line callbacks (%zu)\n", LOGGER_MAX_LINE_CALLBACKS);
	}

	s_LineCallbacks[nCount].store(pfnCallback, std::memory_order_relaxed);
	s_nLineCallbacks.store(nCount + 1, std::memory_order_release);
}

//-----------------------------------------------------------------------------
// Purpose: tests whether the calling thread holds the Windows loader lock
//-----------------------------------------------------------------------------
static bool Logger_InLoaderLock()
{
	const RTL_CRITICAL_SECTION* const pLoaderLock =
		reinterpret_cast<const RTL_CRITICAL_SECTION*>(CModule::GetProcessEnvironmentBlock()->LoaderLock);

	return pLoaderLock->OwningThread == reinterpret_cast<HANDLE>(static_cast<uintp>(GetCurrentThreadId()));
}

//-----------------------------------------------------------------------------
// Purpose: logs a line that did not come from the game's logging system into
//          it, so the engine's listeners (the developer console) show it
//-----------------------------------------------------------------------------
static void Logger_ForwardToEngine(const LoggingSeverity_t severity, const char* const pszText)
{
	if (!s_bTier0Ready.load(std::memory_order_acquire))
		return;

	// A line logged from inside the forward below (a hook on the console
	// path, for example) must not recurse into the logging system.
	if (s_bForwardingToEngine)
		return;

	// Module load hooks log while the loader lock is held. The engine's
	// listeners take their own locks and may need the loader; calling them
	// from here could deadlock against a thread that logs while it loads.
	if (Logger_InLoaderLock())
		return;

	s_bForwardingToEngine = true;
	v_LoggingSystem_LogDirect(s_nGeneralChannel, severity, LOG_COLOR_UNSPECIFIED, pszText);
	s_bForwardingToEngine = false;
}

//-----------------------------------------------------------------------------
// Purpose: receives every message of the game's logging system
//-----------------------------------------------------------------------------
void CSDKLoggingListener::Log(const LoggingContext_t* pContext, const char* pMessage)
{
	if (s_bForwardingToEngine)
		return;

	if (Logger_ShouldSuppress(pMessage))
		return;

	Color color;

	switch (pContext->m_Severity)
	{
	case LS_WARNING: color = LOG_COLOR_WARNING; break;
	case LS_ASSERT:  color = LOG_COLOR_ASSERT; break;
	case LS_ERROR:   color = LOG_COLOR_ERROR; break;
	default:         color = pContext->m_Color; break;
	}

	Logger_Write(pMessage, color, (pContext->m_Flags & LCF_DO_NOT_ECHO) == 0);
}

//-----------------------------------------------------------------------------
// Purpose: writes one formatted SDK log line to every output and to the
//          game's developer console
//-----------------------------------------------------------------------------
void EngineLoggerSink(LogType_t logType, eDLL_T /*context*/, const char* pszLine)
{
	if (Logger_ShouldSuppress(pszLine))
		return;

	Color color = LOG_COLOR_UNSPECIFIED;

	if (logType == LogType_t::LOG_WARNING)
		color = LOG_COLOR_WARNING;
	else if (logType == LogType_t::LOG_ERROR)
		color = LOG_COLOR_ERROR;

	Logger_Write(pszLine, color, true);

	// An SDK error is logged as a warning: the game treats a message of
	// error severity as fatal, and the SDK terminates on its own when the
	// error is.
	Logger_ForwardToEngine(logType == LogType_t::LOG_INFO ? LS_MESSAGE : LS_WARNING, pszLine);
}

//-----------------------------------------------------------------------------
// Purpose: writes one message the game sent to its file logger
//-----------------------------------------------------------------------------
void Logger_WriteTFOFileLoggerLine(const char* const pszMessage)
{
	char szLine[LOG_TFO_FILE_LOGGER_MAX_MESSAGE + sizeof(LOG_TFO_FILE_LOGGER_PREFIX) + 1];
	snprintf(szLine, sizeof(szLine), LOG_TFO_FILE_LOGGER_PREFIX "%s\n", pszMessage ? pszMessage : "(null)");

	if (Logger_ShouldSuppress(szLine))
		return;

	Logger_Write(szLine, LOG_COLOR_UNSPECIFIED, true);
	Logger_ForwardToEngine(LS_MESSAGE, szLine);
}

//#############################################################################
// MANAGEMENT
//#############################################################################

//-----------------------------------------------------------------------------
// Purpose: asks the engine to quit on its next frame; the console control
//          handler waits until the SDK finished shutting down
//-----------------------------------------------------------------------------
static void Logger_RequestQuit()
{
	Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "quit\n");
	Cbuf_AddText(ECommandTarget_t::CBUF_SERVER, "quit\n");
}

//-----------------------------------------------------------------------------
// Purpose: opens the outputs and routes SDK log lines to this sink
// Input  : &svRootDir - root directory of the game installation
//-----------------------------------------------------------------------------
void Logger_Init(const wstring& svRootDir)
{
	const char* const pszCmdLine = GetCommandLineA();
	const bool bDedicated = IsDedicated();

	s_bSuppressDiagnostics = bDedicated
		&& !CommandLine_HasRawParm(pszCmdLine, LOGGER_VERBOSE_PARM)
		&& !CommandLine_HasRawParm(pszCmdLine, LOGGER_VERBOSE_PARM_LEGACY);

	const wstring svLogDir = svRootDir + L"\\r1delta\\logs";
	CreateDirectoryW(svLogDir.c_str(), NULL);

	const wstring svLogFile = svLogDir + L"\\gamesdk.log";
	s_hLogFile = CreateFileW(svLogFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

	// Another instance (-multiple) of the same root holds gamesdk.log; this one
	// writes its own file instead of logging nowhere.
	if (s_hLogFile == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION)
	{
		const wstring svInstanceLogFile = svLogDir + L"\\gamesdk_" + std::to_wstring(GetCurrentProcessId()) + L".log";
		s_hLogFile = CreateFileW(svInstanceLogFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	}

	if ((bDedicated && !Dedicated_IsGuiMode()) || CommandLine_HasRawParm(pszCmdLine, LOGGER_ALLOC_CONSOLE_PARM))
	{
		s_bLogToConsole = Console_Init(true);
		Console_SetCloseCallback(&Logger_RequestQuit);
	}

	g_CoreMsgVCallback = &EngineLoggerSink;
}

//-----------------------------------------------------------------------------
// Purpose: closes the log file and the console; later lines only reach the
//          debugger
//-----------------------------------------------------------------------------
void Logger_Shutdown()
{
	std::lock_guard<std::mutex> lock(s_LogMutex);

	if (s_hLogFile != INVALID_HANDLE_VALUE)
	{
		CloseHandle(s_hLogFile);
		s_hLogFile = INVALID_HANDLE_VALUE;
	}

	if (s_bLogToConsole)
	{
		s_bLogToConsole = false;
		Console_Shutdown();
	}
}

//-----------------------------------------------------------------------------
// Purpose: registers the SDK's listener with the game's logging system
//-----------------------------------------------------------------------------
void Logger_OnTier0Ready()
{
	if (s_bTier0Ready.load(std::memory_order_acquire))
		return;

	if (!g_Tier0Dll.IsLoaded() || !v_LoggingSystem_RegisterLoggingListener)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Logger_OnTier0Ready was called before the game's tier0 module was mapped\n");
	}

	// The logging system allocates and uses its C runtime, which is only
	// initialized once the module's entry point ran.
	if (!*g_pTier0Instance)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Logger_OnTier0Ready was called before the game's tier0 module finished loading\n");
	}

	s_nGeneralChannel = v_LoggingSystem_FindChannel(LOG_GENERAL_CHANNEL_NAME);

	if (s_nGeneralChannel < 0)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "The game's logging system has no \"%s\" channel\n", LOG_GENERAL_CHANNEL_NAME);
	}

	v_LoggingSystem_RegisterLoggingListener(&s_SDKLoggingListener);
	s_bTier0Ready.store(true, std::memory_order_release);
}

void Logger_RestoreTier0Listener()
{
	if (s_bTier0Ready.load(std::memory_order_acquire))
		v_LoggingSystem_RegisterLoggingListener(&s_SDKLoggingListener);
}
