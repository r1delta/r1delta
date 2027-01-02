//===========================================================================//
//
// Purpose: Entry point of the filesystem tests. Exits nonzero when any
//          check fails.
//
// The library code logs through tier0; the test process has no game console,
// so the log functions print to stderr here.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem_tests.h"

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

void Error(eDLL_T /*context*/, const UINT code, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	Test_PrintLog("[error] ", fmt, args);
	va_end(args);

	if (code)
	{
		fputs("FAILED: fatal Error() reached\n", stderr);
		exit(1);
	}
}

int main()
{
	try
	{
		PackedStore_RunTests();
		AddonListState_RunTests();
		AddonImage_RunTests();
		FileCache_RunTests();
		KvMerge_RunTests();
		R5Provider_RunTests();
	}
	catch (const std::exception& error)
	{
		std::cerr << "FAILED: unexpected exception: " << error.what() << '\n';
		return 1;
	}

	if (s_nFailures)
	{
		std::cerr << s_nFailures << " filesystem test(s) failed\n";
		return 1;
	}

	std::cout << "All filesystem tests passed\n";
	return 0;
}
