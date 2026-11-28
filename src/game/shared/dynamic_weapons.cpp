//=============================================================================//
//
// Purpose: weapon manifest, roster token and the roster connect gate (see
//          dynamic_weapons.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "filesystem/basefilesystem.h"
#include "tier1/convar.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/dynamic_weapons_manifest.h"

#include <mutex>

constexpr char WEAPON_MANIFEST_PATH[] = "scripts/weapon_manifest.txt";
constexpr char WEAPON_ROSTER_NONE[] = "none";
constexpr int64 WEAPON_MANIFEST_MAX_SIZE = 1024 * 1024;

// Where a weapon class definition may be, as the engine's own loader looks.
constexpr const char* WEAPON_DEFINITION_DIRECTORIES[] = { "scripts/weapons/", "scripts/" };
constexpr const char* WEAPON_DEFINITION_EXTENSIONS[] = { ".txt", ".ctx" };

static ConVar delta_weapon_roster("delta_weapon_roster", WEAPON_ROSTER_NONE, FCVAR_USERINFO | FCVAR_DONTRECORD | FCVAR_RELEASE,
	"Weapon roster of this machine (scripts/weapon_manifest.txt): none, or <count>:<hash>. Sent to servers; set by the game.");
static ConVar delta_weapon_roster_check("delta_weapon_roster_check", "1", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Server: refuse clients whose weapon roster differs from this server's (0 = accept; class IDs then desync, for debugging only).");

namespace {

struct Roster_t
{
	bool m_bRead = false;
	bool m_bPresent = false;
	std::vector<std::string> m_Names;
	std::string m_Token = WEAPON_ROSTER_NONE;
};

}

static std::mutex s_RosterMutex;
static Roster_t s_Roster;
static const WeaponRegistry_t* s_pRegistered[2] = {}; // [0] client, [1] server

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

const std::vector<std::string>& DynamicWeapons_ReadRoster(const char* pszSide)
{
	std::lock_guard<std::mutex> lock(s_RosterMutex);

	if (!g_pFullFileSystem)
		DynamicWeapons_Fatal("the game filesystem is not available when the %s publishes its classes", pszSide);

	const bool bPresent = g_pFullFileSystem->FileExists(WEAPON_MANIFEST_PATH, "GAME");
	std::vector<std::string> names;

	if (bPresent)
	{
		std::string svText;

		if (!DynamicWeapons_ReadGameFile(WEAPON_MANIFEST_PATH, svText))
			DynamicWeapons_Fatal("%s exists but cannot be read", WEAPON_MANIFEST_PATH);

		const DynamicWeaponsManifest::ParseResult parsed = DynamicWeaponsManifest::Parse(svText);

		if (!parsed.ok)
			DynamicWeapons_Fatal("%s rejected: %s", WEAPON_MANIFEST_PATH, parsed.error.c_str());

		names = parsed.names;

		for (const std::string& svName : names)
		{
			if (!DynamicWeapons_DefinitionExists(svName))
				DynamicWeapons_Fatal("%s names %s, which has no scripts/weapons/%s.txt", WEAPON_MANIFEST_PATH, svName.c_str(), svName.c_str());
		}
	}

	if (s_Roster.m_bRead)
	{
		if (bPresent != s_Roster.m_bPresent || names != s_Roster.m_Names)
			DynamicWeapons_Fatal("the weapon manifest changed between the client's and the server's class publication; finish the GAME mounts first and restart");

		return s_Roster.m_Names;
	}

	s_Roster.m_bRead = true;
	s_Roster.m_bPresent = bPresent;
	s_Roster.m_Names = std::move(names);
	s_Roster.m_Token = bPresent ? DynamicWeaponsManifest::MakeRosterToken(s_Roster.m_Names) : WEAPON_ROSTER_NONE;

	if (bPresent)
		Msg(eDLL_T::COMMON, "R1Delta dynamic weapons: %s read %s: %zu classes (%s)\n", pszSide, WEAPON_MANIFEST_PATH, s_Roster.m_Names.size(), s_Roster.m_Token.c_str());
	else
		Msg(eDLL_T::COMMON, "R1Delta dynamic weapons: no %s; the stock weapon classes only\n", WEAPON_MANIFEST_PATH);

	return s_Roster.m_Names;
}

std::string DynamicWeapons_RosterToken()
{
	std::lock_guard<std::mutex> lock(s_RosterMutex);
	return s_Roster.m_Token;
}

void DynamicWeapons_PublishRosterToken()
{
	if (!ConVar_IsRegistered())
		return;

	const std::string svToken = DynamicWeapons_RosterToken();

	if (svToken != delta_weapon_roster.GetString())
		delta_weapon_roster.SetValue(svToken.c_str());
}

void DynamicWeapons_NoteRegistered(const bool bClient, const WeaponRegistry_t* pRegistry)
{
	std::lock_guard<std::mutex> lock(s_RosterMutex);
	s_pRegistered[bClient ? 0 : 1] = pRegistry;

	if (!s_pRegistered[0] || !s_pRegistered[1])
		return;

	for (const std::string& svName : s_Roster.m_Names)
	{
		if (WeaponRegistry_Find(*s_pRegistered[0], svName.c_str()) != WeaponRegistry_Find(*s_pRegistered[1], svName.c_str()))
			DynamicWeapons_Fatal("client and server weapon IDs differ for %s", svName.c_str());
	}
}

bool DynamicWeapons_CheckConnect(const char* pszClientToken, char* pszReject, const int nRejectLength)
{
	if (!delta_weapon_roster_check.GetBool())
		return true;

	const std::string svServer = DynamicWeapons_RosterToken();
	const std::string svClient = pszClientToken && *pszClientToken ? pszClientToken : WEAPON_ROSTER_NONE;

	if (svClient == svServer)
		return true;

	// "<count>:<hash>" carries the number of classes; "none" has none.
	const auto Count = [](const std::string& svToken)
	{
		const size_t nColon = svToken.find(':');
		return nColon == std::string::npos ? std::string("no") : svToken.substr(0, nColon);
	};

	snprintf(pszReject, nRejectLength,
		"Weapon manifest mismatch: this server registers %s custom weapons, you have %s. "
		"Install the same mods / weapon_manifest.txt as the server. (server %s, you %s)",
		Count(svServer).c_str(), Count(svClient).c_str(), svServer.c_str(), svClient.c_str());
	return false;
}
