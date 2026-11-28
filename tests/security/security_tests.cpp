//===========================================================================//
//
// Purpose: Entry point of the input hardening tests. Exits nonzero when any
//          check fails.
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "security_tests.h"

#include <fstream>
#include <iostream>
#include <iterator>

static int s_nFailures = 0;
static int s_nChecks = 0;

void Check(bool bCondition, const char* pszName)
{
	++s_nChecks;
	if (bCondition)
		return;

	++s_nFailures;
	std::cerr << "FAILED: " << pszName << '\n';
}

std::vector<uint8> Test_ReadData(const char* pszFileName)
{
	const std::string svPath = std::string(SECURITY_TEST_DATA_DIR) + "/" + pszFileName;
	std::ifstream file(svPath, std::ios::binary);
	if (!file)
		return {};

	return std::vector<uint8>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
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

void Error(eDLL_T /*context*/, const UINT code, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[error] ", fmt, args);
	va_end(args);

	if (code)
	{
		std::cerr << "FAILED: fatal Error() reached\n";
		exit(1);
	}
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

void Warning(const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[warning] ", fmt, args);
	va_end(args);
}

void Error(const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[error] ", fmt, args);
	va_end(args);
	exit(1);
}

struct tm* Plat_localtime(const time_t* timep, struct tm* result)
{
	return localtime_s(result, timep) == 0 ? result : nullptr;
}

int main()
{
	try
	{
		NetFraming_RunTests();
		Lzss_RunTests();
		Connectionless_RunTests();
		Commands_RunTests();
		NetMsg_RunTests();
		AccountHold_RunTests();
		VerifyGuards_RunTests();
	}
	catch (const std::exception& error)
	{
		std::cerr << "FAILED: unexpected exception: " << error.what() << '\n';
		return 1;
	}

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " of " << s_nChecks << " security check(s) failed\n";
		return 1;
	}

	std::cout << "All " << s_nChecks << " security checks passed\n";
	return 0;
}
