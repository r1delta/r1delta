//=============================================================================//
//
// Purpose: Client side of persistent data.
//
// The store is the single source of truth for the player's progression on
// this machine: it is read from 'Saved Games\Respawn\R1Delta\profile\
// persistent_data.txt' (where the original keeps it) once per process and
// written back atomically
// (persistentdata_store.h for the format). Siblings of the file:
//  .tmp         complete new generation of an interrupted replace
//  .bak         previous generation
//  .corrupt     the damaged primary file, kept when recovery replaced it
//  .pre-import  the store before a legacy profile.cfg import
//
// Schema-valid entries are mirrored into userinfo convars '__ <key>', which
// the engine replicates to the server. Entries the active schema rejects
// (data of a mod that is not loaded) stay dormant in the store and file.
//
// The convars carry no FCVAR_ARCHIVE_PLAYERPROFILE: the store is the only
// copy, so the engine's own profile.cfg can never roll the data back.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata_store.h"
#include "windows/userdir.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>

// A regeneration writes xp 0 and then gen + 1 in one batch; an xp fall that is
// not followed by a gen increase within this window is refused.
constexpr double PDATA_REGEN_WINDOW_SECONDS = 2.0;

// Refused server writes logged before the log goes quiet.
constexpr int PDATA_REFUSED_WRITE_LOG_BUDGET = 16;

constexpr double PDATA_SAVE_DEBOUNCE_SECONDS = 1.0;
constexpr double PDATA_SAVE_MAX_DELAY_SECONDS = 5.0;
constexpr double PDATA_SAVE_RETRY_SECONDS = 2.0;

constexpr int PDATA_CONVAR_FLAGS = FCVAR_PERSIST | FCVAR_USERINFO | FCVAR_PRINTABLEONLY;

// Split screen slot the '__ <key>' convars report; no client state uses it,
// so the engine leaves them out of its 255 entry signon list.
constexpr int PDATA_CONVAR_SPLITSCREEN_SLOT = -1;

//-----------------------------------------------------------------------------
// Purpose: a '__ <key>' convar
//-----------------------------------------------------------------------------
class CPersistentConVar : public ConVar
{
public:
	CPersistentConVar(const char* const pszName)
		: ConVar(pszName, "", PDATA_CONVAR_FLAGS, "Persistent data")
	{
	}

	virtual int GetSplitScreenPlayerSlot(void) const override
	{
		return PDATA_CONVAR_SPLITSCREEN_SLOT;
	}
};

struct ClientStore_t
{
	bool m_bLoaded = false;
	bool m_bDisabled = false;
	PersistentDataStore::Entries m_Entries;

	// '__ <key>' -> its convar. Node keys are stable and serve as the
	// convars' names, which the cvar system does not copy.
	std::unordered_map<string, CPersistentConVar*> m_ConVars;

	bool m_bDirty = false;
	double m_flFirstDirtyTime = 0.0;
	double m_flLastChangeTime = 0.0;
	double m_flRetryTime = 0.0;
	bool m_bReportedSaveFailure = false;

	// A server's xp fall waiting for the gen increase of a regeneration.
	std::optional<string> m_HeldXp;
	double m_flHeldXpTime = 0.0;

	std::filesystem::path m_Path;
};

// Intentionally leaked: the final flush runs from atexit.
static ClientStore_t& PData_Store()
{
	static ClientStore_t* const s_pStore = new ClientStore_t();
	return *s_pStore;
}

static bool s_bNoSendConVar = false;

// True while a command the connected server sent runs; the '__' command then
// applies the write through the progression checks.
static bool s_bServerCommand = false;

//-----------------------------------------------------------------------------
// File helpers
//-----------------------------------------------------------------------------
static std::filesystem::path PData_WithSuffix(const std::filesystem::path& path, const wchar_t* const pwszSuffix)
{
	std::filesystem::path result = path;
	result += pwszSuffix;
	return result;
}

static bool PData_ReadWholeFile(const std::filesystem::path& path, string& svContents)
{
	std::error_code error;

	if (!std::filesystem::is_regular_file(path, error) || error)
		return false;

	const uint64 nSize = std::filesystem::file_size(path, error);

	if (error || nSize > PersistentDataStore::MaxFileSize)
		return false;

	ifstream file(path, std::ios::binary);

	if (!file)
		return false;

	svContents.assign(static_cast<size_t>(nSize), '\0');
	return !nSize || static_cast<bool>(file.read(svContents.data(), static_cast<std::streamsize>(nSize)));
}

// Returns ERROR_SUCCESS, or the error of the call that failed.
static DWORD PData_WriteFileDurably(const std::filesystem::path& path, std::string_view svContents)
{
	const HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (hFile == INVALID_HANDLE_VALUE)
		return GetLastError();

	DWORD nWritten = 0;
	const bool bOk = WriteFile(hFile, svContents.data(), static_cast<DWORD>(svContents.size()), &nWritten, nullptr) != FALSE
		&& nWritten == svContents.size()
		&& FlushFileBuffers(hFile) != FALSE;
	const DWORD nError = bOk ? ERROR_SUCCESS : GetLastError();

	CloseHandle(hFile);

	if (!bOk)
		DeleteFileW(path.c_str());

	return bOk ? ERROR_SUCCESS : (nError ? nError : ERROR_WRITE_FAULT);
}

//-----------------------------------------------------------------------------
// Purpose: tells the player that progression is not being saved. A console
//          warning is invisible in game, and everything earned is lost when
//          the game closes. The box runs on its own thread so the match
//          keeps running.
//-----------------------------------------------------------------------------
static void PData_ReportNotSaved(const std::filesystem::path& path, const DWORD nError)
{
	wchar_t szReason[512] = {};

	if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, nError, 0,
			szReason, static_cast<DWORD>(std::size(szReason)), nullptr))
		szReason[0] = L'\0';

	std::wstring wsText = L"R1Delta cannot save your progression.\n\nWriting\n" + path.wstring()
		+ L"\nfailed: " + szReason + L"(error " + std::to_wstring(nError) + L")\n\n"
		L"Your level, loadouts and other progress will be lost when the game closes until "
		L"the folder can be written. If Windows Security \"Controlled folder access\" or another "
		L"antivirus protects it, allow Titanfall.exe. The game keeps retrying.";

	std::thread([wsText = std::move(wsText)]
	{
		MessageBoxW(nullptr, wsText.c_str(), L"R1Delta - progression not saved",
			MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
	}).detach();
}

static bool PData_GetProfileDirectory(std::filesystem::path& directory)
{
	const std::filesystem::path& userDir = UserDir_GetRoot();

	if (userDir.empty())
		return false;

	directory = userDir / L"Respawn" / L"R1Delta" / L"profile";
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: atomically replaces the store file, keeping the previous
//          generation as .bak. A failed replace keeps the complete .tmp.
//-----------------------------------------------------------------------------
static bool PData_SaveNow(const bool bQuiet)
{
	ClientStore_t& store = PData_Store();

	if (!store.m_bLoaded || store.m_bDisabled || store.m_Path.empty())
		return false;

	const string svContents = PersistentDataStore::Serialize(store.m_Entries);
	const std::filesystem::path temporary = PData_WithSuffix(store.m_Path, L".tmp");
	const std::filesystem::path backup = PData_WithSuffix(store.m_Path, L".bak");

	DWORD nError = PData_WriteFileDurably(temporary, svContents);

	if (nError == ERROR_SUCCESS)
	{
		std::error_code status;
		const bool bPrimaryExists = std::filesystem::exists(store.m_Path, status);
		bool bMoved;

		if (status)
			bMoved = false;
		else if (bPrimaryExists)
			bMoved = ReplaceFileW(store.m_Path.c_str(), temporary.c_str(), backup.c_str(), 0, nullptr, nullptr) != FALSE;
		else
			bMoved = MoveFileExW(temporary.c_str(), store.m_Path.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;

		if (!bMoved)
			nError = status ? static_cast<DWORD>(status.value()) : GetLastError();
	}

	if (nError == ERROR_SUCCESS)
	{
		store.m_bDirty = false;
		store.m_bReportedSaveFailure = false;
		return true;
	}

	store.m_flRetryTime = PData_Now() + PDATA_SAVE_RETRY_SECONDS;

	if (!bQuiet && !store.m_bReportedSaveFailure)
	{
		store.m_bReportedSaveFailure = true;
		Warning(eDLL_T::CLIENT, "R1Delta: failed to save persistent data to %s (error %lu); will keep retrying\n",
			store.m_Path.string().c_str(), nError);
		PData_ReportNotSaved(store.m_Path, nError);
	}

	return false;
}

enum class LoadResult_e
{
	Missing,
	Loaded,
	Recovered,
};

//-----------------------------------------------------------------------------
// Purpose: picks the primary file, else the .tmp of an interrupted replace,
//          else the previous generation; if none is intact, salvages the
//          damaged copy with the most entries
//-----------------------------------------------------------------------------
static LoadResult_e PData_LoadStoreFile(const std::filesystem::path& path, PersistentDataStore::Entries& entries, std::filesystem::path& loadedFrom)
{
	const std::filesystem::path candidates[] =
	{
		path, PData_WithSuffix(path, L".tmp"), PData_WithSuffix(path, L".bak"),
	};

	PersistentDataStore::Entries salvage;
	std::filesystem::path salvageFrom;
	bool bAnyPresent = false;

	for (const std::filesystem::path& candidate : candidates)
	{
		string svContents;

		if (!PData_ReadWholeFile(candidate, svContents))
			continue;

		bAnyPresent = true;
		PersistentDataStore::Entries parsed;

		if (PersistentDataStore::Parse(svContents, parsed) == PersistentDataStore::ParseStatus::Valid)
		{
			entries = std::move(parsed);
			loadedFrom = candidate;
			return candidate == path ? LoadResult_e::Loaded : LoadResult_e::Recovered;
		}

		Warning(eDLL_T::CLIENT, "R1Delta: persistent data file %s is damaged (%u entries readable)\n",
			candidate.string().c_str(), static_cast<unsigned>(parsed.size()));

		if (parsed.size() > salvage.size())
		{
			salvage = std::move(parsed);
			salvageFrom = candidate;
		}
	}

	if (!salvage.empty())
	{
		entries = std::move(salvage);
		loadedFrom = salvageFrom;
		return LoadResult_e::Recovered;
	}

	if (bAnyPresent)
		Warning(eDLL_T::CLIENT, "R1Delta: no readable persistent data file found; starting from the legacy profile\n");

	return LoadResult_e::Missing;
}

//-----------------------------------------------------------------------------
// Purpose: creates or updates the '__ <key>' convar of an entry
//-----------------------------------------------------------------------------
static bool PData_SetConVar(const char* const pszKey, const char* const pszValue)
{
	string svName;

	if (!PData_MakeConVarName(pszKey, svName))
		return false;

	ClientStore_t& store = PData_Store();
	auto it = store.m_ConVars.find(svName);

	if (it == store.m_ConVars.end())
	{
		if (g_pCVar->FindCommandBase(svName.c_str()))
		{
			Warning(eDLL_T::CLIENT, "R1Delta: persistent data convar %s collides with an existing command\n", svName.c_str());
			return false;
		}

		it = store.m_ConVars.emplace(std::move(svName), nullptr).first;
		it->second = new CPersistentConVar(it->first.c_str());
	}

	if (strcmp(it->second->GetString(), pszValue) != 0)
		it->second->SetValue(pszValue);

	return true;
}

static bool PData_IsSchemaValidEntry(const string& svKey, const string& svValue)
{
	return PData_IsValidUserInfo(svKey.c_str()) && PData_IsValidUserInfo(svValue.c_str())
		&& PDef_IsValidKeyAndValue(svKey.c_str(), svValue.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: mirrors the store into convars; returns the dormant entry count
//-----------------------------------------------------------------------------
static size_t PData_ApplyStoreToConVars()
{
	size_t nDormant = 0;

	for (const auto& [svKey, svValue] : PData_Store().m_Entries)
	{
		if (!PData_IsSchemaValidEntry(svKey, svValue))
		{
			++nDormant;
			continue;
		}

		PData_SetConVar(svKey.c_str(), svValue.c_str());
	}

	return nDormant;
}

void PData_ClientOnSchemaReloaded()
{
	const ClientStore_t& store = PData_Store();

	if (!store.m_bLoaded || store.m_bDisabled)
		return;

	const size_t nDormant = PData_ApplyStoreToConVars();
	Msg(eDLL_T::CLIENT, "R1Delta: persistent data schema reloaded: %u entries (%u inactive under the current schema)\n",
		static_cast<unsigned>(store.m_Entries.size()), static_cast<unsigned>(nDormant));
}

static void PData_MarkDirty()
{
	ClientStore_t& store = PData_Store();
	const double flNow = PData_Now();

	if (!store.m_bDirty)
		store.m_flFirstDirtyTime = flNow;

	store.m_bDirty = true;
	store.m_flLastChangeTime = flNow;
}

//-----------------------------------------------------------------------------
// Purpose: sets the convar and the store entry; false if the convar could not
//          be set
//-----------------------------------------------------------------------------
static bool PData_ApplyEntry(const char* const pszKey, const char* const pszValue, const bool bNoSend)
{
	const bool bPreviousNoSend = s_bNoSendConVar;

	s_bNoSendConVar = bNoSend;
	const bool bApplied = PData_SetConVar(pszKey, pszValue);
	s_bNoSendConVar = bPreviousNoSend;

	if (!bApplied)
		return false;

	ClientStore_t& store = PData_Store();

	if (!store.m_bDisabled)
	{
		auto [it, bInserted] = store.m_Entries.try_emplace(pszKey, pszValue);

		if (bInserted || it->second != pszValue)
		{
			it->second = pszValue;
			PData_MarkDirty();
		}
	}

	return true;
}

static void PData_WarnRefusedProgression(const char* const pszKey, const char* const pszCurrent, const char* const pszValue)
{
	static int s_nBudget = PDATA_REFUSED_WRITE_LOG_BUDGET;

	if (s_nBudget-- > 0)
	{
		Warning(eDLL_T::CLIENT, "R1Delta: refused a server write that would reset your progression: %s %s -> %s\n",
			pszKey, pszCurrent, pszValue);
	}
}

//-----------------------------------------------------------------------------
// Purpose: applies a write the connected server sent, unless it would undo
//          progression (PersistentDataStore::JudgeServerProgressionWrite)
//-----------------------------------------------------------------------------
static void PData_ApplyServerEntry(const char* const pszKey, const char* const pszValue, const bool bNoSend)
{
	ClientStore_t& store = PData_Store();

	if (store.m_bDisabled)
	{
		PData_ApplyEntry(pszKey, pszValue, bNoSend);
		return;
	}

	const auto current = store.m_Entries.find(pszKey);

	switch (PersistentDataStore::JudgeServerProgressionWrite(store.m_Entries, pszKey, pszValue))
	{
	case PersistentDataStore::ProgressionVerdict::Refuse:
		PData_WarnRefusedProgression(pszKey, current->second.c_str(), pszValue);
		return;
	case PersistentDataStore::ProgressionVerdict::AwaitRegen:
		store.m_HeldXp = pszValue;
		store.m_flHeldXpTime = PData_Now();
		return;
	case PersistentDataStore::ProgressionVerdict::CompletesRegen:
		if (PData_ApplyEntry(pszKey, pszValue, bNoSend) && store.m_HeldXp)
		{
			const string svHeldXp = *store.m_HeldXp;

			store.m_HeldXp.reset();
			PData_ApplyEntry("xp", svHeldXp.c_str(), bNoSend);
		}

		return;
	case PersistentDataStore::ProgressionVerdict::Accept:
		if (strcmp(pszKey, "xp") == 0)
			store.m_HeldXp.reset();

		PData_ApplyEntry(pszKey, pszValue, bNoSend);
		return;
	}
}

//-----------------------------------------------------------------------------
// Purpose: loads the store once per process
//-----------------------------------------------------------------------------
bool PData_ClientEnsureLoaded()
{
	ClientStore_t& store = PData_Store();

	if (store.m_bLoaded)
		return !store.m_bDisabled;

	store.m_bLoaded = true;

	if (IsDedicated())
	{
		store.m_bDisabled = true;
		return false;
	}

	std::filesystem::path directory;

	if (!PData_GetProfileDirectory(directory))
	{
		Warning(eDLL_T::CLIENT, "R1Delta: could not resolve the profile directory; persistent data will not be saved\n");
		store.m_bDisabled = true;
		return false;
	}

	std::error_code error;
	std::filesystem::create_directories(directory, error);
	store.m_Path = directory / L"persistent_data.txt";

	std::filesystem::path loadedFrom;
	const LoadResult_e result = PData_LoadStoreFile(store.m_Path, store.m_Entries, loadedFrom);
	bool bChanged = false;

	if (result == LoadResult_e::Recovered)
	{
		Warning(eDLL_T::CLIENT, "R1Delta: recovered persistent data from %s\n", loadedFrom.string().c_str());

		// Keep whatever is at the primary path for manual recovery.
		if (std::filesystem::exists(store.m_Path, error) && loadedFrom != store.m_Path)
			CopyFileW(store.m_Path.c_str(), PData_WithSuffix(store.m_Path, L".corrupt").c_str(), FALSE);

		bChanged = true;
	}

	// A store written before the former mega weapons got their real names:
	// migrated in memory and written back with the new names. The file as it
	// was stays next to the store as .pre-rename.
	const size_t nRenamed = PersistentDataStore::MigrateRenamedNames(store.m_Entries);

	if (nRenamed)
	{
		CopyFileW(loadedFrom.c_str(), PData_WithSuffix(store.m_Path, L".pre-rename").c_str(), FALSE);
		Msg(eDLL_T::CLIENT, "R1Delta: migrated %u persistent data entries to the current weapon names\n", static_cast<unsigned>(nRenamed));
		bChanged = true;
	}

	// First run after upgrading from a build that kept the data only in
	// profile.cfg: import its '__' lines.
	if (result == LoadResult_e::Missing)
	{
		const std::filesystem::path profile = directory / L"profile.cfg";
		PersistentDataStore::Entries legacy;
		string svProfile;

		if ((PData_ReadWholeFile(profile, svProfile) && PersistentDataStore::ExtractLegacyProfileEntries(svProfile, legacy))
			|| (PData_ReadWholeFile(PData_WithSuffix(profile, L".bak"), svProfile) && PersistentDataStore::ExtractLegacyProfileEntries(svProfile, legacy)))
		{
			PersistentDataStore::MigrateRenamedNames(legacy);
			const size_t nImported = PersistentDataStore::MergeLegacyEntries(store.m_Entries, legacy);

			if (nImported)
			{
				bChanged = true;
				Msg(eDLL_T::CLIENT, "R1Delta: imported %u persistent data entries from profile.cfg\n", static_cast<unsigned>(nImported));
			}
		}
	}

	const size_t nDormant = PData_ApplyStoreToConVars();
	Msg(eDLL_T::CLIENT, "R1Delta: loaded %u persistent data entries (%u inactive under the current schema)\n",
		static_cast<unsigned>(store.m_Entries.size()), static_cast<unsigned>(nDormant));

	std::atexit([] { PData_Flush(true); });

	if (bChanged)
	{
		PData_MarkDirty();
		PData_SaveNow(false);
	}

	return true;
}

void PData_Flush(const bool bQuiet)
{
	const ClientStore_t& store = PData_Store();

	if (store.m_bLoaded && !store.m_bDisabled && store.m_bDirty)
		PData_SaveNow(bQuiet);
}

void PData_ClientRunFrame(const double flNow)
{
	ClientStore_t& store = PData_Store();

	if (store.m_HeldXp && flNow - store.m_flHeldXpTime >= PDATA_REGEN_WINDOW_SECONDS)
	{
		const auto current = store.m_Entries.find("xp");

		PData_WarnRefusedProgression("xp", current != store.m_Entries.end() ? current->second.c_str() : "", store.m_HeldXp->c_str());
		store.m_HeldXp.reset();
	}

	if (!store.m_bDirty || store.m_bDisabled || flNow < store.m_flRetryTime)
		return;

	if (flNow - store.m_flLastChangeTime >= PDATA_SAVE_DEBOUNCE_SECONDS
		|| flNow - store.m_flFirstDirtyTime >= PDATA_SAVE_MAX_DELAY_SECONDS)
	{
		PData_SaveNow(false);
	}
}

bool PData_ClientIsNoSend()
{
	return s_bNoSendConVar;
}

bool PData_ClientSetServerCommand(const bool bServerCommand)
{
	const bool bPrevious = s_bServerCommand;
	s_bServerCommand = bServerCommand;
	return bPrevious;
}

bool PData_ClientSetNoSend(const bool bNoSend)
{
	const bool bPrevious = s_bNoSendConVar;
	s_bNoSendConVar = bNoSend;
	return bPrevious;
}

size_t PData_ClientConVarCount()
{
	const ClientStore_t& store = PData_Store();
	return store.m_bLoaded ? store.m_ConVars.size() : 0;
}

void PData_ClientCollectSignonEntries(std::vector<NET_SetConVar::cvar_t>& entries)
{
	for (const auto& [svName, pVar] : PData_Store().m_ConVars)
	{
		NET_SetConVar::cvar_t entry = {};

		if (strcpy_s(entry.name, svName.c_str()) == 0 && strcpy_s(entry.value, pVar->GetString()) == 0)
			entries.push_back(entry);
	}
}

//-----------------------------------------------------------------------------
// Purpose: '__ <key> <value> [nosend|forcehash]' sets a value, '__ <key>'
//          prints it
//-----------------------------------------------------------------------------
static void PData_SetInfoPersist_f(const CCommand& args)
{
	if (args.ArgC() >= 3)
	{
		const char* pszKey = args.Arg(1);
		const char* pszValue = args.Arg(2);

		if (!PData_IsValidUserInfo(pszKey))
		{
			Warning(eDLL_T::CLIENT, "Invalid user info key %s. Only certain characters are allowed.\n", pszKey);
			return;
		}

		if (!PData_IsValidUserInfo(pszValue))
		{
			Warning(eDLL_T::CLIENT, "Invalid user info value %s. Only certain characters are allowed.\n", pszValue);
			return;
		}

		// The former mp_weapon_mega1..4 names (console, cfg, a server script)
		// become the real weapon names before validation and storage.
		string svRenamedKey;
		string svRenamedValue;

		if (PersistentDataStore::RenameTokens(pszKey, svRenamedKey) && svRenamedKey.size() <= PersistentDataStore::MaxKeySize)
			pszKey = svRenamedKey.c_str();

		if (PersistentDataStore::RenameTokens(pszValue, svRenamedValue) && svRenamedValue.size() <= PersistentDataStore::MaxValueSize)
			pszValue = svRenamedValue.c_str();

		if (!PDef_IsValidKeyAndValue(pszKey, pszValue))
		{
			Warning(eDLL_T::CLIENT, "PData key %s, value %s failed validation.\n", pszKey, pszValue);
			return;
		}

		PData_ClientEnsureLoaded();

		// 'nosend' updates the local value without replicating it right away.
		const bool bNoSend = args.ArgC() >= 4
			&& (strcmp(args.Arg(3), "nosend") == 0 || strcmp(args.Arg(3), "forcehash") == 0);

		if (s_bServerCommand)
			PData_ApplyServerEntry(pszKey, pszValue, bNoSend);
		else
			PData_ApplyEntry(pszKey, pszValue, bNoSend);
	}
	else if (args.ArgC() == 2)
	{
		string svName;
		const ConVar* pVar = PData_MakeConVarName(args.Arg(1), svName) ? g_pCVar->FindVar(svName.c_str()) : nullptr;

		if (!pVar)
			pVar = g_pCVar->FindVar(args.GetCommandString());

		if (pVar)
			ConVar_PrintDescription(pVar);
	}
	else
	{
		Msg(eDLL_T::CLIENT, "Usage: " PERSIST_COMMAND " <key> <value> [nosend]\n");
	}
}

void PData_ClientRegisterCommands()
{
	static ConCommand* const s_pSetInfoPersist = new ConCommand(PERSIST_COMMAND, PData_SetInfoPersist_f, "Set persistent variable", FCVAR_SERVER_CAN_EXECUTE);
	(void)s_pSetInfoPersist;
}

