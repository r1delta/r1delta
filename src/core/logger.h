#ifndef LOGGER_H
#define LOGGER_H

#include "tier0/platform.h"


// Launch parameter that opens the external console window on a client. A
// dedicated server always logs to its console.
#define LOGGER_ALLOC_CONSOLE_PARM "-allocconsole"

// Launch parameters that keep the SDK's own diagnostics ("R1Delta:" lines) on
// a dedicated server's outputs.
#define LOGGER_VERBOSE_PARM "-r1o_verbose_logs"
#define LOGGER_VERBOSE_PARM_LEGACY "-r1o_fake_dedi_logs"

// Opens the SDK log file '<root>\r1delta\logs\gamesdk.log' and the external
// console, and installs the sink of the SDK's own log lines.
void Logger_Init(const wstring& svRootDir);
void Logger_Flush();
void Logger_Shutdown();

// Registers the SDK's listener with the game's logging system; from then on
// every engine log line reaches the SDK's outputs and every SDK log line
// reaches the game's developer console. Call once the game's tier0 module
// finished loading (its entry point ran); later calls do nothing.
void Logger_OnTier0Ready();
// Reinstalls the ready SDK listener after a native process-wide state reset.
void Logger_RestoreTier0Listener();

// Called with every log line the SDK's outputs receive (engine log lines and
// SDK log lines, text as written, usually ending in a line break), on the
// thread that logged it and without a Logger lock held. The callback must
// not log. Callbacks are never removed; at most LOGGER_MAX_LINE_CALLBACKS can
// be added, from any thread, at any time.
typedef void(*LoggerLineCallback_t)(const char* pszLine);
constexpr size_t LOGGER_MAX_LINE_CALLBACKS = 4;
void Logger_AddLineCallback(const LoggerLineCallback_t pfnCallback);

// Receives every formatted SDK log line (g_CoreMsgVCallback).
void EngineLoggerSink(LogType_t logType, eDLL_T context, const char* pszLine);
// Receives an already formatted native TFO file-logger message.
void Logger_WriteTFOFileLoggerLine(const char* pszMessage);

#endif // LOGGER_H
