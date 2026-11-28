//=============================================================================//
//
// Purpose: EOS SDK log messages on the console.
//
// Each SDK message is printed as " [Level] [Category] text". The level is
// Info, VeryVerbose with -eoslogverbose (and in debug builds). The original
// also declared an r1delta_eos.log writer that returned before opening the
// file; no file is written.
//
//=============================================================================//
#include "core/stdafx.h"
#include "eossdk/eos_logging.h"
#include "eossdk/eos_api.h"
#include "eossdk/eos_threading.h"
#include "tier0/icommandline.h"

namespace
{

bool g_loggingInitialized = false;

eos::EOS_ELogLevel DetermineLogLevel()
{
#ifdef _DEBUG
	return eos::EOS_ELogLevel::EOS_LOG_VeryVerbose;
#else
	const ICommandLine* const pCommandLine = CommandLine();
	if (pCommandLine && pCommandLine->CheckParm("-eoslogverbose"))
		return eos::EOS_ELogLevel::EOS_LOG_VeryVerbose;
	return eos::EOS_ELogLevel::EOS_LOG_Info;
#endif
}

const char* LevelToString(eos::EOS_ELogLevel level)
{
	switch (level)
	{
	case eos::EOS_ELogLevel::EOS_LOG_Fatal: return "Fatal";
	case eos::EOS_ELogLevel::EOS_LOG_Error: return "Error";
	case eos::EOS_ELogLevel::EOS_LOG_Warning: return "Warning";
	case eos::EOS_ELogLevel::EOS_LOG_Info: return "Info";
	case eos::EOS_ELogLevel::EOS_LOG_Verbose: return "Verbose";
	case eos::EOS_ELogLevel::EOS_LOG_VeryVerbose: return "VeryVerbose";
	default: return "Unknown";
	}
}

void OnLogMessageReceived(const eos::EOS_LogMessage* message)
{
	if (!message || !message->Message)
		return;

	Msg(eDLL_T::ENGINE, " [%s] [%s] %s\n", LevelToString(message->Level),
		message->Category ? message->Category : "Unknown", message->Message);
}

} // namespace

namespace eos
{

void Logging::Initialize()
{
	if (g_loggingInitialized)
		return;

	EOS_EResult callbackResult = EOS_EResult::EOS_UnexpectedError;
	{
		SdkLock lock(GetSdkMutex());
		callbackResult = Api()->Logging_SetCallback(&OnLogMessageReceived);
	}
	if (callbackResult != EOS_EResult::EOS_Success)
	{
		Msg(eDLL_T::ENGINE, "EOS: Failed to register logging callback (%d)\n", static_cast<int>(callbackResult));
		return;
	}

	const EOS_ELogLevel level = DetermineLogLevel();
	EOS_EResult levelResult = EOS_EResult::EOS_UnexpectedError;
	{
		SdkLock lock(GetSdkMutex());
		levelResult = Api()->Logging_SetLogLevel(EOS_ELogCategory::EOS_LC_ALL_CATEGORIES, level);
	}
	if (levelResult != EOS_EResult::EOS_Success)
		Msg(eDLL_T::ENGINE, "EOS: Failed to set log level (%d)\n", static_cast<int>(levelResult));

	g_loggingInitialized = true;
}

void Logging::Shutdown()
{
	if (!g_loggingInitialized)
		return;

	{
		SdkLock lock(GetSdkMutex());
		Api()->Logging_SetCallback(nullptr);
	}
	g_loggingInitialized = false;
}

} // namespace eos
