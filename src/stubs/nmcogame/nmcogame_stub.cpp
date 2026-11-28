// nmcogame64.dll stand-in for the TFO modules: the Nexon messenger service is never reached.
//
// The TFO launcher, engine, client and materialsystem import the Nexon game
// service DLL, which loads the Nexon messenger client from ProgramData. R1Delta
// has no Nexon backend, so every messenger call reports failure, which the TFO
// callers already handle as "no messenger connection".
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

constexpr BOOL kNexonCallFailed = FALSE;

// NMCO_CallNMFunction(code, request, requestFlags, &response, &responseSize).
extern "C" BOOL __cdecl NMCO_CallNMFunction(unsigned int, const void*, unsigned char, void**, int*)
{
    return kNexonCallFailed;
}

// Only ever given responses that NMCO_CallNMFunction returned, and it returns none.
extern "C" void __cdecl NMCO_MemoryFree(void*)
{
}

extern "C" BOOL __cdecl NMCO_SetLocaleAndRegion(int, int)
{
    return TRUE;
}

extern "C" BOOL __cdecl NMCO_SetPatchOption(int)
{
    return TRUE;
}

extern "C" BOOL __cdecl NMCO_SetVersionFileUrlA(const char*)
{
    return TRUE;
}

extern "C" BOOL __cdecl NMCO_SetVersionFileUrlW(const wchar_t*)
{
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(instance);
    return TRUE;
}
