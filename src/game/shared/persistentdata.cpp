//=============================================================================//
//
// Purpose: Persistent data: schema loading, shared helpers and lifecycle.
//
// Ownership model
//  - The CLIENT owns a player's data. It keeps every value in its store
//    (persistentdata_client.cpp), mirrors schema-valid entries into userinfo
//    convars '__ <key>' and saves the store to its own file.
//  - SERVERS never store pdata on disk. They read what the client replicated
//    and write by sending the client '__ "<key>" "<value>"'; every write stays
//    pending until the client echoes it (persistentdata_state.h).
//  - Keys and values are checked against 'scripts/vscripts/_pdef.nut' on
//    both sides.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "filesystem/basefilesystem.h"
#include "vscript/vscript.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/persistentdata_schema.h"
#include "game/shared/persistentdata_server.h"
#include "game/shared/persistentdata_store.h"
#include "game/shared/script_sync_parity.h"
#include "game/shared/sound_script_check.h"
#include "game/shared/vscript_shared.h"

#include <chrono>
#include <filesystem>

#include <fstream>
constexpr char PDATA_SCHEMA_PATH[] = GAME_SCRIPT_PATH "_pdef.nut";

// Largest schema script read.
constexpr int64 PDATA_SCHEMA_MAX_SIZE = 16 * 1024 * 1024;

static std::once_flag s_SchemaOnce;
static std::unique_ptr<CPersistentDataSchema> s_pSchema;

//-----------------------------------------------------------------------------
// Purpose: reads the schema through the game filesystem, so mods and addons
//          can replace it
//-----------------------------------------------------------------------------
static bool PDef_ReadFromGameFileSystem(string& svText)
{
	IFileSystem* const pFileSystem = g_pFullFileSystem;

	if (!pFileSystem)
		return false;

	IFileHandle* const pFile = pFileSystem->OpenEx(PDATA_SCHEMA_PATH, "rb", 0, "GAME", nullptr);

	if (!pFile)
		return false;

	const int64 nSize = pFile->Size();
	bool bRead = false;

	if (nSize > 0 && nSize <= PDATA_SCHEMA_MAX_SIZE)
	{
		svText.resize(static_cast<size_t>(nSize));
		bRead = pFile->Read(svText.data(), nSize, nSize) == nSize;
	}

	pFileSystem->Close(pFile);
	return bRead;
}

//-----------------------------------------------------------------------------
// Purpose: reads the schema text: the game filesystem first, else the mod
//          directory next to the executable
// Output : false with 'svError' set when neither holds a usable file
//-----------------------------------------------------------------------------
static bool PDef_ReadSchemaText(string& svText, string& svError)
{
	if (PDef_ReadFromGameFileSystem(svText))
		return true;

	Msg(eDLL_T::COMMON, "No modded _pdef.nut found in GameFS, falling back to r1delta path.\n");

	wchar_t szExe[MAX_PATH];
	const DWORD nLength = GetModuleFileNameW(nullptr, szExe, MAX_PATH);
	const std::filesystem::path schemaPath = std::filesystem::path(std::wstring(szExe, nLength)).parent_path()
		/ SDK_MOD_DIR / "scripts" / "vscripts" / "_pdef.nut";

	std::error_code error;
	const uint64 nSize = std::filesystem::file_size(schemaPath, error);

	if (error || !nSize || nSize > static_cast<uint64>(PDATA_SCHEMA_MAX_SIZE))
	{
		svError = "Could not find _pdef.nut. Expected location: " + schemaPath.string();
		return false;
	}

	svText.resize(static_cast<size_t>(nSize));
	ifstream stream(schemaPath, std::ios::binary);

	if (!stream.read(svText.data(), static_cast<std::streamsize>(svText.size())))
	{
		svError = "Could not open " + schemaPath.string();
		return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: loads the schema; fatal when none can be found
//-----------------------------------------------------------------------------
static void PDef_Load()
{
	string svText;
	string svError;

	if (!PDef_ReadSchemaText(svText, svError))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "FATAL: %s\n", svError.c_str());
		return;
	}

	try
	{
		s_pSchema = std::make_unique<CPersistentDataSchema>(CPersistentDataSchema::Parse(svText));
	}
	catch (const std::exception& e)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "FATAL: Failed to initialize PData validator: %s\n", e.what());
	}
}

//-----------------------------------------------------------------------------
// Purpose: parses the schema again after the addon set changed. A schema that
//          cannot be read or parsed leaves the active one in place. Main
//          thread only, like every reader of the schema.
// Output : true when the active schema was replaced
//-----------------------------------------------------------------------------
bool PDef_Reload()
{
	// Never used yet: the first use reads whatever the filesystem holds then.
	if (!s_pSchema)
		return false;

	string svText;
	string svError;

	if (!PDef_ReadSchemaText(svText, svError))
	{
		Warning(eDLL_T::COMMON, "R1Delta: persistent data schema not reloaded: %s\n", svError.c_str());
		return false;
	}

	try
	{
		s_pSchema = std::make_unique<CPersistentDataSchema>(CPersistentDataSchema::Parse(svText));
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::COMMON, "R1Delta: persistent data schema not reloaded: %s\n", e.what());
		return false;
	}

	return true;
}

static const CPersistentDataSchema& PDef_Get()
{
	std::call_once(s_SchemaOnce, PDef_Load);
	return *s_pSchema;
}

bool PDef_IsValidKeyAndValue(const char* const pszKey, const char* const pszValue)
{
	return PDef_Get().IsValid(pszKey, pszValue);
}

bool PDef_ValidateKeyIndices(const char* const pszKey)
{
	string svIndex;
	string svArray;

	if (PDef_Get().ValidateArrayIndices(pszKey, &svIndex, &svArray))
		return true;

	if (!svArray.empty())
		Warning(eDLL_T::COMMON, "PDef::ValidateKeyIndices: out of bound pdata array index %s for %s!\n", svIndex.c_str(), svArray.c_str());

	return false;
}

//-----------------------------------------------------------------------------
// Shared helpers
//-----------------------------------------------------------------------------
bool PData_IsValidUserInfo(const char* const pszValue)
{
	return pszValue && PersistentDataStore::IsSafeToken(pszValue, PDATA_MAX_TOKEN_LENGTH);
}

bool PData_IsPersistentConVarName(const char* const pszName)
{
	return pszName && strncmp(pszName, PDATA_CONVAR_PREFIX, PDATA_CONVAR_PREFIX_LENGTH) == 0;
}

bool PData_MakeConVarName(const char* const pszKey, string& svName)
{
	const size_t nKeyLength = strlen(pszKey);

	if (!nKeyLength || PDATA_CONVAR_PREFIX_LENGTH + nKeyLength > PDATA_MAX_TOKEN_LENGTH)
		return false;

	svName.assign(PDATA_CONVAR_PREFIX);
	svName.append(pszKey, nKeyLength);
	return true;
}

double PData_Now()
{
	using namespace std::chrono;
	return duration<double>(steady_clock::now().time_since_epoch()).count();
}

//-----------------------------------------------------------------------------
// Lifecycle
//-----------------------------------------------------------------------------
static void PData_RegisterServerScript(CSquirrelVM* const s)
{
	PData_RegisterServerNatives(s);
	ScriptSyncParity_RegisterServerNatives(s);
}

static void PData_RegisterClientScript(CSquirrelVM* const s)
{
	PData_RegisterClientNatives(s);
	ScriptSyncParity_RegisterClientNatives(s);
}

static void PData_RegisterUIScript(CSquirrelVM* const s)
{
	PData_RegisterClientNatives(s);
}

static void PData_OnHostInit()
{
	if (IsDedicated())
		return;

	PData_ClientRegisterCommands();
	SoundScriptCheck_RegisterClient();
	ScriptSyncParity_RegisterClient();
	PData_ClientEnsureLoaded();
}

static void PData_OnHostShutdown()
{
	PData_Flush(false);
}

//-----------------------------------------------------------------------------
// Purpose: registers the callbacks; runs when engine.dll is mapped, so it
//          must not call into any game module
//-----------------------------------------------------------------------------
void PData_Init()
{
	Host_AddInitCallback(&PData_OnHostInit);
	Host_AddFrameCallback(&PData_RunFrame);
	Host_AddShutdownCallback(&PData_OnHostShutdown);

	Script_AddRegisterCallback(SQCONTEXT::SERVER, &PData_RegisterServerScript);
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &PData_RegisterClientScript);
	Script_AddRegisterCallback(SQCONTEXT::UI, &PData_RegisterUIScript);
}

void PData_RunFrame(double /*flRealTime*/)
{
	const double flNow = PData_Now();

	PData_ServerRunFrame(flNow);

	if (!IsDedicated())
		PData_ClientRunFrame(flNow);
}
