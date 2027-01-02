//=============================================================================//
//
// Purpose: weapon manifest, roster tokens and the roster connect gate (see
//          dynamic_weapons.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/addons.h"
#include "filesystem/filecache.h"
#include "filesystem/vpkmount.h"
#include "tier1/convar.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/dynamic_weapons_manifest.h"

#include <algorithm>
#include <cctype>
#include <mutex>

constexpr char WEAPON_MANIFEST_PATH[] = "scripts/weapon_manifest.txt";
constexpr char WEAPON_ROSTER_NONE[] = "none";
// A client whose manifest cannot be used publishes this; no server matches it.
constexpr char WEAPON_ROSTER_INVALID[] = "invalid";
constexpr int64 WEAPON_MANIFEST_MAX_SIZE = 1024 * 1024;

// Where a weapon class definition may be, as the engine's own loader looks.
constexpr const char* WEAPON_DEFINITION_DIRECTORIES[] = { "scripts/weapons/", "scripts/" };
constexpr const char* WEAPON_DEFINITION_EXTENSIONS[] = { ".txt", ".ctx" };

static ConVar delta_weapon_roster("delta_weapon_roster", WEAPON_ROSTER_NONE, FCVAR_USERINFO | FCVAR_DONTRECORD | FCVAR_RELEASE,
	"Weapon roster of this machine (scripts/weapon_manifest.txt): none, or <count>:<hash>. Sent to servers; set by the game.");
static ConVar delta_weapon_roster_check("delta_weapon_roster_check", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server: refuse clients whose weapon roster differs from this server's (0 = accept; class IDs then desync, for debugging only).");

static std::mutex s_RosterMutex;
static DynamicWeaponsRoster_t s_ServerRoster;
static DynamicWeaponsClientPrepareFn_t s_pfnClientPrepare = nullptr;

bool DynamicWeapons_FileSystemReady()
{
	return g_pFullFileSystem != nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: reads a whole file of the GAME path; false when it cannot be read
//-----------------------------------------------------------------------------
static bool DynamicWeapons_ReadGameFile(const char* pszPath, std::string& svText)
{
	IFileHandle* const pFile = g_pFullFileSystem->OpenEx(pszPath, "rb", 0, "GAME", nullptr);

	if (!pFile)
		return false;

	const int64 nSize = pFile->Size();
	bool bRead = nSize >= 0 && nSize <= WEAPON_MANIFEST_MAX_SIZE;

	if (bRead)
	{
		svText.resize(static_cast<size_t>(nSize));
		bRead = nSize == 0 || pFile->Read(svText.data(), nSize, nSize) == nSize;
	}

	g_pFullFileSystem->Close(pFile);
	return bRead;
}

static bool DynamicWeapons_DefinitionExists(const std::string& svName)
{
	for (const char* const pszDirectory : WEAPON_DEFINITION_DIRECTORIES)
	{
		for (const char* const pszExtension : WEAPON_DEFINITION_EXTENSIONS)
		{
			const std::string svPath = pszDirectory + svName + pszExtension;

			if (g_pFullFileSystem->FileExists(svPath.c_str(), "GAME"))
				return true;
		}
	}

	return false;
}

bool DynamicWeapons_ReadRoster(DynamicWeaponsRoster_t& roster, std::string& svError)
{
	roster = DynamicWeaponsRoster_t();

	if (!g_pFullFileSystem)
	{
		svError = "the game filesystem is not available";
		return false;
	}

	if (!g_pFullFileSystem->FileExists(WEAPON_MANIFEST_PATH, "GAME"))
		return true;

	std::string svText;

	if (!DynamicWeapons_ReadGameFile(WEAPON_MANIFEST_PATH, svText))
	{
		svError = std::string(WEAPON_MANIFEST_PATH) + " exists but cannot be read";
		return false;
	}

	DynamicWeaponsManifest::ParseResult parsed = DynamicWeaponsManifest::Parse(svText);

	if (!parsed.ok)
	{
		svError = std::string(WEAPON_MANIFEST_PATH) + " rejected: " + parsed.error;
		return false;
	}

	for (const std::string& svName : parsed.names)
	{
		if (!DynamicWeapons_DefinitionExists(svName))
		{
			svError = std::string(WEAPON_MANIFEST_PATH) + " names " + svName + ", which has no scripts/weapons/" + svName + ".txt";
			return false;
		}
	}

	roster.m_bPresent = true;
	roster.m_Names = std::move(parsed.names);
	roster.m_Token = DynamicWeaponsManifest::MakeRosterToken(roster.m_Names);
	return true;
}

DynamicWeaponsRoster_t DynamicWeapons_ReadStartupRoster(const char* pszSide)
{
	DynamicWeaponsRoster_t roster;
	std::string svError;

	if (!g_pFullFileSystem)
		DynamicWeapons_Fatal("the game filesystem is not available when the %s publishes its classes", pszSide);

	if (!DynamicWeapons_ReadRoster(roster, svError))
		DynamicWeapons_Fatal("%s", svError.c_str());

	if (roster.m_bPresent)
		Msg(eDLL_T::COMMON, "R1Delta dynamic weapons: %s read %s: %zu classes (%s)\n", pszSide, WEAPON_MANIFEST_PATH, roster.m_Names.size(), roster.m_Token.c_str());
	else
		Msg(eDLL_T::COMMON, "R1Delta dynamic weapons: %s found no %s; the stock weapon classes only\n", pszSide, WEAPON_MANIFEST_PATH);

	return roster;
}

std::vector<std::string> DynamicWeapons_NetworkOrder(const std::vector<std::string>& names)
{
	return DynamicWeaponsManifest::NetworkOrder(names, g_DynamicWeaponsStockNames, DYNAMIC_WEAPONS_STOCK_COUNT);
}

void DynamicWeapons_SetServerRoster(const DynamicWeaponsRoster_t& roster)
{
	std::lock_guard<std::mutex> lock(s_RosterMutex);
	s_ServerRoster = roster;
}

bool DynamicWeapons_IsServerClassEnabled(const char* pszName)
{
	std::lock_guard<std::mutex> lock(s_RosterMutex);
	return std::binary_search(s_ServerRoster.m_Names.begin(), s_ServerRoster.m_Names.end(), pszName,
		[](const auto& left, const auto& right) { return std::string_view(left) < std::string_view(right); });
}

void DynamicWeapons_SetClientPrepare(const DynamicWeaponsClientPrepareFn_t pfnPrepare)
{
	s_pfnClientPrepare = pfnPrepare;
}

void DynamicWeapons_PublishRosterToken()
{
	if (!ConVar_IsRegistered() || !g_pFullFileSystem)
		return;

	DynamicWeaponsRoster_t roster;
	std::string svError;
	std::string svToken;

	if (!DynamicWeapons_ReadRoster(roster, svError) || (s_pfnClientPrepare && !s_pfnClientPrepare(roster, svError)))
	{
		// Servers refuse this token, so the client never joins a game with classes it lacks.
		Warning(eDLL_T::CLIENT, "R1Delta dynamic weapons: %s; servers that register custom weapons will refuse this client\n", svError.c_str());
		svToken = WEAPON_ROSTER_INVALID;
	}
	else
	{
		svToken = roster.m_Token;
	}

	if (svToken != delta_weapon_roster.GetString())
	{
		Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: client roster %s\n", svToken.c_str());
		delta_weapon_roster.SetValue(svToken.c_str());
	}
}

bool DynamicWeapons_CheckConnect(const char* pszClientToken, char* pszReject, const int nRejectLength)
{
	if (!delta_weapon_roster_check.GetBool())
		return true;

	std::string svServer;
	{
		std::lock_guard<std::mutex> lock(s_RosterMutex);
		svServer = s_ServerRoster.m_Token;
	}

	const std::string svClient = pszClientToken && *pszClientToken ? pszClientToken : WEAPON_ROSTER_NONE;

	if (svClient == svServer)
		return true;

	// The tokens are in a fixed, short form the client can parse to find the
	// addon whose manifest blocks the join (DynamicWeapons_ClientRecoverFromReject).
	snprintf(pszReject, nRejectLength,
		"Weapon roster mismatch: server=%s client=%s. Install the same mods / weapon_manifest.txt as the server.",
		svServer.c_str(), svClient.c_str());
	return false;
}


static std::string DynamicWeapons_ClientRosterToken()
{
	DynamicWeaponsRoster_t roster;
	std::string svError;

	if (!DynamicWeapons_ReadRoster(roster, svError))
		return WEAPON_ROSTER_INVALID;

	return roster.m_Token;
}

static bool DynamicWeapons_AddonManifestToken(const AddonInfo_t& addon, std::string& svTokenOut)
{
	uint64 nSize = 0;
	int64 nStamp = 0;
	if (!Addons_StatFile(addon.m_Name.c_str(), WEAPON_MANIFEST_PATH, nSize, nStamp))
		return false;

	// A 0-byte manifest overrides lower-priority manifests with an empty roster ("none").
	if (nSize == 0)
	{
		svTokenOut = WEAPON_ROSTER_NONE;
		return true;
	}

	vector<uint8> vecData;
	if (nSize > static_cast<uint64>(WEAPON_MANIFEST_MAX_SIZE)
		|| !Addons_ReadFile(addon.m_Name.c_str(), WEAPON_MANIFEST_PATH, static_cast<size_t>(WEAPON_MANIFEST_MAX_SIZE), vecData))
	{
		svTokenOut = WEAPON_ROSTER_INVALID;
		return true;
	}

	const std::string svText(reinterpret_cast<const char*>(vecData.data()), vecData.size());
	const DynamicWeaponsManifest::ParseResult parsed = DynamicWeaponsManifest::Parse(svText);
	if (!parsed.ok)
	{
		svTokenOut = WEAPON_ROSTER_INVALID;
		return true;
	}

	svTokenOut = DynamicWeaponsManifest::MakeRosterToken(parsed.names);
	return true;
}

static std::string DynamicWeapons_ParseManifestBufferToken(const std::string& svText)
{
	if (svText.empty())
		return WEAPON_ROSTER_NONE;

	const DynamicWeaponsManifest::ParseResult parsed = DynamicWeaponsManifest::Parse(svText);
	if (!parsed.ok)
		return WEAPON_ROSTER_INVALID;

	return DynamicWeaponsManifest::MakeRosterToken(parsed.names);
}

static std::string DynamicWeapons_BaseManifestToken()
{
	char szBasePath[MODFILE_MAX_PATH];
	if (ModFileCache().Resolve("scripts\\weapon_manifest.txt", szBasePath, sizeof(szBasePath), ModFileScope_t::BASE))
	{
		std::ifstream file(std::filesystem::path(reinterpret_cast<const char8_t*>(szBasePath)), std::ios::binary | std::ios::ate);
		if (file)
		{
			const std::streamoff nSize = file.tellg();
			if (nSize < 0 || nSize > static_cast<std::streamoff>(WEAPON_MANIFEST_MAX_SIZE))
				return WEAPON_ROSTER_INVALID;
			if (nSize == 0)
				return WEAPON_ROSTER_NONE;

			std::string svText(static_cast<size_t>(nSize), '\0');
			file.seekg(0, std::ios::beg);
			if (!file.read(svText.data(), nSize))
				return WEAPON_ROSTER_INVALID;

			return DynamicWeapons_ParseManifestBufferToken(svText);
		}
	}

	const std::unique_ptr<CPackedStoreFile> pBase = VPKMount_OpenBaseFile(WEAPON_MANIFEST_PATH);
	if (!pBase)
		return WEAPON_ROSTER_NONE;

	const int64 nSize = pBase->Size();
	if (nSize < 0 || nSize > WEAPON_MANIFEST_MAX_SIZE)
		return WEAPON_ROSTER_INVALID;
	if (nSize == 0)
		return WEAPON_ROSTER_NONE;

	std::string svText(static_cast<size_t>(nSize), '\0');
	if (pBase->Read(svText.data(), nSize) != nSize)
		return WEAPON_ROSTER_INVALID;

	return DynamicWeapons_ParseManifestBufferToken(svText);
}

//-----------------------------------------------------------------------------
// Purpose: resolves enabled addon manifests in memory (matching loose-over-VPK
//          precedence and handling 0-byte manifests) and disables only the
//          minimal prefix of conflicting addons, calling Addons_Apply() once.
//-----------------------------------------------------------------------------
bool DynamicWeapons_ClientRecoverFromReject(const char* const pszRejectReason, bool& bChanged, std::string& svExplanation)
{
	bChanged = false;
	svExplanation.clear();

	DynamicWeaponsManifest::RejectTokens rejectTokens;
	if (!DynamicWeaponsManifest::ParseRejectReason(pszRejectReason, rejectTokens))
		return false;

	const std::string& svServerToken = rejectTokens.serverToken;
	if (DynamicWeapons_ClientRosterToken() == svServerToken)
		return false;

	vector<AddonInfo_t> vecAddons;
	if (!Addons_GetList(vecAddons))
		return false;

	// Match FileSystem_ResolveReadCandidate precedence: all enabled loose addon
	// directories in addonlist.txt order take priority over enabled VPK addon archives.
	vector<std::string> vecCandidateNames;
	vector<std::string> vecCandidateTokens;
	for (const bool bArchivesPass : { false, true })
	{
		for (const AddonInfo_t& addon : vecAddons)
		{
			if (!addon.m_bEnabled || addon.m_bIsArchive != bArchivesPass)
				continue;

			std::string svToken;
			if (DynamicWeapons_AddonManifestToken(addon, svToken))
			{
				vecCandidateNames.push_back(addon.m_Name);
				vecCandidateTokens.push_back(std::move(svToken));
			}
		}
	}

	// Determine in memory the shortest prefix [0..nDisableCount) whose removal
	// exposes a manifest matching svServerToken (including the real base game
	// manifest under r1delta/scripts/weapon_manifest.txt or base VPKs).
	const std::string svBaseToken = DynamicWeapons_BaseManifestToken();
	size_t nDisableCount = 0;
	if (!DynamicWeaponsManifest::PlanMinimalDisableCount(vecCandidateTokens, svBaseToken, svServerToken, nDisableCount))
		return false;

	vector<std::string> vecDisabled;
	vecDisabled.reserve(nDisableCount);

	for (size_t i = 0; i < nDisableCount; ++i)
	{
		if (Addons_SetEnabled(vecCandidateNames[i].c_str(), false))
			vecDisabled.push_back(vecCandidateNames[i]);
	}

	if (vecDisabled.empty())
		return false;

	// Apply once after all conflicting addons are toggled off, then verify the
	// effective roster (including definition existence / any base fallback).
	Addons_Apply();

	if (DynamicWeapons_ClientRosterToken() != svServerToken)
	{
		for (auto it = vecDisabled.rbegin(); it != vecDisabled.rend(); ++it)
			Addons_SetEnabled(it->c_str(), true);
		Addons_Apply();
		DynamicWeapons_PublishRosterToken();
		return false;
	}

	DynamicWeapons_PublishRosterToken();
	Addons_RequestScriptReload();

	bChanged = true;
	svExplanation = "Disabled incompatible mod";

	if (vecDisabled.size() != 1)
		svExplanation += "s";

	svExplanation += ": ";
	for (size_t i = 0; i < vecDisabled.size(); ++i)
	{
		if (i)
			svExplanation += ", ";

		svExplanation += vecDisabled[i];
	}

	svExplanation += ". Reconnecting to the server...";
	Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: %s\n", svExplanation.c_str());
	return true;
}
