//=============================================================================//
//
// Purpose: weapon manifest, roster tokens and the roster connect gate (see
//          dynamic_weapons.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/basefilesystem.h"
#include "tier1/convar.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/dynamic_weapons_manifest.h"

#include <algorithm>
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

	// "<count>:<hash>" carries the number of classes; "none" has none.
	const auto Count = [](const std::string& svToken)
	{
		if (svToken == WEAPON_ROSTER_INVALID)
			return std::string("unusable");

		const size_t nColon = svToken.find(':');
		return nColon == std::string::npos ? std::string("no") : svToken.substr(0, nColon);
	};

	snprintf(pszReject, nRejectLength,
		"Weapon manifest mismatch: this server registers %s custom weapons, you have %s. "
		"Install the same mods / weapon_manifest.txt as the server. (server %s, you %s)",
		Count(svServer).c_str(), Count(svClient).c_str(), svServer.c_str(), svClient.c_str());
	return false;
}
