//=============================================================================//
//
// Purpose: Declarative hook and DLL callback lifecycle.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

void Systems_Init()
{
	// Block CVE-2019-1552 / CVE-2019-5443 via TFO engine.dll's embedded OpenSSL 1.0.2g
	// reading OPENSSL_CONF and loading arbitrary ENGINE dynamic_path DLLs.
	SetEnvironmentVariableW(L"OPENSSL_CONF", nullptr);
	HookSys::Initialize();
}

void Systems_Shutdown()
{
	HookSys::Shutdown();
}
