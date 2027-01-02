//===========================================================================//
//
// Purpose: Entry point of the engine-free game tests (FFA targeting rules,
//          persistent data codec, store and schema). Exits nonzero when any
//          check fails.
//
//===========================================================================//
#include "core/stdafx.h"
#include "game_tests.h"

#include <iostream>

static int s_nFailures = 0;

void Check(bool bCondition, const char* pszName)
{
	if (bCondition)
		return;

	++s_nFailures;
	std::cerr << "FAILED: " << pszName << '\n';
}

static void Test_PrintLog(const char* pszPrefix, const char* pszFormat, va_list args)
{
	fputs(pszPrefix, stderr);
	vfprintf(stderr, pszFormat, args);
}

void Msg(eDLL_T /*context*/, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[msg] ", fmt, args);
	va_end(args);
}

void Warning(eDLL_T /*context*/, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[warning] ", fmt, args);
	va_end(args);
}

void DevMsg(eDLL_T /*context*/, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[devmsg] ", fmt, args);
	va_end(args);
}

void DevWarning(eDLL_T /*context*/, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[devwarning] ", fmt, args);
	va_end(args);
}

int main()
{
	try
	{
		FfaTargeting_RunTests();
		s_nFailures += PData_RunCodecTests();
		s_nFailures += DynamicWeapons_RunManifestTests();
		s_nFailures += Movement_RunTests();
		TitanInsignia_RunTests();
		PhysicsCollisionScale_RunTests();
		PhysicsMindist_RunTests();
		PointContentsCache_RunTests();
		VoicePtt_RunTests();
		VoiceOpus_RunTests();
		s_nFailures += VehicleSoundState_RunTests();
		VehicleViewClamp_RunTests();
		WorldBorder_RunTests();
		MilesBank_RunTests();
		SoundStreamGate_RunTests();
	}
	catch (const std::exception& error)
	{
		std::cerr << "FAILED: unexpected exception: " << error.what() << '\n';
		return 1;
	}

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " game test(s) failed\n";
		return 1;
	}

	std::cout << "All game tests passed\n";
	return 0;
}
