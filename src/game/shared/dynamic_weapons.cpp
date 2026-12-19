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

//-----------------------------------------------------------------------------
// Purpose: reads the roster token after 'pszKey' ("server=" or "client=") in a
//          rejection reason
//-----------------------------------------------------------------------------
static bool DynamicWeapons_ReadRejectToken(const char* const pszReason, const char* const pszKey, std::string& svToken)
{
	const char* const pszFound = strstr(pszReason, pszKey);
	if (!pszFound)
		return false;

	const char* pszToken = pszFound + strlen(pszKey);
	const char* pszEnd = pszToken;

	while (*pszEnd)
	{
		const unsigned char c = static_cast<unsigned char>(*pszEnd);
		if (!std::isalnum(c) && c != ':' && c != '_')
			break;
		++pszEnd;
	}

	if (pszEnd == pszToken)
		return false;

	svToken.assign(pszToken, pszEnd);
	return true;
}

static std::string DynamicWeapons_ClientRosterToken()
{
	DynamicWeaponsRoster_t roster;
	std::string svError;

	if (!DynamicWeapons_ReadRoster(roster, svError))
		return WEAPON_ROSTER_INVALID;

	return roster.m_Token;
}

static bool DynamicWeapons_AddonHasManifest(const AddonInfo_t& addon)
{
	uint64 nSize = 0;
	int64 nStamp = 0;
	return Addons_StatFile(addon.m_Name.c_str(), WEAPON_MANIFEST_PATH, nSize, nStamp);
}

//-----------------------------------------------------------------------------
// Purpose: disables only the enabled addons whose manifest keeps the local
//          roster from the server's, retrying the manifest resolution after
//          each change so compatible addons stay enabled
//-----------------------------------------------------------------------------
bool DynamicWeapons_ClientRecoverFromReject(const char* const pszRejectReason, bool& bChanged, std::string& svExplanation)
{
	bChanged = false;
	svExplanation.clear();

	if (!pszRejectReason || !strstr(pszRejectReason, "Weapon roster mismatch"))
		return false;

	std::string svServerToken;
	std::string svClientToken;

	if (!DynamicWeapons_ReadRejectToken(pszRejectReason, "server=", svServerToken)
		|| svServerToken == WEAPON_ROSTER_INVALID
		|| !DynamicWeapons_ReadRejectToken(pszRejectReason, "client=", svClientToken))
	{
		return false;
	}

	vector<AddonInfo_t> vecAddons;
	if (!Addons_GetList(vecAddons))
		return false;

	// Only addons that supply scripts/weapon_manifest.txt can change the
	// roster token by being disabled.
	vector<std::string> vecCandidates;
	for (const AddonInfo_t& addon : vecAddons)
	{
		if (addon.m_bEnabled && DynamicWeapons_AddonHasManifest(addon))
			vecCandidates.push_back(addon.m_Name);
	}

	if (vecCandidates.empty() || DynamicWeapons_ClientRosterToken() == svServerToken)
		return false;

	vector<std::string> vecDisabled;

	const auto Restore = [&vecDisabled]()
	{
		for (auto it = vecDisabled.rbegin(); it != vecDisabled.rend(); ++it)
			Addons_SetEnabled(it->c_str(), true);

		if (!vecDisabled.empty())
			Addons_Apply();

		vecDisabled.clear();
		DynamicWeapons_PublishRosterToken();
	};

	bool bMatched = DynamicWeapons_ClientRosterToken() == svServerToken;

	// The first enabled addon with a manifest wins. Disable manifest providers
	// in load order until the effective manifest matches the server; stop at
	// the first match so lower priority compatible addons stay enabled, and
	// never touch addons that ship no manifest.
	for (const std::string& svCandidate : vecCandidates)
	{
		if (bMatched)
			break;

		if (!Addons_SetEnabled(svCandidate.c_str(), false))
			continue;

		Addons_Apply();
		vecDisabled.push_back(svCandidate);
		bMatched = DynamicWeapons_ClientRosterToken() == svServerToken;
	}

	if (!bMatched)
	{
		Restore();
		return false;
	}

	DynamicWeapons_PublishRosterToken();

	bChanged = !vecDisabled.empty();
	svExplanation = "Disabled incompatible mod";

	if (vecDisabled.size() != 1)
		svExplanation += "s";

	if (!vecDisabled.empty())
	{
		svExplanation += ": ";

		for (size_t i = 0; i < vecDisabled.size(); ++i)
		{
			if (i)
				svExplanation += ", ";

			svExplanation += vecDisabled[i];
		}
	}

	svExplanation += ". Reconnecting to the server...";
	Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: %s\n", svExplanation.c_str());
	return true;
}
