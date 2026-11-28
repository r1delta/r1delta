#include "core/stdafx.h"
#include "core/logger.h"
#include "tier0/logging.h"

//-----------------------------------------------------------------------------
// Purpose: tests whether the caller of a file logger method is the game's
//          tier0 itself. Its logging system copies every message to the file
//          logger, and those messages already reached the SDK's listener.
//-----------------------------------------------------------------------------
static bool Logger_IsTier0Caller(const void* const pReturnAddress)
{
	const uintp nAddress = reinterpret_cast<uintp>(pReturnAddress);
	const uintp nBase = g_Tier0Dll.GetModuleBase();

	return nAddress >= nBase && nAddress < nBase + g_Tier0Dll.GetModuleSize();
}

//#############################################################################
// TFO FILE LOGGER METHODS
//#############################################################################

// ITFOFileLogger::Log and ITFOFileLogger::LogSync
void ITFOFileLogger::Log(ITFOFileLogger*, const char* pszFormat, ...)
{
	if (Logger_IsTier0Caller(_ReturnAddress()))
		return;

	char szMessage[LOG_TFO_FILE_LOGGER_MAX_MESSAGE];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szMessage, sizeof(szMessage), pszFormat ? pszFormat : "(null)", args);
	va_end(args);

	Logger_WriteTFOFileLoggerLine(szMessage);
}

// ITFOFileLogger::LogW
void ITFOFileLogger::LogW(ITFOFileLogger*, const wchar_t* pwszFormat, ...)
{
	if (Logger_IsTier0Caller(_ReturnAddress()))
		return;

	wchar_t wszMessage[LOG_TFO_FILE_LOGGER_MAX_MESSAGE];

	va_list args;
	va_start(args, pwszFormat);
	_vsnwprintf_s(wszMessage, std::size(wszMessage), _TRUNCATE, pwszFormat ? pwszFormat : L"(null)", args);
	va_end(args);

	char szMessage[LOG_TFO_FILE_LOGGER_MAX_MESSAGE];

	if (WideCharToMultiByte(CP_UTF8, 0, wszMessage, -1, szMessage, sizeof(szMessage), NULL, NULL) <= 0)
		szMessage[0] = '\0';

	Logger_WriteTFOFileLoggerLine(szMessage);
}

// ITFOFileLogger::LogLevel
void ITFOFileLogger::LogLevel(ITFOFileLogger*, int, const char* pszFormat, ...)
{
	if (Logger_IsTier0Caller(_ReturnAddress()))
		return;

	char szMessage[LOG_TFO_FILE_LOGGER_MAX_MESSAGE];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szMessage, sizeof(szMessage), pszFormat ? pszFormat : "(null)", args);
	va_end(args);

	Logger_WriteTFOFileLoggerLine(szMessage);
}

// ITFOFileLogger::StageLog and ITFOFileLogger::StageError
void ITFOFileLogger::StageLog(ITFOFileLogger*, const char* pszMessage)
{
	Logger_WriteTFOFileLoggerLine(pszMessage);
}

// The inactive logger has distinct native entries for each message signature.
using TFOFileLogFn = void(*)(ITFOFileLogger*, const char*, ...);
using TFOFileLogWideFn = void(*)(ITFOFileLogger*, const wchar_t*, ...);
using TFOFileLogLevelFn = void(*)(ITFOFileLogger*, int, const char*, ...);
using TFOFileStageLogFn = void(*)(ITFOFileLogger*, const char*);
static TFOFileLogFn s_TFOFileLoggerOriginalLog;
DECLARE_HOOK(TFOFileLogger_Log, "tier0.dll + 0x5E30 : 4C 89 44 24 18 4C 89 4C 24 20 C3 CC CC CC CC CC",
	&s_TFOFileLoggerOriginalLog, static_cast<TFOFileLogFn>(&ITFOFileLogger::Log));
static TFOFileLogWideFn s_TFOFileLoggerOriginalLogWide;
DECLARE_HOOK(TFOFileLogger_LogWide, "tier0.dll + 0x5E50 : 4C 89 44 24 18 4C 89 4C 24 20 C3 CC CC CC CC CC",
	&s_TFOFileLoggerOriginalLogWide, static_cast<TFOFileLogWideFn>(&ITFOFileLogger::LogW));
static TFOFileLogFn s_TFOFileLoggerOriginalLogSync;
DECLARE_HOOK(TFOFileLogger_LogSync, "tier0.dll + 0x5E40 : 4C 89 44 24 18 4C 89 4C 24 20 C3 CC CC CC CC CC",
	&s_TFOFileLoggerOriginalLogSync, static_cast<TFOFileLogFn>(&ITFOFileLogger::Log));
static TFOFileLogLevelFn s_TFOFileLoggerOriginalLogLevel;
DECLARE_HOOK(TFOFileLogger_LogLevel, "tier0.dll + 0x5E60 : 4C 89 4C 24 20 C3 CC CC CC CC CC CC CC CC CC CC",
	&s_TFOFileLoggerOriginalLogLevel, static_cast<TFOFileLogLevelFn>(&ITFOFileLogger::LogLevel));
static TFOFileStageLogFn s_TFOFileLoggerOriginalStageLog;
DECLARE_HOOK(TFOFileLogger_StageLog, "tier0.dll + 0x5EE0 : C2 00 00 CC CC CC CC CC CC CC CC CC CC CC CC CC",
	&s_TFOFileLoggerOriginalStageLog, static_cast<TFOFileStageLogFn>(&ITFOFileLogger::StageLog));
static TFOFileStageLogFn s_TFOFileLoggerOriginalStageError;
DECLARE_HOOK(TFOFileLogger_StageError, "tier0.dll + 0x5EF0 : C2 00 00 CC CC CC CC CC CC CC CC CC CC CC CC CC",
	&s_TFOFileLoggerOriginalStageError, static_cast<TFOFileStageLogFn>(&ITFOFileLogger::StageLog));

ON_DLL_LOAD("tier0.dll", Tier0LoggingBindings, [](CModule&)
{
	Module_CheckedRVA(g_Tier0Dll, 0x113A0, "40 53 48 83 EC 20 48 8B D9 E8 82 F1 FF FF 48 8B C8 48 8B D3").GetPtr(v_LoggingSystem_RegisterLoggingListener);
	Module_CheckedRVA(g_Tier0Dll, 0x11490, "40 53 48 83 EC 20 48 8B D9 E8 92 F0 FF FF 48 8B C8 48 8B D3").GetPtr(v_LoggingSystem_FindChannel);
	Module_CheckedRVA(g_Tier0Dll, 0x11D70, "48 89 5C 24 10 48 89 74 24 20 44 89 44 24 18 57 48 83 EC 30").GetPtr(v_LoggingSystem_LogDirect);
	g_pTier0Instance = g_Tier0Dll.Offset(0x61960).RCast<HMODULE*>();

	LogFunAdr("LoggingSystem_RegisterLoggingListener", v_LoggingSystem_RegisterLoggingListener);
	LogFunAdr("LoggingSystem_FindChannel", v_LoggingSystem_FindChannel);
	LogFunAdr("LoggingSystem_LogDirect", v_LoggingSystem_LogDirect);
	LogVarAdr("g_pTier0Instance", g_pTier0Instance);
});

// Preserve the SDK listener in cleared process-wide states, not thread-local captures.
DECLARE_HOOK(LoggingSystem_PushLoggingState, "tier0.dll + 0x113E0 : 48 89 5C 24 08 57 48 83 EC 20 0F B6 DA 0F B6 F9",
	[](auto& hook, bool bThreadLocal, bool bClearState) -> void
{
	hook.Original(bThreadLocal, bClearState);

	if (!bThreadLocal && bClearState)
		Logger_RestoreTier0Listener();
});
// The launcher and engine reset the current state during shutdown.
DECLARE_HOOK(LoggingSystem_ResetCurrentLoggingState, "tier0.dll + 0x11380 : 48 83 EC 28 E8 A7 F1 FF FF 48 8B C8 48 83 C4 28 E9",
	[](auto& hook) -> void
{
	hook.Original();

	Logger_RestoreTier0Listener();
});
