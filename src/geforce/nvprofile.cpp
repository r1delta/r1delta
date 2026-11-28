//=============================================================================//
//
// Purpose: NVIDIA driver profile registration.
//
// The driver applies a game's profile by executable name, and its existing
// "TitanFall" profile does not list this game's executable. Through the
// driver settings (DRS) interface of nvapi64.dll the executable is added to
// that profile once; adding it again fails harmlessly. The NvAPI entry
// points are reached through nvapi_QueryInterface by their interface ids;
// without nvapi64.dll (no NVIDIA driver) nothing happens.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include <d3d11.h>
#include "thirdparty/nvapi/nvapi.h"

#include <memory>

constexpr uint32 NVAPI_INITIALIZE_ID = 0x0150E828;
constexpr uint32 NVAPI_DRS_CREATESESSION_ID = 0x0694D52E;
constexpr uint32 NVAPI_DRS_DESTROYSESSION_ID = 0xDAD9CFF8;
constexpr uint32 NVAPI_DRS_LOADSETTINGS_ID = 0x375DBD6B;
constexpr uint32 NVAPI_DRS_SAVESETTINGS_ID = 0xFCBC7E14;
constexpr uint32 NVAPI_DRS_FINDPROFILEBYNAME_ID = 0x7E4A9A0B;
constexpr uint32 NVAPI_DRS_CREATEAPPLICATION_ID = 0x4347A9DE;

constexpr wchar_t NVPROFILE_TITANFALL_PROFILE[] = L"TitanFall";


typedef void* (__cdecl* NvApiQueryInterface_t)(uint32 nId);
typedef decltype(&NvAPI_Initialize) NvApiInitialize_t;
typedef decltype(&NvAPI_DRS_CreateSession) NvDrsCreateSession_t;
typedef decltype(&NvAPI_DRS_DestroySession) NvDrsDestroySession_t;
typedef decltype(&NvAPI_DRS_LoadSettings) NvDrsLoadSettings_t;
typedef decltype(&NvAPI_DRS_SaveSettings) NvDrsSaveSettings_t;
typedef decltype(&NvAPI_DRS_FindProfileByName) NvDrsFindProfileByName_t;
typedef decltype(&NvAPI_DRS_CreateApplication) NvDrsCreateApplication_t;

//-----------------------------------------------------------------------------
// Purpose: file name of the game executable, the name the driver matches on
//-----------------------------------------------------------------------------
static bool NvProfile_GetExecutableName(NvAPI_UnicodeString& szName)
{
	wchar_t szPath[MAX_PATH];
	const DWORD nLength = GetModuleFileNameW(nullptr, szPath, MAX_PATH);

	if (nLength == 0 || nLength >= MAX_PATH)
		return false;

	const wchar_t* const pszSlash = wcsrchr(szPath, L'\\');
	static_assert(sizeof(NvU16) == sizeof(wchar_t));
	return wcscpy_s(reinterpret_cast<wchar_t*>(szName), NVAPI_UNICODE_STRING_MAX, pszSlash ? pszSlash + 1 : szPath) == 0;
}

//-----------------------------------------------------------------------------
// Purpose: adds the executable to the "TitanFall" profile; host init, client
//-----------------------------------------------------------------------------
static void NvProfile_Register()
{
	const HMODULE hNvApi = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

	// Not an NVIDIA system. The module stays loaded: Reflex shares it.
	if (!hNvApi)
		return;

	const NvApiQueryInterface_t pfnQueryInterface = reinterpret_cast<NvApiQueryInterface_t>(GetProcAddress(hNvApi, "nvapi_QueryInterface"));

	if (!pfnQueryInterface)
		return;

	const NvApiInitialize_t pfnInitialize = reinterpret_cast<NvApiInitialize_t>(pfnQueryInterface(NVAPI_INITIALIZE_ID));
	const NvDrsCreateSession_t pfnCreateSession = reinterpret_cast<NvDrsCreateSession_t>(pfnQueryInterface(NVAPI_DRS_CREATESESSION_ID));
	const NvDrsDestroySession_t pfnDestroySession = reinterpret_cast<NvDrsDestroySession_t>(pfnQueryInterface(NVAPI_DRS_DESTROYSESSION_ID));
	const NvDrsLoadSettings_t pfnLoadSettings = reinterpret_cast<NvDrsLoadSettings_t>(pfnQueryInterface(NVAPI_DRS_LOADSETTINGS_ID));
	const NvDrsSaveSettings_t pfnSaveSettings = reinterpret_cast<NvDrsSaveSettings_t>(pfnQueryInterface(NVAPI_DRS_SAVESETTINGS_ID));
	const NvDrsFindProfileByName_t pfnFindProfileByName = reinterpret_cast<NvDrsFindProfileByName_t>(pfnQueryInterface(NVAPI_DRS_FINDPROFILEBYNAME_ID));
	const NvDrsCreateApplication_t pfnCreateApplication = reinterpret_cast<NvDrsCreateApplication_t>(pfnQueryInterface(NVAPI_DRS_CREATEAPPLICATION_ID));

	if (!pfnInitialize || !pfnCreateSession || !pfnDestroySession || !pfnLoadSettings
		|| !pfnSaveSettings || !pfnFindProfileByName || !pfnCreateApplication)
	{
		return;
	}

	int nResult = pfnInitialize();

	if (nResult != NVAPI_OK)
	{
		Msg(eDLL_T::CLIENT, "NVAPI: nvapi_initialize fail 0x%X (%d)\n", nResult, nResult);
		return;
	}

	NvDRSSessionHandle hSession = nullptr;
	nResult = pfnCreateSession(&hSession);

	if (nResult != NVAPI_OK)
	{
		Msg(eDLL_T::CLIENT, "NVAPI: nvapi_get_session fail 0x%X (%d)\n", nResult, nResult);
		return;
	}

	pfnLoadSettings(hSession);

	NvDRSProfileHandle hProfile = nullptr;
	NvAPI_UnicodeString profileName = {};
	memcpy(profileName, NVPROFILE_TITANFALL_PROFILE, sizeof(NVPROFILE_TITANFALL_PROFILE));
	nResult = pfnFindProfileByName(hSession, profileName, &hProfile);

	if (nResult != NVAPI_OK)
	{
		Msg(eDLL_T::CLIENT, "NVAPI: nvapi_profile_by_name fail 0x%X (%d)\n", nResult, nResult);
		pfnDestroySession(hSession);
		return;
	}

	// Large; not on the main thread's stack.
	std::unique_ptr<NVDRS_APPLICATION> pApplication = std::make_unique<NVDRS_APPLICATION>();
	*pApplication = {};
	pApplication->version = NVDRS_APPLICATION_VER;

	if (!NvProfile_GetExecutableName(pApplication->appName))
	{
		Msg(eDLL_T::CLIENT, "NVAPI: executable name unavailable (error %lu)\n", GetLastError());
		pfnDestroySession(hSession);
		return;
	}

	wcscpy_s(reinterpret_cast<wchar_t*>(pApplication->userFriendlyName), NVAPI_UNICODE_STRING_MAX,
		reinterpret_cast<const wchar_t*>(pApplication->appName));

	// Fails when the executable is already in the profile (an earlier run
	// added it); nothing to save then.
	if (pfnCreateApplication(hSession, hProfile, pApplication.get()) == NVAPI_OK)
	{
		nResult = pfnSaveSettings(hSession);

		if (nResult != NVAPI_OK)
			Msg(eDLL_T::CLIENT, "NVAPI: nvapi_save_settings fail 0x%X (%d)\n", nResult, nResult);
	}

	pfnDestroySession(hSession);
}

///////////////////////////////////////////////////////////////////////////////

ON_DLL_LOAD_CLIENT("engine.dll", VNvProfilePatches, [](CModule&)
{
	// Client only, as the original; runs after Host_Init, never under the
	// loader lock.
	Host_AddInitCallback(&NvProfile_Register);
});
